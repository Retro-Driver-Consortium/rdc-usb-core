/*
 * rdcukept.h - the kept transfers of a core on the host contract (design
 * record 0038, section 4): the queue of the transfers a core holds, told
 * to the host once each through RdcuSvcXferKept, in place of their
 * callbacks, and the end of a start told through RdcuSvcKeptDone.
 *
 * A core keeps one RDCU_KEPT in its controller state and gives
 * RDCU_KEPT_LINK, one word of each transfer's Core[], to the queue: the
 * core uses that word for nothing else while it owns the transfer. The
 * core holds a transfer at most once for one submission, deciding under
 * the controller lock between holding it and completing it: a transfer
 * held twice would corrupt the queue or be told twice.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUKEPT_H
#define RDCUKEPT_H

#include "rdcuhost.h"

/* The word of RDCU_XFER.Core[] that links a held transfer. The executor's
   interim uses words 1 to 5 (rdcuhost.h, the transfer description). */
#define RDCU_KEPT_LINK  7

typedef struct RdcuKept {
    RDCU_XFER  *Head;       /* held, not yet told, in the order held */
    RDCU_XFER  *Tail;
    RDCU_U32    Held;       /* holds in this start */
    RDCU_U32    Told;       /* notices in this start */
    RDCU_U32    Ended;      /* closed to holds: the end marked, RdcuSvcKeptDone follows */
    RDCU_U32    Refused;    /* holds refused after the end: a fault of the core */
} RDCU_KEPT;

/* At the start, before admission opens: the counts and the end back to
   zero. A transfer held in an earlier start was told in it.
   Context: work; the queue not yet reachable by another context. */
void RdcuKeptReset(RDCU_KEPT *k);

/* The core holds xfer: its Status set to RDCU_E_KEPT and its Actual to
   0, xfer queued to be told, and a deferred run asked (RdcuSvcKick) when
   the queue was empty, so that the notice follows wherever the hold was
   made. RDCU_FALSE after the start's end: the transfer stays held and is
   not told, and the refusal is counted. Never after RdcuCtlClose, from
   which the core asks no RdcuSvcKick: the stop holds at its step 3.
   Context: any the controller lock is taken in; the controller lock held.
   Never waits. */
RDCU_BOOL RdcuKeptHold(RDCU_KEPT *k, RDCU_HOST *host, RDCU_XFER *xfer);

/* Tells each queued transfer once, in the order held, through
   RdcuSvcXferKept, the queue detached under the controller lock and the
   notices made after it is let go.
   Context: deferred, from a deferred run, after the core has run its
   completions; no contract lock held; never at the same time as another
   RdcuKeptTell, RdcuKeptEnd or callback of the controller, which the
   deferred entry's own serialization gives. Never waits. */
void RdcuKeptTell(RDCU_KEPT *k, RDCU_HOST *host);

/* The start's end, from RdcuCtlRelease: tells what is left until the
   queue reads empty under the controller lock, marks the end in the same
   hold, and calls RdcuSvcKeptDone once. A second call in the same start
   does nothing.
   Context: work, from RdcuCtlRelease, after the core has run the
   completions still queued, when no deferred run of the controller can be
   running (so no RdcuKeptTell); no contract lock held. Never waits. */
void RdcuKeptEnd(RDCU_KEPT *k, RDCU_HOST *host);

#endif /* RDCUKEPT_H */
