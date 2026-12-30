/*
 * rdcudev.c - the device layer of the host contract for the cores of
 * src/common's shared layer (design record 0056, sections 5.2, 6.3 and
 * 6.5, its step 7; record 0057, section 5): a client's transfers through
 * RdcuXferSubmit over UsbSubmit; the cancel's marks, gate and wait in its
 * two forms, and its one-transfer form (record 0065); the requests held
 * (a cancel's gate, a Clear TT Buffer's hold, the default pipe's turn) and
 * given to the core in turn; the transfers a
 * core holds, told kept through rdcukept.c; RdcuDevInfo, RdcuDevPipe0, the
 * synchronous control transfer, a pipe's open, close and reset; the
 * presentation upcalls; and, step 7's rest (record 0056, questions 1234 to
 * 1241), an interface's alternate selected with its periodic endpoints
 * reserved before SET_INTERFACE (RdcuDevSelectAlt) and a device's port
 * reset with its gate and three upcalls or its cycle (RdcuDevReset); and
 * a configuration selected by the host in place of the one set at
 * enumeration, every endpoint of its pairs reserved before
 * SET_CONFIGURATION (RdcuDevSelectConfig; record 0071, section 10). A
 * core's members of its table (rdcucore.h) are these entries; a host calls
 * none of them by these names. Declared in usbnt.h.
 *
 * Ownership. A request is a USB_XFER the device layer allocates for its
 * pipe (section 6.5, question 481): taken from the pipe's free list at a
 * submit, on the pipe's outstanding list from its acceptance until, after
 * the owner's callback has returned, the trampoline gives it back to the
 * free list in one hold of the lock, or until it is held kept, after which
 * it is the controller's for the run. A client's pipe (RdcuPipeOpen) and
 * the default pipe, which is the device slot's, are freed or taken again
 * only when nothing of them is outstanding and no submit is in them; a
 * close refuses a submit once it has begun (Enter, Leave, Shut).
 *
 * Until the interim seam's end (record 0056, step 11) the contract build's
 * alone, the seam build an empty unit (question 1155); now its one form.
 *
 * Context: each entry's own, as rdcuhost.h states it; the others as
 * usbnt.h states them. The host serializes a controller's work context
 * calls (rdcuctl.c).
 *
 * C89, ASCII.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */


#include "usbnt.h"
#include "rdcukept.h"

#define PIPE_OF(pipe)   ((USB_PIPE *)(void *)(pipe))
#define DEV_OF(dev)     ((USB_DEV *)(void *)(dev))

/* The deadline of the synchronous control transfer (question 1164) */
#define DL_CONTROL_MS   5000
/* A wait for a cancel's callbacks, in slices: the event is set when the
   last of them has returned, and the slice bounds nothing else */
#define DL_WAIT_MS      1000

/* A work form cancel's record (section 5.2): on its caller's stack, on its
   pipe's list from its mark until it is taken off, under the lock, before
   the caller returns. Set: its event set, every request at or below Bound
   called back or held. */
typedef struct _USB_CANCEL {
    struct _USB_CANCEL *Next;
    ULONG               Bound;
    UCHAR               Set;
    UCHAR               Pad[3];
    OS_EVENT            Event;
} USB_CANCEL;

static BOOLEAN Cancelled(USB_HC *Hc)
{
    return (BOOLEAN)(RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE);
}

/* Whether a port reset's gate refuses an entry of D that passes it at step
   Pass alone (USB_DL_RESET_*, 0 for one that never passes; rdcuhost.h, the
   device layer's heading; question 1236). Any context. */
static BOOLEAN Gated(USB_DEV *D, UCHAR Pass)
{
    UCHAR step = D->ResetStep;

    return (BOOLEAN)(step != 0 && step != Pass);
}

/* A retained UHCI or OHCI controller stays Running after the host can
   remove register power. Work context, serialized with power entries,
   or with the controller lock held. */
static BOOLEAN RetainedUsb11Sleep(USB_HC *Hc)
{
    return (BOOLEAN)(Hc->Sleeping == USB_SLEEP_KEPT &&
                     (Hc->Type == HC_UHCI || Hc->Type == HC_OHCI));
}

/* ---- The outstanding list and the marks (section 5.2) -------------- */

/* Whether number Seq is at or below Bound, modulo 2^32 */
static BOOLEAN AtOrBelow(ULONG Seq, ULONG Bound)
{
    return (BOOLEAN)((RDCU_U32)(Bound - Seq) < 0x80000000UL);
}

/* Nothing outstanding at or below Bound: the list is in the order of the
   numbers, so its head is the oldest. Lock held. */
static BOOLEAN Drained(USB_PIPE *P, ULONG Bound)
{
    return (BOOLEAN)(P->OutHead == NULL || !AtOrBelow(P->OutHead->Seq, Bound));
}

/* Each waiting cancel whose requests are all called back or held: its
   event set, which the contract allows with the lock held. Lock held. */
static void Satisfy(USB_PIPE *P)
{
    USB_CANCEL *c;

    for (c = P->Cancels; c != NULL; c = c->Next) {
        if (!c->Set && Drained(P, c->Bound)) {
            c->Set = 1;
            HsEventSet(P->Dev->Hc, &c->Event);
        }
    }
}

/* X off its pipe's outstanding list. Lock held. */
static void Unout(USB_PIPE *P, USB_XFER *X)
{
    USB_XFER *prev = NULL;
    USB_XFER *q;

    for (q = P->OutHead; q != NULL && q != X; q = q->OutNext) {
        prev = q;
    }
    if (q == NULL) {
        return;
    }
    if (prev == NULL) {
        P->OutHead = X->OutNext;
    } else {
        prev->OutNext = X->OutNext;
    }
    if (P->OutTail == X) {
        P->OutTail = prev;
    }
    X->OutNext = NULL;
}

void UsbDlAccept(USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;

    X->Seq = ++p->Seq;
    X->Marked = 0;
    /* counted accepted; a give refused in the same hold takes it back
       (UsbDlRefused; record 0072, section 3) */
    USB_COUNT(p->Dev->Hc, RDCU_CTLC_XFERS_ACCEPTED);
    X->OutNext = NULL;
    if (p->OutTail != NULL) {
        p->OutTail->OutNext = X;
    } else {
        p->OutHead = X;
    }
    p->OutTail = X;
}

void UsbDlRefused(USB_XFER *X)
{
    X->Pipe->Dev->Hc->Counts[RDCU_CTLC_XFERS_ACCEPTED]--;
    Unout(X->Pipe, X);
    Satisfy(X->Pipe);
}

/* Every request outstanding marked, the last number given the bound; the
   count marked. Lock held. */
static ULONG Mark(USB_PIPE *P, ULONG *Bound)
{
    USB_XFER *x;
    ULONG n = 0;

    *Bound = P->Seq;
    for (x = P->OutHead; x != NULL; x = x->OutNext) {
        x->Marked = 1;
        n++;
    }
    return n;
}

/* ---- The held requests and their turn (question 1157) -------------- */

/* Whether P has a client's request on its queue or held. Lock held. */
static BOOLEAN ClientOn(USB_PIPE *P)
{
    USB_XFER *q;

    for (q = P->Cur; q != NULL; q = q->QNext) {
        if (q->Req != NULL) {
            return TRUE;
        }
    }
    for (q = P->HeldHead; q != NULL; q = q->QNext) {
        if (q->Req != NULL) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Whether a client's request on the default pipe waits for the core's
   synchronous control transfer to end (USB_DEV.SyncTurn). Lock held. */
static BOOLEAN TurnTaken(USB_PIPE *P, USB_XFER *X)
{
    return (BOOLEAN)(X->Req != NULL && P == &P->Dev->Ep0 && P->Dev->SyncTurn);
}

int UsbDlAdmit(USB_PIPE *Pipe, USB_XFER *X)
{
    USB_HC *hc = Pipe->Dev->Hc;
    BOOLEAN some = (BOOLEAN)(Pipe->Cur != NULL || Pipe->HeldHead != NULL);

    /* a pipe of one transfer outside a cancel's gate: a client's second
       refused, as QueueOk 0 states; on the default pipe only beside a
       client's own, the core's taking turns with it */
    if (Pipe->Gate == 0 && some && Pipe->Type != USB_EP_ISOCH) {
        if (Pipe->Type == USB_EP_CONTROL) {
            if (X->Req != NULL && ClientOn(Pipe)) {
                return USB_ERR_BUSY;
            }
        } else if (!hc->QueueOk) {
            return USB_ERR_BUSY;
        }
    }
    /* held: a cancel's gate closed (record 0045, question 219), a Clear TT
       Buffer's hold (record 0023, section 4.2), a request already held
       before it, the default pipe's turn, or a control transfer behind
       another */
    if (Pipe->Gate != 0 || Pipe->TtHold != 0 || Pipe->HeldHead != NULL || TurnTaken(Pipe, X) ||
        (Pipe->Type == USB_EP_CONTROL && Pipe->Cur != NULL)) {
        return 1;
    }
    return 0;
}

/* P on the controller's list of pipes with a request held. Lock held. */
static void Listed(USB_PIPE *P)
{
    USB_HC *hc = P->Dev->Hc;

    if (!P->Fed) {
        P->Fed = 1;
        P->FeedNext = hc->FeedHead;
        hc->FeedHead = P;
    }
}

void UsbDlHold(USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;

    /* the seam's mark of a queue held for a Clear TT Buffer, which the
       synchronous transfer reads to send the request first (XferSync) */
    if (p->TtHold != 0 && p->Cur == NULL) {
        p->TtHold |= USB_TT_DEFERRED;
    }
    X->Gated = 1;
    X->QNext = NULL;
    if (p->HeldTail != NULL) {
        p->HeldTail->QNext = X;
    } else {
        p->HeldHead = X;
    }
    p->HeldTail = X;
    Listed(p);
}

int UsbDlGive(USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;

    X->Gated = 0;
    /* a client's setup packet copied as the request is given (question
       1158): the default pipe has one transfer given at a time */
    if (X->Req != NULL && p->Type == USB_EP_CONTROL) {
        UsbMemCpy(p->Dev->Page + USB_DEV_SETUP_OFF, X->Req->Setup, 8);
    }
    return p->Dev->Hc->Ops->Submit(X);
}

/* X off its pipe's held list. Lock held. */
static void Unheld(USB_PIPE *P, USB_XFER *X, USB_XFER *Prev)
{
    if (Prev == NULL) {
        P->HeldHead = X->QNext;
    } else {
        Prev->QNext = X->QNext;
    }
    if (P->HeldTail == X) {
        P->HeldTail = Prev;
    }
    X->QNext = NULL;
    X->Gated = 0;
}

/* A held request ended, never the core's: off the held list, then ended as
   any is (UsbXferDone finds it on no queue). Lock held. */
static void EndHeld(USB_PIPE *P, USB_XFER *X, LONG Status)
{
    USB_XFER *prev = NULL;
    USB_XFER *q;

    for (q = P->HeldHead; q != NULL && q != X; q = q->QNext) {
        prev = q;
    }
    if (q == NULL) {
        return;
    }
    Unheld(P, X, prev);
    UsbXferDone(X, Status, 0);
}

/* The controller's QueueOk applies to bulk and interrupt. Lock held. */
static BOOLEAN QueuedPipe(USB_PIPE *P)
{
    return (BOOLEAN)(P->Dev->Hc->QueueOk &&
                     (P->Type == USB_EP_BULK || P->Type == USB_EP_INTERRUPT));
}

/* UsbDlFeed's body; *Left: a request is still held. Lock held. */
static BOOLEAN Feed(USB_PIPE *P, BOOLEAN *Left)
{
    USB_HC *hc = P->Dev->Hc;
    USB_XFER *prev = NULL;
    USB_XFER *x;
    USB_XFER *next;
    USB_XFER *tail;
    BOOLEAN queued = QueuedPipe(P);
    BOOLEAN ended = FALSE;
    int r;

    if (P->Gate == 0 && !(P->TtHold & USB_TT_HELD) && !hc->Shut &&
        !(hc->Sleeping && (hc->Type == HC_UHCI || hc->Type == HC_OHCI))) {
        for (x = P->HeldHead; x != NULL; x = next) {
            next = x->QNext;
            /* one given at a time on a pipe of one transfer */
            if (!queued && P->Type != USB_EP_ISOCH && P->Cur != NULL) {
                break;
            }
            /* the core's own first while its synchronous transfer has the
               default pipe's turn */
            if (TurnTaken(P, x)) {
                prev = x;
                continue;
            }
            Unheld(P, x, prev);
            tail = P->Tail;
            if (P->Cur == NULL) {
                P->Cur = x;
            } else {
                P->Tail->QNext = x;
            }
            P->Tail = x;
            if (P->Dev->Gone || !P->Opened || !hc->Running || hc->Removed || hc->Failed) {
                r = USB_ERR_NODEV;
            } else {
                r = UsbDlGive(x);
            }
            if (queued && r == USB_ERR_BUSY && P->Cur != x) {
                /* This request still owns its place ahead of later holds.
                   The next retirement gives the feed list another pass. */
                tail->QNext = NULL;
                P->Tail = tail;
                x->Gated = 1;
                x->QNext = P->HeldHead;
                P->HeldHead = x;
                if (P->HeldTail == NULL) {
                    P->HeldTail = x;
                }
                break;
            }
            if (r != USB_OK) {
                UsbXferDone(x, r, 0);
                ended = TRUE;
            }
        }
    }
    *Left = (BOOLEAN)(P->HeldHead != NULL);
    if (!*Left) {
        P->TtHold &= (UCHAR)~USB_TT_DEFERRED;
    }
    return ended;
}

BOOLEAN UsbDlFeed(USB_PIPE *Pipe)
{
    BOOLEAN left;

    return Feed(Pipe, &left);
}

void UsbDlEndHeld(USB_PIPE *Pipe)
{
    USB_HC *hc = Pipe->Dev->Hc;
    OS_IRQL irql;
    BOOLEAN ended = FALSE;

    irql = HsLock(hc);
    while (Pipe->HeldHead != NULL) {
        EndHeld(Pipe, Pipe->HeldHead, USB_ERR_ABORTED);
        ended = TRUE;
    }
    Pipe->TtHold &= (UCHAR)~USB_TT_DEFERRED;
    HsUnlock(hc, irql);
    if (ended) {
        HsKick(hc);
    }
}

void UsbDlTurnEnd(USB_DEV *Dev)
{
    USB_HC *hc = Dev->Hc;
    OS_IRQL irql;
    BOOLEAN ended = FALSE;
    BOOLEAN left;
    BOOLEAN cancelled = Cancelled(hc);

    irql = HsLock(hc);
    Dev->SyncTurn = 0;
    if (!cancelled) {
        ended = Feed(&Dev->Ep0, &left);
    }
    HsUnlock(hc, irql);
    if (ended) {
        HsKick(hc);
    }
}

BOOLEAN UsbDlCancelOne(USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    USB_HC *hc = p->Dev->Hc;
    OS_IRQL irql;
    BOOLEAN given;

    irql = HsLock(hc);
    given = (BOOLEAN)(X->Busy && !X->Gated);
    if (X->Busy && X->Gated) {
        EndHeld(p, X, USB_ERR_ABORTED);
    }
    HsUnlock(hc, irql);
    /* given: the core has it alone of the pipe's, one at a time */
    if (given && hc->Running && hc->Ops->Cancel != NULL && p->HcPriv != NULL) {
        hc->Ops->Cancel(p);
    }
    irql = HsLock(hc);
    if (X->Busy) {
        UsbXferDone(X, USB_ERR_ABORTED, 0);
    }
    HsUnlock(hc, irql);
    HsKick(hc);
    return given;
}

/* ---- The pipes' lists ----------------------------------------------- */

/* P off the controller's lists of pipes owed a hardware part and with a
   request held; a hardware part owed and never made opens its gate. Lock
   held. */
static void Unlist(USB_HC *Hc, USB_PIPE *P)
{
    USB_PIPE **at;

    if (P->Asked != 0) {
        for (at = &Hc->AskHead; *at != NULL; at = &(*at)->AskNext) {
            if (*at == P) {
                *at = P->AskNext;
                break;
            }
        }
        P->Gate -= P->Asked;
        P->Asked = 0;
        P->AskNext = NULL;
    }
    if (P->Fed) {
        for (at = &Hc->FeedHead; *at != NULL; at = &(*at)->FeedNext) {
            if (*at == P) {
                *at = P->FeedNext;
                break;
            }
        }
        P->Fed = 0;
        P->FeedNext = NULL;
    }
}

static void FreeReq(USB_XFER *X)
{
    if (X->IsoMem != NULL) {
        OsFree(X->IsoMem);
    }
    OsFree(X);
}

static void FreeList(USB_XFER *X)
{
    USB_XFER *next;

    while (X != NULL) {
        next = X->OutNext;
        FreeReq(X);
        X = next;
    }
}

/* Whether a closed pipe's storage may go: nothing outstanding, no submit
   still in it, no request of it held kept, the halt proven (question
   1163); Late ones only at the release (All). Lock held. */
static BOOLEAN MayFree(USB_HC *Hc, USB_PIPE *P, BOOLEAN All)
{
    return (BOOLEAN)(P->OutHead == NULL && P->Entering == 0 && !P->Kept && !Hc->DmaKept &&
                     (All || !P->Late));
}

/* ---- A submit's entry and a close's beginning ----------------------- */

/* A submit's entry: refused once the pipe's close has begun or while its
   device's port reset has the gate closed (question 1236), else counted
   until its last touch of the pipe (Leave), so that no close frees the
   pipe under it. Deferred or work, no lock held. */
static BOOLEAN Enter(USB_PIPE *P)
{
    OS_IRQL irql = HsLock(P->Dev->Hc);
    BOOLEAN in = (BOOLEAN)(!P->Closing && P->Dev->ResetStep == 0);

    if (in) {
        P->Entering++;
    }
    HsUnlock(P->Dev->Hc, irql);
    return in;
}

/* The submit's last touch of the pipe: the count lowered and, at 0, the
   waiting close's event set, both in the one hold of the lock after which
   the pipe may go. Deferred or work, no lock held. */
static void Leave(USB_PIPE *P)
{
    USB_HC *hc = P->Dev->Hc;
    OS_IRQL irql = HsLock(hc);

    if (--P->Entering == 0 && P->Closer != NULL && !P->Closer->Set) {
        P->Closer->Set = 1;
        HsEventSet(hc, &P->Closer->Event);
    }
    HsUnlock(hc, irql);
}

/* A close's beginning, the client's or the detach's, or a reset's: no
   submit admitted from now (until a reset opens the pipe again), and none
   still in the pipe on return, so that the cancel after it marks every
   request there will be (a callback's own submit during it refused). RDCU_OK, or RDCU_E_CANCELLED when the cancel
   word ended the wait, a submit perhaps still in the pipe (MayFree waits
   for it). Work context, no lock held. */
static RDCU_STATUS Shut(USB_PIPE *P)
{
    USB_HC *hc = P->Dev->Hc;
    USB_CANCEL c;
    OS_IRQL irql;
    RDCU_U32 w;

    UsbMemSet(&c, 0, sizeof(c));
    HsEventInit(hc, &c.Event);
    for (;;) {
        irql = HsLock(hc);
        P->Closing = 1;
        if (P->Entering == 0) {
            P->Closer = NULL;
            HsUnlock(hc, irql);
            return RDCU_OK;
        }
        P->Closer = &c;
        HsUnlock(hc, irql);
        w = HsEventWait(hc, &c.Event, DL_WAIT_MS);
        if (HsCancelled(w)) {
            irql = HsLock(hc);
            P->Closer = NULL;
            HsUnlock(hc, irql);
            return RDCU_E_CANCELLED;
        }
    }
}

/* A pipe the device layer opened, closed now (UsbClosePipe has run): off
   the controller's lists, then freed, or left on USB_HC.Spent until it may
   be. Work context, no lock held. */
static void Spend(USB_PIPE *P)
{
    USB_HC *hc = P->Dev->Hc;
    OS_IRQL irql;
    BOOLEAN now;
    USB_XFER *free = NULL;

    irql = HsLock(hc);
    Unlist(hc, P);
    now = MayFree(hc, P, FALSE);
    if (now) {
        free = P->Free;
        P->Free = NULL;
    } else {
        P->SpentNext = hc->Spent;
        hc->Spent = P;
    }
    HsUnlock(hc, irql);
    if (now) {
        FreeList(free);
        OsFree(P);
    }
}

/* The pipes spent that may go now, freed. Deferred or work context, never
   beside a callback of the controller; no lock held. */
static void Reap(USB_HC *Hc, BOOLEAN All)
{
    OS_IRQL irql;
    USB_PIPE **at;
    USB_PIPE *p;
    USB_PIPE *list = NULL;

    irql = HsLock(Hc);
    at = &Hc->Spent;
    while ((p = *at) != NULL) {
        if (MayFree(Hc, p, All)) {
            *at = p->SpentNext;
            p->SpentNext = list;
            list = p;
        } else {
            at = &p->SpentNext;
        }
    }
    HsUnlock(Hc, irql);
    while (list != NULL) {
        p = list->SpentNext;
        FreeList(list->Free);
        OsFree(list);
        list = p;
    }
}

/* ---- The hardware part (section 5.2) -------------------------------- */

/* A cancel's hardware part, which ends N of the gate's counts: the core's
   cancel when a marked request is given to it. CancelMarked detaches
   transfers individually, so only its detached marks are ended. A mark
   arriving after that operation examined a transfer owes another pass.
   Without a running controller or pipe state, a mark can end in
   software as long as the controller has not kept its DMA.
   Held marks can end immediately. Then the gate's counts
   lowered and, the gate open, the held requests given in turn. With the
   cancel word set nothing is written and nothing given: the stop's
   retirement ends them. Work context, no lock held. */
static void HwPart(USB_PIPE *P, ULONG N)
{
    USB_HC *hc = P->Dev->Hc;
    OS_IRQL irql;
    USB_XFER *x;
    USB_XFER *next;
    BOOLEAN need = FALSE;
    BOOLEAN canCancel;
    BOOLEAN marked = (BOOLEAN)(hc->QueueOk && hc->Ops->CancelMarked != NULL);
    BOOLEAN ended = FALSE;
    BOOLEAN left = FALSE;
    BOOLEAN cancelled = Cancelled(hc);

    irql = HsLock(hc);
    for (x = P->Cur; x != NULL && !cancelled; x = x->QNext) {
        if (x->Req != NULL && x->Marked) {
            need = TRUE;
        }
    }
    HsUnlock(hc, irql);
    /* the gate is closed, so nothing more is given meanwhile: what the
       core has of the pipe only shrinks */
    canCancel = (BOOLEAN)(hc->Running && P->HcPriv != NULL);
    if (need && canCancel) {
        if (marked) {
            hc->Ops->CancelMarked(P);
        } else if (hc->Ops->Cancel != NULL) {
            hc->Ops->Cancel(P);
        }
    }
    irql = HsLock(hc);
    if (!cancelled) {
        for (x = P->Cur; x != NULL; x = next) {
            next = x->QNext;
            if (x->Req != NULL && x->Marked &&
                (!marked || x->HwOff || (!canCancel && !hc->DmaKept))) {
                UsbXferDone(x, USB_ERR_ABORTED, 0);
                ended = TRUE;
            }
        }
        for (x = P->HeldHead; x != NULL; x = next) {
            next = x->QNext;
            if (x->Req != NULL && x->Marked) {
                EndHeld(P, x, USB_ERR_ABORTED);
                ended = TRUE;
            }
        }
    }
    P->Gate -= N;
    if (!cancelled && Feed(P, &left)) {
        ended = TRUE;
    }
    if (left) {
        Listed(P);
    }
    /* The core's cancel ends a request the controller finished before it
       let go, off P->Cur by now, and a deferred run during its wait may
       have spent that request's interrupt without seeing it. Whatever is
       on the done list needs a run asked for: a host with interrupts on
       owes none otherwise, and the cancel waits for the callback. */
    if (hc->DoneHead != NULL) {
        ended = TRUE;
    }
    HsUnlock(hc, irql);
    /* the callbacks are a deferred run's */
    if (ended) {
        HsKick(hc);
    }
}

void UsbDlWork(USB_HC *Hc)
{
    OS_IRQL irql;
    USB_PIPE *p;
    ULONG n;

    for (;;) {
        irql = HsLock(Hc);
        p = Hc->AskHead;
        if (p != NULL) {
            Hc->AskHead = p->AskNext;
            p->AskNext = NULL;
            n = p->Asked;
            p->Asked = 0;
        } else {
            n = 0;
        }
        HsUnlock(Hc, irql);
        if (p == NULL) {
            break;
        }
        HwPart(p, n);
    }
}

/* ---- The cancels (rdcuhost.h, RdcuXferCancelRequest, RdcuXferCancel) */

RDCU_U32 UsbDlXferCancelRequest(RDCU_PIPE *Pipe)
{
    USB_PIPE *p = PIPE_OF(Pipe);
    USB_HC *hc;
    OS_IRQL irql;
    ULONG bound;
    ULONG n;

    if (p == NULL) {
        return 0;
    }
    hc = p->Dev->Hc;
    irql = HsLock(hc);
    /* the port reset's gate, read in the hold that marks: nothing marked,
       no work woken, but inside Begin (rdcuhost.h, the device layer's
       heading) */
    if (Gated(p->Dev, USB_DL_RESET_BEGIN)) {
        HsUnlock(hc, irql);
        return 0;
    }
    n = Mark(p, &bound);
    if (n != 0) {
        p->Gate++;
        if (p->Asked++ == 0) {
            p->AskNext = hc->AskHead;
            hc->AskHead = p;
        }
    }
    HsUnlock(hc, irql);
    HsWake(hc);
    return (RDCU_U32)n;
}

/* The one-transfer form (RdcuXferCancelOne; design record 0065, question
   1358): Xfer's request found on the pipe's outstanding list in the hold
   that marks. Held (Gated): ended alone as aborted, its callback a
   deferred run's. Given alone or on a queued bulk or interrupt pipe
   with CancelMarked: marked alone, the gate closed and the hardware part owed to
   the work entry as the request form's, which ends the marked request and
   gives the held ones after it. Given beside another (an isochronous
   pipe): the core's cancel (HCD_OPS.Cancel) takes every request of the
   pipe it has, so nothing is marked and it ends by its frames. Not found
   busy (its callback begun or done, or held kept), or the port reset's
   gate closed: RDCU_FALSE, nothing done. */
RDCU_BOOL UsbDlXferCancelOne(RDCU_PIPE *Pipe, RDCU_XFER *Xfer)
{
    USB_PIPE *p = PIPE_OF(Pipe);
    USB_HC *hc;
    USB_XFER *x;
    OS_IRQL irql;
    BOOLEAN held = FALSE;
    BOOLEAN asked = FALSE;

    if (p == NULL || Xfer == RDCU_NULL) {
        return RDCU_FALSE;
    }
    hc = p->Dev->Hc;
    irql = HsLock(hc);
    if (!Gated(p->Dev, USB_DL_RESET_BEGIN)) {
        /* busy: a request whose callback runs is still listed, and its
           owner may have given the same storage again from it */
        for (x = p->OutHead; x != NULL && (x->Req != Xfer || !x->Busy); x = x->OutNext) {
        }
        if (x != NULL && x->Gated) {
            EndHeld(p, x, USB_ERR_ABORTED);
            held = TRUE;
        } else if (x != NULL && ((QueuedPipe(p) && hc->Ops->CancelMarked != NULL) ||
                                 (p->Cur == x && x->QNext == NULL))) {
            x->Marked = 1;
            p->Gate++;
            if (p->Asked++ == 0) {
                p->AskNext = hc->AskHead;
                hc->AskHead = p;
            }
            asked = TRUE;
        }
    }
    HsUnlock(hc, irql);
    if (held) {
        HsKick(hc);
    }
    if (asked) {
        HsWake(hc);
    }
    return (held || asked) ? RDCU_TRUE : RDCU_FALSE;
}

/* The work form's body (RdcuXferCancel): the entry's, and the device
   layer's own drains (a close, a select's, a reset's). Work context, no
   lock held. */
static RDCU_STATUS CancelWork(USB_PIPE *p)
{
    USB_HC *hc;
    USB_CANCEL c;
    USB_CANCEL **at;
    OS_IRQL irql;
    RDCU_U32 w;
    BOOLEAN done;

    hc = p->Dev->Hc;
    UsbMemSet(&c, 0, sizeof(c));
    HsEventInit(hc, &c.Event);
    irql = HsLock(hc);
    if (Mark(p, &c.Bound) == 0) {
        HsUnlock(hc, irql);
        return RDCU_OK;
    }
    p->Gate++;
    c.Next = p->Cancels;
    p->Cancels = &c;
    HsUnlock(hc, irql);

    HwPart(p, 1);

    for (;;) {
        irql = HsLock(hc);
        done = Drained(p, c.Bound);
        if (done) {
            for (at = &p->Cancels; *at != NULL; at = &(*at)->Next) {
                if (*at == &c) {
                    *at = c.Next;
                    break;
                }
            }
        }
        HsUnlock(hc, irql);
        if (done) {
            return RDCU_OK;
        }
        w = HsEventWait(hc, &c.Event, DL_WAIT_MS);
        if (HsCancelled(w)) {
            /* no drain promised: the record off before it returns, the
               marked requests the stop's */
            irql = HsLock(hc);
            for (at = &p->Cancels; *at != NULL; at = &(*at)->Next) {
                if (*at == &c) {
                    *at = c.Next;
                    break;
                }
            }
            HsUnlock(hc, irql);
            return RDCU_E_CANCELLED;
        }
    }
}

RDCU_STATUS UsbDlXferCancel(RDCU_PIPE *Pipe)
{
    USB_PIPE *p = PIPE_OF(Pipe);

    if (p == NULL) {
        return RDCU_E_PARAM;
    }
    /* the port reset's gate, passed inside Begin (question 1236) */
    if (Gated(p->Dev, USB_DL_RESET_BEGIN)) {
        return RDCU_E_BUSY;
    }
    return CancelWork(p);
}

/* ---- A client's transfer (section 6.5) ------------------------------ */

/* The largest data stage of a client's control transfer (question 1160).
   UHCI's is its largest transfer at every packet size: its control pipe
   holds a chain of that many packets (design record 0055, section 11) */
static ULONG MaxControl(USB_DEV *D)
{
    ULONG m = 65535;

    /* never above what Check lets through, the core's largest transfer */
    if (D->Hc->MaxXfer != 0 && D->Hc->MaxXfer < m) {
        m = D->Hc->MaxXfer;
    }
    return m;
}

/* The status the owner sees at the end (question 1159) */
static RDCU_STATUS EndStatus(USB_XFER *X)
{
    RDCU_STATUS s = UsbCtlStatus(X->Status);

    if (s == RDCU_OK && X->Pipe->Type != USB_EP_ISOCH && X->DirIn && X->Actual < X->Length &&
        !(X->Req->Flags & RDCU_XFER_SHORT_OK)) {
        s = RDCU_E_SHORT;
    }
    return s;
}

/* The trampoline (section 6.5): the end copied to the owner's transfer,
   its callback made, and only then, in one hold of the lock, the request
   off the outstanding list, its cancels' events set, and the request back
   on its pipe's free list: what is touched after the callback is the
   request and the pipe, never the owner's transfer. Deferred context, or
   work from the release; no lock held. */
static void DlDone(USB_XFER *X)
{
    RDCU_XFER *o = X->Req;
    USB_PIPE *p = X->Pipe;
    USB_HC *hc = p->Dev->Hc;
    OS_IRQL irql;
    RDCU_STATUS end;
    ULONG i;

    if (p->Type == USB_EP_ISOCH && X->Iso != NULL) {
        for (i = 0; i < X->IsoCount; i++) {
            int st = (int)X->Iso[i].Status;
            /* a packet no core finished (a cancel, the stop, a request
               ended while held) takes the transfer's end, or USB_ERR_IO
               where the transfer itself ended well */
            if (st == USB_ERR_BUSY) {
                st = X->Status != USB_OK ? (int)X->Status : USB_ERR_IO;
            }
            o->Packets[i].Actual = X->Iso[i].Actual;
            o->Packets[i].Status = UsbCtlStatus(st);
        }
        /* packet 0's frame as scheduled, for both policies (record 0063,
           section 4.4, question 1313): the core's, written where it placed
           the transfer; the start asked where no core placed it (Submit;
           question 1336) */
        o->StartFrame = X->IsoFrame;
    }
    /* the end kept here: the owner's transfer may be gone once its
       callback returns (record 0072, section 3) */
    end = EndStatus(X);
    o->Status = end;
    o->Actual = X->Actual;
    o->Complete(o);
    irql = HsLock(hc);
    switch (end) {
    case RDCU_OK:           USB_COUNT(hc, RDCU_CTLC_XFERS_OK); break;
    case RDCU_E_SHORT:      USB_COUNT(hc, RDCU_CTLC_XFERS_SHORT); break;
    case RDCU_E_STALL:      USB_COUNT(hc, RDCU_CTLC_XFERS_STALLED); break;
    case RDCU_E_CANCELLED:  USB_COUNT(hc, RDCU_CTLC_XFERS_CANCELLED); break;
    default:                USB_COUNT(hc, RDCU_CTLC_XFERS_FAILED); break;
    }
    Unout(p, X);
    X->OutNext = p->Free;
    p->Free = X;
    Satisfy(p);
    HsUnlock(hc, irql);
}

static void PutFree(USB_PIPE *P, USB_XFER *X)
{
    OS_IRQL irql = HsLock(P->Dev->Hc);

    X->OutNext = P->Free;
    P->Free = X;
    HsUnlock(P->Dev->Hc, irql);
}

/* A request for a submit, and the pipe's spare renewed when this one was
   it (section 6.5): NULL when either cannot be had. Deferred or work, no
   lock held. */
static USB_XFER *TakeReq(USB_PIPE *P)
{
    OS_IRQL irql;
    USB_XFER *x;
    USB_XFER *s;
    BOOLEAN spare;

    irql = HsLock(P->Dev->Hc);
    x = P->Free;
    if (x != NULL) {
        P->Free = x->OutNext;
        x->OutNext = NULL;
    }
    spare = (BOOLEAN)(P->Free != NULL);
    HsUnlock(P->Dev->Hc, irql);
    if (x == NULL) {
        x = (USB_XFER *)OsAlloc(sizeof(USB_XFER));
        if (x == NULL) {
            return NULL;
        }
        UsbMemSet(x, 0, sizeof(USB_XFER));
    }
    if (!spare) {
        s = (USB_XFER *)OsAlloc(sizeof(USB_XFER));
        if (s == NULL) {
            PutFree(P, x);
            return NULL;
        }
        UsbMemSet(s, 0, sizeof(USB_XFER));
        PutFree(P, s);
    }
    return x;
}

/* The owner's transfer checked against the pipe and the core's limits
   (P9; questions 1159 and 1160). RDCU_OK or the refusal. */
static RDCU_STATUS Check(USB_PIPE *P, RDCU_XFER *O)
{
    USB_HC *hc = P->Dev->Hc;
    ULONG max = (P->Type == USB_EP_CONTROL) ? MaxControl(P->Dev) : hc->MaxXfer;
    BOOLEAN deep = (BOOLEAN)((P->IsoFlags & RDCU_ISOF_DEEP) != 0);
    ULONG i;

    if (deep) {
        max = RDCU_ISO_DEEP_MAX_BYTES;
    }
    if (O->Complete == RDCU_NULL || O->Pipe != (RDCU_PIPE *)(void *)P || O->Direction > RDCU_DIR_IN ||
        (RDCU_SIZE)(ULONG)O->Length != O->Length) {
        return RDCU_E_PARAM;
    }
    if (O->StreamId != 0) {
        return RDCU_E_NOT_SUPPLIED;
    }
    if (max != 0 && O->Length > max) {
        if (P->Type == USB_EP_CONTROL && hc->Type == HC_UHCI) {
            UsbLog(LOG_ERR, "device %u: UHCI client control length %u exceeds %u\n",
                   P->Dev->Index, (ULONG)O->Length, max);
        }
        return RDCU_E_PARAM;
    }
    if (O->Pages != RDCU_NULL) {
        /* an isochronous transfer's descriptors are made from DevAddr
           alone by these cores' schedulers (EHCI's iTDs and siTDs among
           them): a page list there is a limit of this step */
        if (P->Type == USB_EP_ISOCH) {
            return RDCU_E_NOT_SUPPLIED;
        }
        if (hc->SgMax == 0 || P->Type == USB_EP_CONTROL || O->PageOffset >= RDCU_PAGE_SIZE ||
            O->PageOffset + O->Length > hc->SgMax ||
            (O->PageOffset + O->Length + RDCU_PAGE_SIZE - 1) / RDCU_PAGE_SIZE > O->PageCount) {
            return RDCU_E_PARAM;
        }
    }
    if (P->Type == USB_EP_CONTROL) {
        if (GET16(O->Setup + 6) != O->Length ||
            ((O->Setup[0] & USB_RT_IN) != 0) != (O->Direction == RDCU_DIR_IN)) {
            return RDCU_E_PARAM;
        }
    }
    if (P->Type == USB_EP_ISOCH) {
        ULONG maxPackets = P->IsoMaxPackets ? P->IsoMaxPackets : hc->IsoMaxPackets;

        if (O->StartPolicy != RDCU_ISO_ASAP && O->StartPolicy != RDCU_ISO_AT_FRAME) {
            return RDCU_E_PARAM;
        }
        /* an explicit start frame where the core keeps the frame axis
           (record 0063, step 2; its window and late packets are the core's
           placement, under the lock, step 3) */
        if (O->StartPolicy == RDCU_ISO_AT_FRAME && hc->Ops->FrameRead == NULL) {
            return RDCU_E_NOT_SUPPLIED;
        }
        if (O->Packets == RDCU_NULL || O->PacketCount == 0) {
            return RDCU_E_PARAM;
        }
        if (maxPackets != 0 && O->PacketCount > maxPackets) {
            return RDCU_E_PARAM;
        }
        /* DevAddr is already 32 bits in the contract. Check the extent
           before it is used to make transaction addresses. */
        if (deep && O->Length != 0 && O->Length - 1 > 0xFFFFFFFFUL - O->DevAddr) {
            return RDCU_E_PARAM;
        }
        for (i = 0; i < O->PacketCount; i++) {
            if (O->Packets[i].Length > 0xFFFF || O->Packets[i].Offset > O->Length ||
                O->Packets[i].Length > O->Length - O->Packets[i].Offset) {
                return RDCU_E_PARAM;
            }
        }
    }
    return RDCU_OK;
}

/* The submit inside its entry (Enter, Leave). */
static RDCU_STATUS Submit(USB_PIPE *p, RDCU_XFER *Xfer)
{
    USB_DEV *d;
    USB_HC *hc;
    USB_XFER *x;
    USB_ISO_PACKET *iso;
    ULONG cap;
    ULONG i;
    RDCU_STATUS s;
    int r;

    d = p->Dev;
    hc = d->Hc;
    s = Check(p, Xfer);
    if (s != RDCU_OK) {
        return s;
    }
    x = TakeReq(p);
    if (x == NULL) {
        return RDCU_E_NOMEM;
    }
    /* the request's packet list, kept with it and grown when short */
    if (p->Type == USB_EP_ISOCH && Xfer->PacketCount > x->IsoCap) {
        iso = (USB_ISO_PACKET *)OsAlloc(Xfer->PacketCount * sizeof(USB_ISO_PACKET));
        if (iso == NULL) {
            PutFree(p, x);
            return RDCU_E_NOMEM;
        }
        if (x->IsoMem != NULL) {
            OsFree(x->IsoMem);
        }
        x->IsoMem = iso;
        x->IsoCap = Xfer->PacketCount;
    }
    iso = x->IsoMem;
    cap = x->IsoCap;
    UsbMemSet(x, 0, sizeof(USB_XFER));
    x->IsoMem = iso;
    x->IsoCap = cap;
    x->Pipe = p;
    x->Buf = (UCHAR *)Xfer->Buffer;
    x->Length = (ULONG)Xfer->Length;
    x->Phys = (ULONG)Xfer->DevAddr;
    if (Xfer->Pages != RDCU_NULL) {
        /* the mark that there is a page list; UsbXferPhys reads Pages */
        x->Pfn = (ULONG *)(RDCU_UPTR)Xfer->Pages;
        x->PageOff = Xfer->PageOffset;
    }
    if (p->Type == USB_EP_CONTROL) {
        x->DirIn = (UCHAR)(Xfer->Direction == RDCU_DIR_IN);
        x->Setup = d->Page + USB_DEV_SETUP_OFF;
        x->SetupPhys = d->PagePhys + USB_DEV_SETUP_OFF;
    } else {
        x->DirIn = p->DirIn;
    }
    x->ZeroPacket = (UCHAR)((Xfer->Flags & RDCU_XFER_ZERO_PACKET) != 0);
    if (p->Type == USB_EP_ISOCH) {
        for (i = 0; i < Xfer->PacketCount; i++) {
            iso[i].Offset = Xfer->Packets[i].Offset;
            iso[i].Length = (USHORT)Xfer->Packets[i].Length;
            iso[i].Actual = 0;
            /* unfinished until a core writes its result (DlDone) */
            iso[i].Status = USB_ERR_BUSY;
        }
        x->Iso = iso;
        x->IsoCount = Xfer->PacketCount;
        /* the start asked (record 0063, step 2): a core with FrameRead
           places by it and writes IsoFrame; one ended before any core
           placed it gives back the start asked (question 1336) */
        x->IsoPolicy = Xfer->StartPolicy == RDCU_ISO_AT_FRAME ? USB_ISO_AT_FRAME : USB_ISO_ASAP;
        x->IsoStart = Xfer->StartFrame;
        x->IsoFrame = Xfer->StartFrame;
    }
    x->Complete = DlDone;
    x->Req = Xfer;
    r = UsbSubmit(x);
    if (r != USB_OK) {
        PutFree(p, x);
        /* after admission closed (rdcuhost.h, RdcuXferSubmit) */
        return hc->Shut ? RDCU_E_REFUSED : UsbCtlStatus(r);
    }
    return RDCU_OK;
}

RDCU_STATUS UsbDlXferSubmit(RDCU_PIPE *Pipe, RDCU_XFER *Xfer)
{
    USB_PIPE *p = PIPE_OF(Pipe);
    RDCU_STATUS s;

    if (p == NULL || Xfer == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    /* the pipe's close begun: refused, as after admission closed */
    if (!Enter(p)) {
        return RDCU_E_REFUSED;
    }
    s = Submit(p, Xfer);
    Leave(p);
    return s;
}

/* ---- Kept transfers (record 0038; section 5.2, "Kept") ------------- */

BOOLEAN UsbXferHold(USB_HC *Hc, USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;

    if (X->Req == NULL) {
        return FALSE;
    }
    USB_COUNT(Hc, RDCU_CTLC_XFERS_KEPT);
    Unout(p, X);
    p->Kept = 1;
    /* the device's mark, which outlives the pipe's close (a reset's and a
       select's refusal; question 1240) */
    p->Dev->KeptAny = 1;
    if (p->Iface < USB_DL_ALT_MAX && p != &p->Dev->Ep0) {
        p->Dev->KeptIfs |= 1UL << p->Iface;
    }
    /* refused after the start's end: held and not told, counted */
    (void)RdcuKeptHold(Hc->Kept, Hc->Host, X->Req);
    Satisfy(p);
    return TRUE;
}

/* ---- The entries' parts of the lifecycle --------------------------- */

void UsbDlDeferred(USB_HC *Hc)
{
    OS_IRQL irql;
    USB_PIPE **at;
    USB_PIPE *p;
    BOOLEAN ended = FALSE;
    BOOLEAN left;
    BOOLEAN cancelled = Cancelled(Hc);

    irql = HsLock(Hc);
    at = &Hc->FeedHead;
    while ((p = *at) != NULL) {
        left = (BOOLEAN)(p->HeldHead != NULL);
        if (!cancelled && Feed(p, &left)) {
            ended = TRUE;
        }
        if (!left) {
            *at = p->FeedNext;
            p->FeedNext = NULL;
            p->Fed = 0;
        } else {
            at = &p->FeedNext;
        }
    }
    HsUnlock(Hc, irql);
    if (ended) {
        HsKick(Hc);
    }
    /* after the core's completions of this run (rdcukept.h) */
    RdcuKeptTell(Hc->Kept, Hc->Host);
    Reap(Hc, FALSE);
}

void UsbDlStart(USB_HC *Hc)
{
    RdcuKeptReset(Hc->Kept);
    Hc->AskHead = NULL;
    Hc->FeedHead = NULL;
    Hc->KeptStart = 0;
}

/* Work context after queued completions, delivery drained, no lock held. */
void UsbDlReleaseNotices(USB_HC *Hc)
{
    /* the start's end: what is still queued told, then RdcuSvcKeptDone,
       once for a start a stop followed (record 0038) */
    if (Hc->KeptStart) {
        RdcuKeptEnd(Hc->Kept, Hc->Host);
        Hc->KeptStart = 0;
    }
}

/* Work context after backend release proved safe, no lock held. */
void UsbDlRelease(USB_HC *Hc)
{
    OS_IRQL irql;
    USB_XFER *free;
    int i;

    Reap(Hc, TRUE);
    /* the default pipes' free requests, every callback having run */
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *d = HsDev(Hc, i);
        free = NULL;
        irql = HsLock(Hc);
        if (!d->InUse && d->Ep0.OutHead == NULL && d->Ep0.Entering == 0) {
            free = d->Ep0.Free;
            d->Ep0.Free = NULL;
            Unlist(Hc, &d->Ep0);
        }
        HsUnlock(Hc, irql);
        FreeList(free);
    }
}

/* ---- Presentation (question 1161) ---------------------------------- */

void UsbDlArrival(USB_DEV *Dev)
{
    OS_IRQL irql;

    /* a hub is the core's own */
    if (Dev->IsHub) {
        return;
    }
    if (RdcuSvcDevPresent(Dev->Hc->Host, (RDCU_DEV *)(void *)Dev) == RDCU_OK) {
        Dev->Presented = 1;
        irql = HsLock(Dev->Hc);
        USB_COUNT(Dev->Hc, RDCU_CTLC_DEVS_PRESENTED);
        HsUnlock(Dev->Hc, irql);
    }
}

void UsbDlDetach(USB_DEV *Dev)
{
    USB_HC *hc = Dev->Hc;
    OS_IRQL irql;
    USB_PIPE *p;
    UCHAR client;

    if (Dev->Presented) {
        irql = HsLock(hc);
        Dev->Absent = 1;
        USB_COUNT(hc, RDCU_CTLC_DEVS_ABSENT);
        HsUnlock(hc, irql);
        Dev->Presented = 0;
        Dev->Ticket = RdcuSvcDevAbsent(hc->Host, (RDCU_DEV *)(void *)Dev);
    }
    /* every pipe the host left open, or whose close the cancel word ended,
       closed now (question 1163), and a select's reservations (question
       1235) */
    for (;;) {
        for (p = Dev->Pipes; p != NULL && !p->Client && !p->Reserve; p = p->DevNext) {
        }
        if (p == NULL) {
            break;
        }
        /* with the cancel word set a submit may still be in it: Spend
           then leaves it on USB_HC.Spent (MayFree) */
        client = p->Client;
        (void)Shut(p);
        UsbClosePipe(p);
        Spend(p);
        /* a host's pipe closed here, once (record 0072, section 3) */
        if (client) {
            irql = HsLock(hc);
            USB_COUNT(hc, RDCU_CTLC_PIPES_CLOSED);
            HsUnlock(hc, irql);
        }
    }
}

BOOLEAN UsbDlSlotFree(USB_HC *Hc, USB_DEV *Dev)
{
    OS_IRQL irql;
    USB_PIPE *p;
    USB_XFER *free = NULL;
    BOOLEAN busy;

    /* the absence's ticket (question 1162), outside the lock: the service
       is not in its list */
    if (Dev->Ticket != 0) {
        if (!RdcuSvcDevAbsentDone(Hc->Host, Dev->Ticket)) {
            return FALSE;
        }
        Dev->Ticket = 0;
    }
    irql = HsLock(Hc);
    busy = (BOOLEAN)(Dev->Ep0.OutHead != NULL || Dev->Ep0.Entering != 0);
    for (p = Hc->Spent; p != NULL && !busy; p = p->SpentNext) {
        if (p->Dev == Dev && (p->OutHead != NULL || p->Entering != 0)) {
            busy = TRUE;
        }
    }
    if (!busy) {
        free = Dev->Ep0.Free;
        Dev->Ep0.Free = NULL;
        Unlist(Hc, &Dev->Ep0);
    }
    HsUnlock(Hc, irql);
    FreeList(free);
    return (BOOLEAN)!busy;
}

/* ---- The device's entries (section 6.3) ---------------------------- */

RDCU_STATUS UsbDlDevInfo(RDCU_DEV *Dev, RDCU_DEV_INFO *Info)
{
    USB_DEV *d = DEV_OF(Dev);
    USB_HC *hc;

    if (d == NULL || Info == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    if (d->Absent) {
        return RDCU_E_GONE;
    }
    hc = d->Hc;
    UsbMemSet(Info, 0, sizeof(RDCU_DEV_INFO));
    switch (d->Speed) {
    case USB_SPEED_LOW:     Info->Speed = RDCU_SPEED_LOW; break;
    case USB_SPEED_HIGH:    Info->Speed = RDCU_SPEED_HIGH; break;
    case USB_SPEED_SUPER:   Info->Speed = RDCU_SPEED_SUPER; break;
    default:                Info->Speed = RDCU_SPEED_FULL; break;
    }
    UsbMemCpy(Info->Device, d->DevDesc, sizeof(Info->Device));
    Info->Config = d->Config;
    Info->ConfigLength = d->ConfigLen;
    Info->Port = d->Port;
    Info->Parent = d->Parent != NULL ? (RDCU_DEV *)(void *)d->Parent : (RDCU_DEV *)RDCU_NULL;
    Info->Serial = d->SerialLen != 0 ? d->SerialDesc : (const RDCU_U8 *)RDCU_NULL;
    Info->SerialLength = d->SerialLen;
    Info->Route = d->Parent != NULL ? d->Route : 0;
    Info->Generation = d->Gen;
    Info->MaxTransfer = hc->MaxXfer;
    Info->SgMax = hc->SgMax;
    Info->IsoOk = hc->IsoOk ? RDCU_TRUE : RDCU_FALSE;
    Info->QueueOk = hc->QueueOk ? RDCU_TRUE : RDCU_FALSE;
    Info->MaxControl = MaxControl(d);
    /* The transaction translators (0.19, record 0066): the hub class's
       HubMtt, set by HubAttach before any device behind the hub exists and
       fixed while it is attached (record 0046, section 3.2; an attached hub
       is not presented, UsbDlArrival, and a host reaches it as a child's
       Parent), and the TT hub's port that UsbDevAttach gave a full- or
       low-speed device behind it. */
    Info->HubMtt = d->HubMtt ? RDCU_TRUE : RDCU_FALSE;
    Info->TtPort = d->TtHub != NULL ? (RDCU_U32)d->TtPort : 0;
    Info->Address = d->Address;     /* 0.51, record 0127 */
    return RDCU_OK;
}

RDCU_PIPE *UsbDlDevPipe0(RDCU_DEV *Dev)
{
    USB_DEV *d = DEV_OF(Dev);

    if (d == NULL) {
        return (RDCU_PIPE *)RDCU_NULL;
    }
    return (RDCU_PIPE *)(void *)&d->Ep0;
}

/* ---- The isochronous slice's entries (record 0063, section 4.2) ---- */

RDCU_STATUS UsbDlCtlFrame(RDCU_CTL *Ctl, RDCU_FRAME *Now)
{
    USB_HC *hc = (USB_HC *)(void *)Ctl;
    ULONG f;
    ULONG u;

    if (hc == NULL || Now == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    /* a core that keeps no axis yet (question 1319) */
    if (hc->Ops->FrameRead == NULL) {
        return RDCU_E_NOT_SUPPLIED;
    }
    if (UsbFrame(hc, &f, &u) != USB_OK) {
        return RDCU_E_PARAM;
    }
    Now->Frame = f;
    Now->Microframe = u;
    return RDCU_OK;
}

RDCU_STATUS UsbDlPipeIsoInfo(RDCU_PIPE *Pipe, RDCU_ISO_INFO *Info)
{
    USB_PIPE *p = PIPE_OF(Pipe);
    USB_ISO_INFO i;
    int r;

    if (p == NULL || Info == RDCU_NULL || p->Type != USB_EP_ISOCH) {
        return RDCU_E_PARAM;
    }
    if (p->Dev->Hc->Ops->FrameRead == NULL) {
        return RDCU_E_NOT_SUPPLIED;
    }
    /* RDCU_E_GONE once the device's absence notice has begun, as
       RdcuDevInfo: UsbIsoInfo's USB_ERR_NODEV in the contract build */
    r = UsbIsoInfo(p, &i);
    if (r != USB_OK) {
        return UsbCtlStatus(r);
    }
    Info->Frame = i.Frame;
    Info->Microframe = i.Microframe;
    Info->IntervalUframes = i.IntervalUframes;
    Info->MaxPackets = i.MaxPackets;
    Info->MaxPacketBytes = i.MaxPacketBytes;
    Info->Lead = i.Lead;
    Info->Ahead = i.Ahead;
    Info->Behind = i.Behind;
    Info->Span = i.Span;
    Info->Flags = i.Flags;
    return RDCU_OK;
}

RDCU_U32 UsbDlDevControl(RDCU_DEV *Dev, const RDCU_U8 *Setup, RDCU_U32 Length, RDCU_U32 Policy,
                         RDCU_U32 *Bytes)
{
    USB_DEV *d = DEV_OF(Dev);
    ULONG got = 0;
    int r;

    if (Bytes != RDCU_NULL) {
        *Bytes = 0;
    }
    if (d == NULL || Setup == RDCU_NULL || RetainedUsb11Sleep(d->Hc)) {
        return RDCU_CTL_NOT_SENT;
    }
    if (d->Hc->Type == HC_UHCI && GET16(Setup + 6) == Length && Length > MaxControl(d)) {
        UsbLog(LOG_ERR, "device %u: UHCI client control length %u exceeds %u\n",
               d->Index, (ULONG)Length, MaxControl(d));
        return RDCU_CTL_NOT_SENT;
    }
    /* what this form does not take, or a device going (question 1164); the
       port reset's gate, passed inside Restore (question 1236) */
    if (Gated(d, USB_DL_RESET_RESTORE) || d->Gone || d->Absent || d->SyncLeft || GET16(Setup + 6) != Length || Length > USB_DEV_DATA_MAX ||
        (!(Setup[0] & USB_RT_IN) && Length != 0)) {
        return RDCU_CTL_NOT_SENT;
    }
    r = UsbControl(d, Setup[0], Setup[1], GET16(Setup + 2), GET16(Setup + 4), (USHORT)Length, NULL,
                   DL_CONTROL_MS, &got);
    if (Bytes != RDCU_NULL) {
        *Bytes = (RDCU_U32)got;
    }
    switch (r) {
    case USB_OK:
        return RDCU_CTL_DONE;
    case USB_ERR_STALL:
        return RDCU_CTL_STALLED;
    case USB_ERR_NODEV:
    case USB_ERR_BUSY:
    case USB_ERR_PARAM:
        return RDCU_CTL_NOT_SENT;
    case USB_ERR_TIMEOUT:
        return Policy == RDCU_CTL_POLICY_WITHDRAW ? RDCU_CTL_NOT_SENT : RDCU_CTL_FAILED;
    default:
        return RDCU_CTL_FAILED;
    }
}

RDCU_U32 UsbDlDevControlData(RDCU_DEV *Dev, void *Buffer, RDCU_U32 Max)
{
    USB_DEV *d = DEV_OF(Dev);
    ULONG n;

    if (d == NULL || Buffer == RDCU_NULL || d->Page == NULL) {
        return 0;
    }
    n = (d->CtlXfer.DirIn && d->CtlXfer.Status == USB_OK) ? d->CtlXfer.Actual : 0;
    if (n > Max) {
        n = Max;
    }
    UsbMemCpy(Buffer, d->Page + USB_DEV_DATA_OFF, n);
    return (RDCU_U32)n;
}

/* ---- A pipe's open, close and reset (P2, P4) ----------------------- */

/* The alternate interface N has selected (question 1237): 0 for one
   numbered USB_DL_ALT_MAX or above, which the device layer never selects */
static UCHAR AltOf(USB_DEV *D, UCHAR N)
{
    return (UCHAR)(N < USB_DL_ALT_MAX ? D->AltSel[N] : 0);
}

RDCU_STATUS UsbDlPipeOpen(RDCU_DEV *Dev, const RDCU_U8 *Endpoint, RDCU_PIPE **Pipe)
{
    USB_DEV *d = DEV_OF(Dev);
    USB_HC *hc;
    const UCHAR *at;
    const UCHAR *end;
    const UCHAR *ifd = NULL;
    USB_PIPE *p;
    USB_PIPE *q;
    USB_XFER *s;
    OS_IRQL irql;
    int r;

    if (Pipe == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    *Pipe = (RDCU_PIPE *)RDCU_NULL;
    if (d == NULL || Endpoint == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    /* the port reset's gate, passed inside Restore (question 1236) */
    if (Gated(d, USB_DL_RESET_RESTORE)) {
        return RDCU_E_BUSY;
    }
    hc = d->Hc;
    if (d->Gone || d->Absent) {
        return RDCU_E_GONE;
    }
    if (hc->Shut || !hc->Running) {
        return RDCU_E_REFUSED;
    }
    if (RetainedUsb11Sleep(hc)) {
        return RDCU_E_BUSY;
    }
    /* a selection that failed after a change (record 0071, section 10) */
    if (d->Unsettled) {
        return RDCU_E_IO;
    }
    /* an endpoint descriptor of the active configuration, found by walking
       it, of the alternate its interface has selected (question 1237), or
       one the standing selection reserved (0.23) */
    if (d->Config == NULL) {
        return RDCU_E_PARAM;
    }
    end = d->Config + d->ConfigLen;
    for (at = d->Config; at != NULL && at < end && at != Endpoint; at = UsbNextDesc(at, end)) {
        if (at[1] == USB_DT_INTERFACE) {
            ifd = at;
        }
    }
    if (at != Endpoint || at + 7 > end || at[0] < 7 || at[1] != USB_DT_ENDPOINT || ifd == NULL ||
        (at[2] & 0x0F) == 0) {
        return RDCU_E_PARAM;
    }
    /* open already, or reserved by the select of its alternate, whose pipe
       is taken as it stands, its bandwidth held since before SET_INTERFACE
       (question 1235), or by a configuration's selection of its alternate,
       whatever alternate its interface ended at (record 0071, section 10):
       the reservation's own interface and alternate; else an endpoint of
       the alternate selected */
    for (q = d->Pipes; q != NULL; q = q->DevNext) {
        if (q->Endpoint == (at[2] & 0x0F) && q->DirIn == ((at[2] & 0x80) ? 1 : 0)) {
            break;
        }
    }
    if (q != NULL ? (!q->Reserve || q->Iface != ifd[2] || q->Alt != ifd[3]) : ifd[3] != AltOf(d, ifd[2])) {
        return RDCU_E_PARAM;
    }
    if ((at[3] & 3) == USB_EP_ISOCH && !hc->IsoOk) {
        return RDCU_E_NOT_SUPPLIED;
    }
    /* a control endpoint but the default pipe: a client's setup packet has
       one place, the device's page, which the default pipe's one transfer
       given at a time keeps from being shared (question 1158) */
    if ((at[3] & 3) == USB_EP_CONTROL) {
        return RDCU_E_NOT_SUPPLIED;
    }
    s = (USB_XFER *)OsAlloc(sizeof(USB_XFER));
    if (s == NULL) {
        return RDCU_E_NOMEM;
    }
    UsbMemSet(s, 0, sizeof(USB_XFER));
    if (q != NULL) {
        p = q;
        p->Reserve = 0;
    } else {
        p = (USB_PIPE *)OsAlloc(sizeof(USB_PIPE));
        if (p == NULL) {
            OsFree(s);
            return RDCU_E_NOMEM;
        }
        r = UsbOpenPipe(d, p, at);
        if (r != USB_OK) {
            OsFree(p);
            OsFree(s);
            return UsbCtlStatus(r);
        }
        p->Iface = ifd[2];
        p->Alt = ifd[3];
    }
    /* its spare, taken at the open (section 6.5) */
    p->Free = s;
    irql = HsLock(d->Hc);
    p->Client = 1;
    /* a reservation given back at a close (GiveBack) open to submits again */
    p->Closing = 0;
    USB_COUNT(d->Hc, RDCU_CTLC_PIPES_OPENED);
    HsUnlock(d->Hc, irql);
    *Pipe = (RDCU_PIPE *)(void *)p;
    return RDCU_OK;
}

/* RdcuPipeClose's body, the entry's and the device layer's own (a select's
   pipes, a reset's, a reservation): closed to submits, the work form of
   the cancel, then the close. RDCU_OK, RDCU_E_KEPT (closed, its storage
   kept), or RDCU_E_CANCELLED (left to the stop, its storage kept to the
   release; question 1163). Work context, no lock held. */
static RDCU_STATUS ClosePipe(USB_PIPE *p)
{
    OS_IRQL irql;
    RDCU_STATUS s;
    BOOLEAN kept;

    s = Shut(p);
    if (s == RDCU_OK) {
        s = CancelWork(p);
    }
    if (s == RDCU_E_CANCELLED) {
        /* closed by the stop, its storage kept to the release (question
           1163) */
        irql = HsLock(p->Dev->Hc);
        p->Late = 1;
        HsUnlock(p->Dev->Hc, irql);
        return s;
    }
    kept = (BOOLEAN)(p->Kept != 0);
    UsbClosePipe(p);
    Spend(p);
    return kept ? RDCU_E_KEPT : RDCU_OK;
}

/* A client's pipe of an alternate its interface has not selected, which
   only a configuration's selection reserves (record 0071, section 10):
   drained as ClosePipe drains it, then given back to the reservation, not
   closed in the core, so that the standing selection's open takes it
   again (rdcuhost.h, RdcuPipeOpen, 0.23). RDCU_OK; RDCU_E_KEPT or
   RDCU_E_CANCELLED as ClosePipe, which closes it then. Work context, no
   lock held. */
static RDCU_STATUS GiveBack(USB_PIPE *p)
{
    USB_HC *hc = p->Dev->Hc;
    OS_IRQL irql;
    RDCU_STATUS s;
    USB_XFER *free;

    s = Shut(p);
    if (s == RDCU_OK) {
        s = CancelWork(p);
    }
    if (s != RDCU_OK || p->Kept) {
        /* ClosePipe's ends: its storage kept, or closed with a kept one */
        if (s == RDCU_E_CANCELLED) {
            irql = HsLock(hc);
            p->Late = 1;
            HsUnlock(hc, irql);
            return s;
        }
        UsbClosePipe(p);
        Spend(p);
        return RDCU_E_KEPT;
    }
    irql = HsLock(hc);
    free = p->Free;
    p->Free = NULL;
    p->Client = 0;
    p->Reserve = 1;
    /* Closing stays set: a submit on the old handle is refused until the
       open takes the reservation again */
    HsUnlock(hc, irql);
    FreeList(free);
    return RDCU_OK;
}

RDCU_STATUS UsbDlPipeClose(RDCU_PIPE *Pipe)
{
    USB_PIPE *p = PIPE_OF(Pipe);
    USB_HC *hc;
    OS_IRQL irql;
    RDCU_STATUS s;

    if (p == NULL || !p->Client) {
        return RDCU_E_PARAM;
    }
    /* the port reset's gate, passed inside Begin (question 1236) */
    if (Gated(p->Dev, USB_DL_RESET_BEGIN)) {
        return RDCU_E_BUSY;
    }
    hc = p->Dev->Hc;
    s = (p->Iface < USB_DL_ALT_MAX && p->Alt != AltOf(p->Dev, p->Iface)) ? GiveBack(p) : ClosePipe(p);
    /* closed: counted once; one the cancel word ended is counted by the
       detach's close that follows (record 0072, section 3) */
    if (s == RDCU_OK || s == RDCU_E_KEPT) {
        irql = HsLock(hc);
        USB_COUNT(hc, RDCU_CTLC_PIPES_CLOSED);
        HsUnlock(hc, irql);
    }
    return s;
}

RDCU_STATUS UsbDlPipeReset(RDCU_PIPE *Pipe)
{
    USB_PIPE *p = PIPE_OF(Pipe);
    RDCU_STATUS s;

    OS_IRQL irql;

    if (p == NULL || !p->Client) {
        return RDCU_E_PARAM;
    }
    /* the port reset's gate, never passed (question 1236) */
    if (p->Dev->ResetStep != 0 || RetainedUsb11Sleep(p->Dev->Hc)) {
        return RDCU_E_BUSY;
    }
    /* closed to submits through the cancel, CLEAR_FEATURE and the core's
       reset of its endpoint, which may take back what it was given; open
       again on every return */
    s = Shut(p);
    if (s == RDCU_OK) {
        s = CancelWork(p);
    }
    if (s == RDCU_OK) {
        s = p->Kept ? RDCU_E_KEPT : UsbCtlStatus(UsbClearHalt(p));
    }
    irql = HsLock(p->Dev->Hc);
    p->Closing = 0;
    HsUnlock(p->Dev->Hc, irql);
    return s;
}

/* ---- An alternate's selection (P3; step 7's rest) ------------------- */

/* The interface descriptor of interface N at alternate A in the
   configuration descriptor Cfg of Len bytes, or NULL. Any context. */
static const UCHAR *FindIfIn(const UCHAR *Cfg, ULONG Len, ULONG N, ULONG A)
{
    const UCHAR *end = Cfg + Len;
    const UCHAR *at;

    for (at = Cfg; at != NULL && at < end; at = UsbNextDesc(at, end)) {
        if (at[1] == USB_DT_INTERFACE && at[0] >= 9 && at + 9 <= end && at[2] == N && at[3] == A) {
            return at;
        }
    }
    return NULL;
}

/* The same in D's active configuration. Any context. */
static const UCHAR *FindIf(USB_DEV *D, ULONG N, ULONG A)
{
    return FindIfIn(D->Config, D->ConfigLen, N, A);
}

/* Whether interface N has no alternate but 0 in D's active configuration.
   Any context. */
static BOOLEAN OnlyDefault(USB_DEV *D, UCHAR N)
{
    const UCHAR *end = D->Config + D->ConfigLen;
    const UCHAR *at;

    for (at = D->Config; at != NULL && at < end; at = UsbNextDesc(at, end)) {
        if (at[1] == USB_DT_INTERFACE && at[0] >= 9 && at + 9 <= end && at[2] == N && at[3] != 0) {
            return FALSE;
        }
    }
    return TRUE;
}

/* Each pipe of interface N that the device layer opened, a client's or a
   reservation, drained and closed (ClosePipe). RDCU_OK, or
   RDCU_E_CANCELLED at the first close the cancel word ended; *Kept: one
   was closed with a request held kept. Work context, no lock held. */
static RDCU_STATUS CloseIface(USB_DEV *D, UCHAR N, BOOLEAN *Kept)
{
    USB_PIPE *p;
    RDCU_STATUS s;

    for (;;) {
        /* the cancel word: nothing more closed, the stop's */
        if (Cancelled(D->Hc)) {
            return RDCU_E_CANCELLED;
        }
        for (p = D->Pipes; p != NULL && !((p->Client || p->Reserve) && p->Iface == N); p = p->DevNext) {
        }
        if (p == NULL) {
            return RDCU_OK;
        }
        s = ClosePipe(p);
        if (s == RDCU_E_CANCELLED) {
            return s;
        }
        if (s == RDCU_E_KEPT) {
            *Kept = TRUE;
        }
    }
}

/* The periodic endpoints of the alternate whose interface descriptor is
   Ifd, in a configuration descriptor ending at End, reserved in the core's
   own budget (usbsched.c, record 0021): each opened as a pipe of the
   device layer's (USB_PIPE.Reserve), which the core's open charges and
   refuses with USB_ERR_NOBW when it does not fit (question 1235); with All
   its bulk endpoints too, which a configuration's selection reserves so
   that an open takes any endpoint of its pairs (record 0071, section 10).
   An isochronous one where the core takes none, a control one, and an
   endpoint some pipe has open already, are passed over. RDCU_OK, or the
   first open's refusal, the reservations made before it left for the
   caller. Work context, no lock held. */
static RDCU_STATUS Reserve(USB_DEV *D, const UCHAR *Ifd, const UCHAR *End, BOOLEAN All)
{
    const UCHAR *end = End;
    const UCHAR *at;
    USB_PIPE *p;
    USB_PIPE *q;
    UCHAR type;
    int r;

    for (at = UsbNextDesc(Ifd, end); at != NULL && at < end && at[1] != USB_DT_INTERFACE;
         at = UsbNextDesc(at, end)) {
        if (at[1] != USB_DT_ENDPOINT || at[0] < 7 || at + 7 > end || (at[2] & 0x0F) == 0) {
            continue;
        }
        type = (UCHAR)(at[3] & 3);
        if (type != USB_EP_INTERRUPT && (type != USB_EP_ISOCH || !D->Hc->IsoOk) && (type != USB_EP_BULK || !All)) {
            continue;
        }
        for (q = D->Pipes; q != NULL; q = q->DevNext) {
            if (q->Endpoint == (at[2] & 0x0F) && q->DirIn == ((at[2] & 0x80) ? 1 : 0)) {
                break;
            }
        }
        if (q != NULL) {
            continue;
        }
        /* the cancel word: nothing more opened, those made given back by
           the caller */
        if (Cancelled(D->Hc)) {
            return RDCU_E_CANCELLED;
        }
        p = (USB_PIPE *)OsAlloc(sizeof(USB_PIPE));
        if (p == NULL) {
            return RDCU_E_NOMEM;
        }
        r = UsbOpenPipe(D, p, at);
        if (r != USB_OK) {
            OsFree(p);
            return UsbCtlStatus(r);
        }
        p->Reserve = 1;
        p->Iface = Ifd[2];
        p->Alt = Ifd[3];
    }
    return RDCU_OK;
}

/* The reservations of interface N given back (ClosePipe). Work context,
   no lock held. */
static void Unreserve(USB_DEV *D, UCHAR N)
{
    USB_PIPE *p;

    for (;;) {
        for (p = D->Pipes; p != NULL && !(p->Reserve && p->Iface == N); p = p->DevNext) {
        }
        if (p == NULL || ClosePipe(p) == RDCU_E_CANCELLED) {
            return;
        }
    }
}

RDCU_STATUS UsbDlDevSelectAlt(RDCU_DEV *Dev, RDCU_U32 Interface, RDCU_U32 Alternate)
{
    USB_DEV *d = DEV_OF(Dev);
    USB_HC *hc;
    const UCHAR *ifd;
    RDCU_STATUS s;
    BOOLEAN kept = FALSE;
    UCHAR n;
    int r;

    if (d == NULL) {
        return RDCU_E_PARAM;
    }
    /* the port reset's gate, passed inside Restore (question 1236) */
    if (Gated(d, USB_DL_RESET_RESTORE)) {
        return RDCU_E_BUSY;
    }
    hc = d->Hc;
    if (d->Gone || d->Absent) {
        return RDCU_E_GONE;
    }
    if (hc->Shut || !hc->Running) {
        return RDCU_E_REFUSED;
    }
    if (RetainedUsb11Sleep(hc)) {
        return RDCU_E_BUSY;
    }
    /* a selection that failed after a change (record 0071, section 10) */
    if (d->Unsettled) {
        return RDCU_E_IO;
    }
    if (d->Config == NULL || Interface > 255 || Alternate > 255) {
        return RDCU_E_PARAM;
    }
    ifd = FindIf(d, Interface, Alternate);
    if (ifd == NULL) {
        return RDCU_E_PARAM;
    }
    /* a limit of these cores' device layer (question 1237) */
    if (Interface >= USB_DL_ALT_MAX) {
        return RDCU_E_NOT_SUPPLIED;
    }
    n = (UCHAR)Interface;
    /* the cancel word, read before each step that closes, reserves or sends
       (an empty drain reads it nowhere): RDCU_E_CANCELLED, nothing more
       done, the stop's */
    if (Cancelled(hc)) {
        return RDCU_E_CANCELLED;
    }
    /* the interface's pipes drained and closed, its earlier reservations
       given back with them (P3) */
    s = CloseIface(d, n, &kept);
    if (s != RDCU_OK) {
        return s;
    }
    /* a pipe of the interface closed earlier with a transfer kept counts
       as one closed now (question 1235) */
    if (d->KeptIfs & (1UL << n)) {
        kept = TRUE;
    }
    if (kept) {
        return RDCU_E_KEPT;
    }
    if (Cancelled(hc)) {
        return RDCU_E_CANCELLED;
    }
    /* the new alternate's periodic endpoints reserved before SET_INTERFACE
       (USB 2.0, 9.4.10), so that RDCU_E_NOBW leaves the device at the
       alternate it had (question 1235) */
    s = Reserve(d, ifd, d->Config + d->ConfigLen, FALSE);
    if (s != RDCU_OK) {
        Unreserve(d, n);
        return s;
    }
    if (Cancelled(hc)) {
        Unreserve(d, n);
        return RDCU_E_CANCELLED;
    }
    r = UsbSetInterface(d, n, (UCHAR)Alternate);
    /* USB 2.0, 9.4.10: a device that supports only a default setting for
       an interface may answer SET_INTERFACE with a STALL; asked for that
       setting, it is selected (question 1238) */
    if (r == USB_ERR_STALL && Alternate == 0 && OnlyDefault(d, n)) {
        r = USB_OK;
    }
    if (r != USB_OK) {
        Unreserve(d, n);
        return UsbCtlStatus(r);
    }
    d->AltSel[n] = (UCHAR)Alternate;
    return RDCU_OK;
}

/* ---- A device's reset (P5; step 7's rest) --------------------------- */

/* The reset ended: another may be admitted. Work context, no lock held. */
static void EndReset(USB_DEV *D)
{
    OS_IRQL irql = HsLock(D->Hc);

    D->Resetting = 0;
    HsUnlock(D->Hc, irql);
}

static void SetStep(USB_DEV *D, UCHAR Step)
{
    OS_IRQL irql = HsLock(D->Hc);

    D->ResetStep = Step;
    HsUnlock(D->Hc, irql);
}

/* Every pipe of D the device layer opened, the reservations among them,
   drained and closed (ClosePipe). RDCU_OK, or RDCU_E_CANCELLED at the
   cancel word or the first close it ended; *Kept: one was closed with a
   request held kept. Work context, no lock held. */
static RDCU_STATUS CloseAll(USB_DEV *D, BOOLEAN *Kept)
{
    USB_PIPE *p;
    RDCU_STATUS s;

    for (;;) {
        /* the cancel word: nothing more closed, the stop's */
        if (Cancelled(D->Hc)) {
            return RDCU_E_CANCELLED;
        }
        for (p = D->Pipes; p != NULL && !p->Client && !p->Reserve; p = p->DevNext) {
        }
        if (p == NULL) {
            return RDCU_OK;
        }
        s = ClosePipe(p);
        if (s == RDCU_E_CANCELLED) {
            return s;
        }
        if (s == RDCU_E_KEPT) {
            *Kept = TRUE;
        }
    }
}

/* RdcuDevReset's drain: every pipe of D the device layer opened closed
   (CloseAll), then the client's requests of the default pipe ended (the
   core's own are on no outstanding list, question 1156). RDCU_OK, or
   RDCU_E_CANCELLED; *Kept: a request of the device was held kept. Work
   context, no lock held. */
static RDCU_STATUS Drain(USB_DEV *D, BOOLEAN *Kept)
{
    OS_IRQL irql;
    RDCU_STATUS s;

    s = CloseAll(D, Kept);
    if (s != RDCU_OK) {
        return s;
    }
    /* the gate refuses a client's submit already; Shut waits for one still
       in the pipe, and the default pipe opens again to the gate's rule */
    s = Shut(&D->Ep0);
    if (s == RDCU_OK) {
        s = CancelWork(&D->Ep0);
    }
    irql = HsLock(D->Hc);
    D->Ep0.Closing = 0;
    /* a request of the device held kept, on any pipe it has had, a pipe
       Begin closed or one closed before the reset among them */
    if (D->KeptAny) {
        *Kept = TRUE;
    }
    HsUnlock(D->Hc, irql);
    return s;
}

/* D detached (its absence notice) and forgotten by its port, which the
   work entry's next pass, or its hub's next service, reads again as a new
   connection: it resets the port and enumerates and presents what it finds
   there (question 1239). Work context, no lock held; may wait. */
static void DropDev(USB_DEV *D)
{
    USB_HC *hc = D->Hc;
    UCHAR port = D->Port;

    if (D->Gone || !D->InUse) {
        return;
    }
    if (D->Parent != NULL) {
        HubDropChild(D);
    } else {
        UsbDevDetach(D);
        if (port >= 1 && port <= hc->NumPorts && hc->RootDev[port] == D) {
            hc->RootDev[port] = NULL;
            hc->PortRetry[port] = 0;
        }
    }
    HsWake(hc);
}

RDCU_STATUS UsbDlDevReset(RDCU_DEV *Dev, RDCU_U32 Kind)
{
    USB_DEV *d = DEV_OF(Dev);
    USB_HC *hc;
    OS_IRQL irql;
    RDCU_STATUS s;
    BOOLEAN kept = FALSE;
    BOOLEAN drop = FALSE;
    UCHAR unsettled;
    int r;

    if (d == NULL || (Kind != RDCU_RESET_PORT && Kind != RDCU_RESET_CYCLE)) {
        return RDCU_E_PARAM;
    }
    hc = d->Hc;
    /* admitted: the gate closed before Begin, in one hold with the tests
       of a reset already running, which a reset asked from inside an
       upcall of it meets first, its absence's among them (rdcuhost.h,
       RdcuDevReset), of the device gone, admission closed and sleep */
    irql = HsLock(hc);
    if (d->Resetting) {
        s = RDCU_E_BUSY;
    } else if (d->Gone || d->Absent) {
        s = RDCU_E_GONE;
    } else if (hc->Shut || !hc->Running) {
        s = RDCU_E_REFUSED;
    } else if (RetainedUsb11Sleep(hc)) {
        s = RDCU_E_BUSY;
    } else {
        s = RDCU_OK;
        USB_COUNT(hc, RDCU_CTLC_DEV_RESETS);
        d->Resetting = 1;
        d->ResetStep = (UCHAR)(Kind == RDCU_RESET_PORT ? USB_DL_RESET_BEGIN : USB_DL_RESET_RUN);
    }
    HsUnlock(hc, irql);
    if (s != RDCU_OK) {
        return s;
    }

    if (Kind == RDCU_RESET_CYCLE) {
        /* drained, then the absence notice and the port read again by the
           work entry, whatever the drain answered: the device is not valid
           after an admitted cycle (question 1239). With the cancel word set
           the stop detaches it. */
        s = Drain(d, &kept);
        if (s == RDCU_OK && kept) {
            s = RDCU_E_KEPT;
        }
        if (s != RDCU_E_CANCELLED) {
            DropDev(d);
        }
        SetStep(d, 0);
        EndReset(d);
        return s;
    }

    /* step 1: Begin, inside which the host's cancels and closes pass; then
       the drain, the port reset and the configuration set again */
    RdcuSvcDevResetBegin(hc->Host, Dev);
    SetStep(d, USB_DL_RESET_RUN);
    s = Drain(d, &kept);
    if (s == RDCU_OK && kept) {
        /* nothing more: the port is not reset */
        s = RDCU_E_KEPT;
    }
    /* the cancel word set since the drain (an empty drain waits for
       nothing): no port reset */
    if (s == RDCU_OK && Cancelled(hc)) {
        s = RDCU_E_CANCELLED;
    }
    if (s == RDCU_OK) {
        r = UsbResetDevice(d);
        if (r != USB_OK) {
            /* the cancel word: the stop's; else the device is no longer
               the one it was, and is dropped after End (question 1240) */
            if (Cancelled(hc) || d->SyncLeft) {
                s = RDCU_E_CANCELLED;
            } else {
                s = RDCU_E_GONE;
                drop = TRUE;
            }
        }
    }
    if (s == RDCU_OK && Cancelled(hc)) {
        s = RDCU_E_CANCELLED;
    }
    if (s == RDCU_OK) {
        r = UsbControl(d, USB_RT_OUT | USB_RT_STD | USB_RT_DEVICE, USB_REQ_SET_CONFIGURATION,
                       d->ConfigValue, 0, 0, NULL, 1000, NULL);
        if (r != USB_OK) {
            s = UsbCtlStatus(r);
        }
    }
    if (s == RDCU_OK) {
        /* step 2: every interface at alternate 0, a selection that failed
           settled (record 0071, section 10); Restore, inside which the
           host's selects, opens and synchronous control transfers pass */
        UsbMemSet(d->AltSel, 0, sizeof(d->AltSel));
        unsettled = d->Unsettled;
        d->Unsettled = 0;
        SetStep(d, USB_DL_RESET_RESTORE);
        s = RdcuSvcDevResetRestore(hc->Host, Dev);
        /* settled only by a reset that succeeds */
        if (s != RDCU_OK) {
            d->Unsettled = unsettled;
        }
    }
    /* no memory to set the configuration again or for Restore to open its
       pipes: the device is not left presented with none of them, but
       dropped, to be enumerated again (design record 0122) */
    if (s == RDCU_E_NOMEM && !Cancelled(hc) && !d->SyncLeft) {
        UsbLog(LOG_ERR, "device %u: no memory to set it up again after its reset; dropped\n", d->Address);
        drop = TRUE;
    }
    /* step 3: the gate lifted, End with the answer */
    SetStep(d, 0);
    RdcuSvcDevResetEnd(hc->Host, Dev, s);
    if (drop) {
        DropDev(d);
    }
    /* a reset asked from inside End or the drop's absence was busy */
    EndReset(d);
    return s;
}


/* ---- A configuration's selection (record 0071, section 10) ---------- */

/* The pairs of a selection given no list (select RDCU_NULL): every
   interface of the descriptor Cfg of Len bytes at alternate 0, each once,
   in the descriptor's order, written into Pairs (USB_DL_ALT_MAX pairs'
   room). Their number, or 0xFFFFFFFF for an interface numbered
   USB_DL_ALT_MAX or more, or a walk that stops short of Len, as the xHCI
   core's adapter counts them. Any context. */
static ULONG FirstAlts(const UCHAR *Cfg, ULONG Len, UCHAR *Pairs)
{
    ULONG at = 0;
    ULONG n = 0;
    ULONG seen = 0;
    ULONG len;

    while (at < Len) {
        if (at + 2 > Len) {
            return 0xFFFFFFFFUL;
        }
        len = Cfg[at];
        if (len < 2 || at + len > Len) {
            return 0xFFFFFFFFUL;
        }
        if (Cfg[at + 1] == USB_DT_INTERFACE && len >= 9 && Cfg[at + 3] == 0) {
            if (Cfg[at + 2] >= USB_DL_ALT_MAX) {
                return 0xFFFFFFFFUL;
            }
            if ((seen & (1UL << Cfg[at + 2])) == 0) {
                seen |= 1UL << Cfg[at + 2];
                Pairs[2 * n] = Cfg[at + 2];
                Pairs[2 * n + 1] = 0;
                n++;
            }
        }
        at += len;
    }
    return n;
}

/* Whether Count pairs, each an interface and alternate Cfg has, name one
   endpoint twice (rdcuhost.h, RdcuDevSelectConfig: refused): each pair's
   endpoints but endpoint 0 marked by number and direction. Any context. */
static BOOLEAN Twice(const UCHAR *Cfg, ULONG Len, const UCHAR *Pairs, ULONG Count)
{
    const UCHAR *end = Cfg + Len;
    const UCHAR *at;
    ULONG seen = 0;
    ULONG bit;
    ULONG i;

    for (i = 0; i < Count; i++) {
        at = FindIfIn(Cfg, Len, Pairs[2 * i], Pairs[2 * i + 1]);
        for (at = UsbNextDesc(at, end); at != NULL && at[1] != USB_DT_INTERFACE; at = UsbNextDesc(at, end)) {
            if (at[1] != USB_DT_ENDPOINT || at[0] < 7 || (at[2] & 0x0F) == 0) {
                continue;
            }
            bit = 1UL << ((at[2] & 0x0F) | ((at[2] & 0x80) ? 16 : 0));
            if (seen & bit) {
                return TRUE;
            }
            seen |= bit;
        }
    }
    return FALSE;
}

/* The pipes a selection could not drain, the cancel word set: each one
   the device layer opened made the device layer's own (Client clear,
   Reserve set) and closed to submits, so that its handle is invalid
   (rdcuhost.h, RdcuDevSelectConfig: failed, unsettled) while its requests
   end by the stop and the pipe is closed by the detach (UsbDlDetach), its
   storage kept to the release as a close the cancel word ended keeps it.
   A host's pipe counted closed here, once. Work context, no lock held. */
static void Abandon(USB_DEV *D)
{
    USB_HC *hc = D->Hc;
    OS_IRQL irql;
    USB_PIPE *p;

    irql = HsLock(hc);
    for (p = D->Pipes; p != NULL; p = p->DevNext) {
        if (p->Client) {
            USB_COUNT(hc, RDCU_CTLC_PIPES_CLOSED);
            p->Client = 0;
            p->Reserve = 1;
        }
        if (p->Reserve) {
            p->Closing = 1;
        }
    }
    HsUnlock(hc, irql);
}

/* RdcuDevSelectConfig (rdcuhost.h, 0.23; record 0071, section 10). Refused,
   nothing changed: RDCU_E_BUSY in a port reset's gate, which no step
   passes (the reset sets the standing selection again); RDCU_E_GONE;
   RDCU_E_REFUSED with admission closed, as the device's other entries;
   RDCU_E_PARAM for a hub, which is the core's own, for a descriptor short
   of its fixed part, not a configuration descriptor or whose wTotalLength
   is not Length, for a pair's interface numbered USB_DL_ALT_MAX or more or
   one the descriptor does not have at its alternate, and for an endpoint
   two pairs name; RDCU_E_NOMEM for the copy. Then the device unsettled
   until the end: every pipe of the device but the default one closed
   (CloseAll), RDCU_E_KEPT for a request of the device held kept, as the
   reset's drain answers it; every endpoint of every pair reserved on the
   copy (Reserve with All), each reservation's interface and alternate its
   pair's; SET_CONFIGURATION; once the device has accepted it the copy the
   active configuration (Config, ConfigLen, ConfigValue) and every
   interface at alternate 0; SET_INTERFACE for each interface whose last
   pair names an alternate not 0, in the order of those last pairs. Any
   failure after the change closes every pipe but the default one again
   and leaves the device unsettled (USB_DEV.Unsettled), its configuration
   the one it last accepted, which a port reset sets again; RDCU_OK
   settles it. RDCU_E_CANCELLED, the cancel word set before or during the
   change: the pipes not yet closed abandoned to the stop (Abandon). config RDCU_NULL: SET_CONFIGURATION(0), Config RDCU_NULL
   and ConfigValue 0 after it. Work context, on the controller's work
   sequence; no lock held; may wait. */
RDCU_STATUS UsbDlDevSelectConfig(RDCU_DEV *Dev, const RDCU_U8 *Config, RDCU_U32 Length,
                                 const RDCU_U8 *Select, RDCU_U32 Count)
{
    USB_DEV *d = DEV_OF(Dev);
    USB_HC *hc;
    UCHAR firsts[2 * USB_DL_ALT_MAX];
    UCHAR fin[USB_DL_ALT_MAX];
    UCHAR order[USB_DL_ALT_MAX];
    ULONG last[USB_DL_ALT_MAX];
    const UCHAR *pairs = (const UCHAR *)Select;
    UCHAR *copy = NULL;
    OS_IRQL irql;
    RDCU_STATUS s;
    BOOLEAN kept = FALSE;
    ULONG k = 0;
    ULONG i;
    UCHAR n;
    int r;

    if (d == NULL) {
        return RDCU_E_PARAM;
    }
    if (d->ResetStep != 0) {
        return RDCU_E_BUSY;
    }
    hc = d->Hc;
    if (d->Gone || d->Absent) {
        return RDCU_E_GONE;
    }
    if (hc->Shut || !hc->Running) {
        return RDCU_E_REFUSED;
    }
    if (RetainedUsb11Sleep(hc)) {
        return RDCU_E_BUSY;
    }
    if (d->IsHub) {
        return RDCU_E_PARAM;
    }
    if (Config != RDCU_NULL) {
        if (Length < 9 || Config[0] < 9 || Config[1] != USB_DT_CONFIG ||
            ((ULONG)Config[2] | ((ULONG)Config[3] << 8)) != (ULONG)Length) {
            return RDCU_E_PARAM;
        }
        if (pairs == RDCU_NULL) {
            Count = FirstAlts(Config, Length, firsts);
            if (Count == 0xFFFFFFFFUL) {
                return RDCU_E_PARAM;
            }
            pairs = firsts;
        }
        for (i = 0; i < Count; i++) {
            n = pairs[2 * i];
            if (n >= USB_DL_ALT_MAX || FindIfIn(Config, Length, n, pairs[2 * i + 1]) == NULL) {
                return RDCU_E_PARAM;
            }
            last[n] = i;
            fin[n] = pairs[2 * i + 1];
        }
        if (Twice(Config, Length, pairs, Count)) {
            return RDCU_E_PARAM;
        }
        /* the interfaces in the order of the last pair naming each, so
           that neither the descriptor nor the pairs are read once the old
           Config is freed: the device's own Config may be given, and a
           pair list inside it */
        for (i = 0; i < Count; i++) {
            n = pairs[2 * i];
            if (last[n] == i) {
                order[k++] = n;
            }
        }
        copy = (UCHAR *)OsAlloc(Length);
        if (copy == NULL) {
            return RDCU_E_NOMEM;
        }
        UsbMemCpy(copy, Config, Length);
    } else {
        Length = 0;
        Count = 0;
    }

    /* the change begins: unsettled until RDCU_OK */
    d->Unsettled = 1;
    s = CloseAll(d, &kept);
    if (s == RDCU_OK) {
        irql = HsLock(hc);
        if (d->KeptAny) {
            kept = TRUE;
        }
        HsUnlock(hc, irql);
        if (kept) {
            s = RDCU_E_KEPT;
        }
    }
    /* every endpoint of every pair reserved on the copy before
       SET_CONFIGURATION, in the caller's order, periodic ones charged to
       the core's budget, so that RDCU_E_NOBW is answered with nothing sent;
       an interface named again reserving its own endpoints too */
    for (i = 0; s == RDCU_OK && i < Count; i++) {
        s = Reserve(d, FindIfIn(copy, Length, pairs[2 * i], pairs[2 * i + 1]), copy + Length, TRUE);
    }
    if (s == RDCU_OK && Cancelled(hc)) {
        s = RDCU_E_CANCELLED;
    }
    if (s == RDCU_OK) {
        r = UsbControl(d, USB_RT_OUT | USB_RT_STD | USB_RT_DEVICE, USB_REQ_SET_CONFIGURATION,
                       (USHORT)(copy != NULL ? copy[5] : 0), 0, 0, NULL, 1000, NULL);
        if (r != USB_OK) {
            s = UsbCtlStatus(r);
        }
    }
    if (s == RDCU_OK) {
        /* accepted: the copy is the active configuration, every interface
           at alternate 0 (USB 2.0, 9.1.1.5) */
        if (d->Config != NULL) {
            OsFree(d->Config);
        }
        d->Config = copy;
        d->ConfigLen = (USHORT)Length;
        d->ConfigValue = (UCHAR)(copy != NULL ? copy[5] : 0);
        copy = NULL;
        UsbMemSet(d->AltSel, 0, sizeof(d->AltSel));
        for (i = 0; s == RDCU_OK && i < k; i++) {
            n = order[i];
            if (fin[n] == 0) {
                continue;
            }
            if (Cancelled(hc)) {
                s = RDCU_E_CANCELLED;
                break;
            }
            r = UsbSetInterface(d, n, fin[n]);
            if (r != USB_OK) {
                s = UsbCtlStatus(r);
            } else {
                d->AltSel[n] = fin[n];
            }
        }
    }
    if (s != RDCU_OK) {
        /* failed, unsettled: every pipe but the default one closed, the
           reservations among them; with the cancel word set, those left
           abandoned to the stop */
        if (CloseAll(d, &kept) != RDCU_OK) {
            Abandon(d);
        }
        if (copy != NULL) {
            OsFree(copy);
        }
        /* never a status the contract keeps for a refusal with nothing
           changed: a reservation's open refused (RDCU_E_PARAM for a
           descriptor the core cannot take, RDCU_E_NOT_SUPPLIED) or a
           request not sent (RDCU_E_BUSY, RDCU_E_REFUSED) after the old
           pipes were closed answers RDCU_E_IO */
        if (s == RDCU_E_PARAM || s == RDCU_E_BUSY || s == RDCU_E_REFUSED || s == RDCU_E_NOT_SUPPLIED) {
            s = RDCU_E_IO;
        }
        return s;
    }
    d->Unsettled = 0;
    return RDCU_OK;
}
