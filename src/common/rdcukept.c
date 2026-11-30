/*
 * rdcukept.c - the kept transfers of a core on the host contract (design
 * record 0038, section 4; declarations and contexts in rdcukept.h).
 *
 * A transfer is told at most once: it is taken off the queue under the
 * controller lock before its notice, so two tells never both see it, and
 * the end is marked in the same hold of the lock that finds the queue
 * empty, so a hold that comes after the end is refused instead of being
 * left untold behind RdcuSvcKeptDone.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcukept.h"

#define KEPT_NEXT(x)    ((x)->Core[RDCU_KEPT_LINK])

void RdcuKeptReset(RDCU_KEPT *k)
{
    k->Head = (RDCU_XFER *)RDCU_NULL;
    k->Tail = (RDCU_XFER *)RDCU_NULL;
    k->Held = 0;
    k->Told = 0;
    k->Ended = 0;
    k->Refused = 0;
}

RDCU_BOOL RdcuKeptHold(RDCU_KEPT *k, RDCU_HOST *host, RDCU_XFER *xfer)
{
    if (k->Ended) {
        k->Refused++;
        return RDCU_FALSE;
    }
    xfer->Status = RDCU_E_KEPT;
    xfer->Actual = 0;
    KEPT_NEXT(xfer) = 0;
    if (k->Tail != (RDCU_XFER *)RDCU_NULL) {
        KEPT_NEXT(k->Tail) = (RDCU_UPTR)xfer;
    } else {
        /* A hold made by a cancel in work context, or by the stop, has
           no tell of its own after it: a deferred run makes the notice. */
        k->Head = xfer;
        RdcuSvcKick(host);
    }
    k->Tail = xfer;
    k->Held++;
    return RDCU_TRUE;
}

/* Detaches the queue under the controller lock; with end set, marks the
   end in the same hold when the queue is empty. Returns the detached
   queue's head.
   Context: deferred (RdcuKeptTell, from a deferred run) or work
   (RdcuKeptEnd, from RdcuCtlRelease); no contract lock held on entry (it
   takes the controller lock); never at the same time as another
   RdcuKeptTell or RdcuKeptEnd of the controller. Never waits. */
static RDCU_XFER *KeptTake(RDCU_KEPT *k, RDCU_HOST *host, RDCU_BOOL end,
                           RDCU_BOOL *ended)
{
    RDCU_TOKEN token;
    RDCU_XFER *list;
    RDCU_XFER *x;

    token = RdcuSvcCtlLock(host);
    list = k->Head;
    k->Head = (RDCU_XFER *)RDCU_NULL;
    k->Tail = (RDCU_XFER *)RDCU_NULL;
    for (x = list; x != (RDCU_XFER *)RDCU_NULL; x = (RDCU_XFER *)KEPT_NEXT(x)) {
        k->Told++;
    }
    *ended = RDCU_FALSE;
    if (end && list == (RDCU_XFER *)RDCU_NULL && !k->Ended) {
        k->Ended = 1;
        *ended = RDCU_TRUE;
    }
    RdcuSvcCtlUnlock(host, token);
    return list;
}

/* The notices, outside every lock; each link read before its notice.
   Context: deferred (RdcuKeptTell, from a deferred run) or work
   (RdcuKeptEnd, from RdcuCtlRelease); no contract lock held on entry or
   taken; never at the same time as another RdcuKeptTell, RdcuKeptEnd or
   callback of the controller, so that the notices keep the order held
   and none runs beside a callback. Never waits. */
static void KeptNotify(RDCU_HOST *host, RDCU_XFER *list)
{
    RDCU_XFER *next;

    while (list != (RDCU_XFER *)RDCU_NULL) {
        next = (RDCU_XFER *)KEPT_NEXT(list);
        KEPT_NEXT(list) = 0;
        RdcuSvcXferKept(host, list);
        list = next;
    }
}

void RdcuKeptTell(RDCU_KEPT *k, RDCU_HOST *host)
{
    RDCU_BOOL ended;

    KeptNotify(host, KeptTake(k, host, RDCU_FALSE, &ended));
}

void RdcuKeptEnd(RDCU_KEPT *k, RDCU_HOST *host)
{
    RDCU_XFER *list;
    RDCU_BOOL ended;

    for (;;) {
        list = KeptTake(k, host, RDCU_TRUE, &ended);
        if (list == (RDCU_XFER *)RDCU_NULL) {
            break;
        }
        KeptNotify(host, list);
    }
    if (ended) {
        RdcuSvcKeptDone(host);
    }
}
