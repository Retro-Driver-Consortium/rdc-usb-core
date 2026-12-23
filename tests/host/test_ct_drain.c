/*
 * test_ct_drain.c - the shared layer's done lists, drains and pools of two
 * controllers on the fake host of the contract (src/common's contract
 * build over the model core of ct_model.h): the interim seam's cases of
 * test_stopdrain.c, test_twohc.c and test_ctlseam.c that test_ctlcommon.c
 * and test_ctdev.c do not cover (design record 0056, section 13.4;
 * release 2's task 2.3-2; docs/testing/seam-cases-common.md).
 *
 * The test includes src/common/usbxfer.c and src/common/dmapool.c, as the
 * seam's test_stopdrain.c and test_twohc.c did, so that it plays another
 * processor's run of callbacks with the code the deferred run itself uses
 * (DoneTake and DoneRun) and reads a pool's pages; the rest of the shared
 * layer is linked as it is. Another processor's run is taken, its
 * callbacks not made, and made only from a sleep of the fake (the hook of
 * each host's waits, ct_model.h), the one place a drain lets another
 * processor run; a drain that did not wait would return with the
 * callbacks not made.
 *
 * Cases: the drain's epochs (design record 0041, section 6.1 and question
 * 203): a run parked when the drain opened waited out, a second drain
 * the same, nothing parked (no sleep), a run taken before the open not
 * waited for, a run with the other processor between its two callbacks
 * waited out to its last, a drain called from a callback of a run taken
 * before it opened, with and without a run taken during it, and a drain of
 * one controller never waiting for another's run; each controller's done
 * list in its own order, a sleeping and a stopped controller not polled
 * but their lists taken, a retained transfer's end on the list of the
 * controller that accepted it, a refused submit with no owner, an end
 * with no owner on no controller's list; the removal's end (UsbXferRemoved)
 * with a run of the controller in progress and from its own callback; a
 * transfer the core ends at its release called back by the release; each
 * controller's pool (design record 0056, step 3b); one controller stopped,
 * released and destroyed while the other runs on; a release that refuses,
 * the memory kept; the interrupt entry of each controller.
 *
 * Built with RDCU_ON_CONTRACT and FH_DMA_MAX=600 (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"

#include "../../src/common/usbxfer.c"
#include "../../src/common/dmapool.c"

static int Fails;
static int Checks;
static const char *Case = "";

/* each check names its case whole in brackets, so that an altered copy's
   judge reads the whole name (tests/test-common-seam-mutations.py) */
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

#include "ct_model.h"

/* ---- Callbacks and the other processor ------------------------------- */

static char Order[64];
static ULONG Completed;
static void (*InCallback)(USB_XFER *x);

static void Done(USB_XFER *x)
{
    char s[2];

    Completed++;
    s[0] = (char)(x->Context != NULL ? *(const char *)x->Context : '?');
    s[1] = 0;
    if (strlen(Order) + 1 < sizeof(Order)) {
        strcat(Order, s);
    }
    if (InCallback != NULL) {
        void (*f)(USB_XFER *) = InCallback;
        InCallback = NULL;
        f(x);
    }
}

static USB_XFER *Parked;        /* a run the other processor took */
static UCHAR ParkedEpoch;
static USB_HC *ParkedHc;
static int SplitRun;            /* its first turn makes one callback only */
static int ResumeInSleep;       /* a sleep lets it run */
static ULONG Resumes, Sleeps;

/* the other processor's take of hc's done list, as a deferred run's */
static void Take(USB_HC *hc)
{
    int ctx = FhContext();
    OS_IRQL t;

    FhSetContext(FH_CTX_DEFERRED);
    t = HsLock(hc);
    Parked = DoneTake(hc, &ParkedEpoch);
    ParkedHc = hc;
    HsUnlock(hc, t);
    FhSetContext(ctx);
}

/* the other processor goes on: the parked run's callbacks, then its end;
   with SplitRun, at its first turn, the first callback alone */
static void Resume(void)
{
    USB_XFER *list = Parked;
    int ctx = FhContext();

    if (list == NULL) {
        return;
    }
    Resumes++;
    FhSetContext(FH_CTX_DEFERRED);
    if (SplitRun) {
        SplitRun = 0;
        Parked = list->DoneNext;
        list->DoneNext = NULL;
        list->Complete(list);
    } else {
        Parked = NULL;
        DoneRun(ParkedHc, list, ParkedEpoch);
    }
    FhSetContext(ctx);
}

/* each virtual millisecond of a wait: the other processor runs */
static void SleepHook(CM *m)
{
    (void)m;
    Sleeps++;
    if (ResumeInSleep) {
        Resume();
    }
    /* a drain that sleeps without end is a failure, not a hang */
    if (Sleeps > 1000) {
        int i;
        if (Sleeps == 1001) {
            CHECK(0, "the drain's wait ended");
        }
        SplitRun = 0;
        Resume();
        for (i = 0; i < CM_MAX; i++) {
            if (Cm[i].Hc != NULL) {
                Cm[i].Hc->DoneRuns[0] = Cm[i].Hc->DoneRuns[1] = 0;
            }
        }
    }
}

/* ---- Set-up ------------------------------------------------------------ */

static USB_HC *Hc0, *Hc1;
static USB_DEV *D0, *D1;
static USB_PIPE P0, P1, Q0;
static USB_XFER X1, X2, X3, X4;
static UCHAR Buf[4][64];
static const char Na = 'a', Nb = 'b', Nc = 'c', Ne = 'e', Nl = 'l';

static void Fresh(const char *name)
{
    Case = name;
    CmFresh();
    Order[0] = 0;
    Completed = 0;
    InCallback = NULL;
    Parked = NULL;
    ParkedHc = NULL;
    SplitRun = 0;
    ResumeInSleep = 1;
    Resumes = Sleeps = 0;
    CmCaseHook = SleepHook;
    Hc0 = Hc1 = NULL;
    D0 = D1 = NULL;
}

/* controller i started with a high speed device on root port 1 and a bulk
   IN pipe on it */
static USB_DEV *Up(int i, USB_PIPE *p)
{
    USB_HC *hc = CmNew(i, HC_EHCI);
    USB_DEV *d;

    if (hc == NULL) {
        return NULL;
    }
    CHECK(CmStartIt(&Cm[i]) == USB_OK, "started");
    d = CmAttach(&Cm[i], 1, USB_SPEED_HIGH);
    CHECK(d != NULL && d->Ready, "a device enumerated on root port 1");
    if (d != NULL && p != NULL) {
        CHECK(CmOpen(p, d, 2, 1, USB_EP_BULK, 512) == USB_OK, "a bulk pipe opened");
    }
    Sleeps = 0;
    return d;
}

static void Busy(USB_XFER *x, USB_PIPE *p, const char *name)
{
    CmPrep(x, p, Buf[0], Done);
    x->Context = (void *)name;
    CHECK(UsbSubmit(x) == USB_OK && x->Busy && x->Owner == p->Dev->Hc, "accepted, its controller the owner");
}

/* a transfer ended as the stop's retirement ends one, lock held */
static void EndAborted(USB_XFER *x)
{
    CmEnd(x, USB_ERR_ABORTED, 0);
}

/* the client's pipes closed, then the stop order's rest */
static void Down(int i)
{
    if (Cm[i].Hc == NULL) {
        return;
    }
    FhSetContext(FH_CTX_WORK);
    if (Cm[i].Hc->Running) {
        (void)UsbCtlStop(Cm[i].Hc, FALSE);
    }
    if (i == 0) {
        if (P0.Opened) UsbClosePipe(&P0);
        if (Q0.Opened) UsbClosePipe(&Q0);
    } else if (P1.Opened) {
        UsbClosePipe(&P1);
    }
    CmFinish(&Cm[i]);
}

static void Quiet(USB_HC *hc)
{
    CHECK(hc->DoneHead == NULL && hc->DoneTail == NULL, "its list empty");
    CHECK(hc->DoneRuns[0] == 0 && hc->DoneRuns[1] == 0, "no run counted");
    CHECK(hc->DoneEpoch == 0, "outside a drain");
}

static void End(void)
{
    CmCaseHook = NULL;
    Down(0);
    Down(1);
    CHECK(FhMemLive == 0, "every block of plain memory given back");
    FhMemDrop();
    NoViolation();
}

/* ---- The drain's epochs (test_stopdrain.c) ---------------------------- */

/* (a) and (b): parked in the drain's epoch, waited out */
static void ParkedRun(const char *name, int rounds)
{
    int r;

    Fresh(name);
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    for (r = 0; r < rounds; r++) {
        Completed = 0;
        Resumes = Sleeps = 0;
        Busy(&X1, &P0, &Na);
        UsbXferDrainOpen(Hc0 = Cm[0].Hc);
        CHECK(Hc0->DoneEpoch == 1, "the drain's epoch open");
        EndAborted(&X1);
        Take(Hc0);
        CHECK(Parked == &X1 && ParkedEpoch == 1 && Hc0->DoneRuns[1] == 1, "the ended transfer taken by the other processor in the drain's epoch");
        UsbXferDrain(Hc0);
        CHECK(!X1.Busy && X1.Status == USB_ERR_ABORTED, "the transfer ended as aborted");
        CHECK(Resumes == 1 && Parked == NULL && Sleeps >= 1, "the parked run made during the drain's wait");
        CHECK(Completed == 1, "called back before the drain returned");
        Quiet(Hc0);
    }
    End();
}

/* (c) */
static void NothingParked(void)
{
    Fresh("nothing parked");
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    Hc0 = Cm[0].Hc;
    Busy(&X1, &P0, &Na);
    UsbXferDrainOpen(Hc0);
    EndAborted(&X1);
    CmDeferred(&Cm[0]);
    CHECK(Completed == 1, "called back by the deferred run of its own");
    UsbXferDrain(Hc0);
    CHECK(Sleeps == 0, "the drain did not sleep");
    Quiet(Hc0);
    End();
}

/* (d) */
static void OtherEpoch(void)
{
    Fresh("a run taken before the drain opened");
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    Hc0 = Cm[0].Hc;
    Busy(&X1, &P0, &Na);
    EndAborted(&X1);
    Take(Hc0);
    CHECK(Parked == &X1 && ParkedEpoch == 0 && Hc0->DoneRuns[0] == 1, "parked in the epoch outside a drain");
    ResumeInSleep = 0;
    UsbXferDrainOpen(Hc0);
    UsbXferDrain(Hc0);
    CHECK(Sleeps == 0 && Completed == 0, "not waited for");
    Resume();
    CHECK(Completed == 1 && Hc0->DoneRuns[0] == 0 && Hc0->DoneRuns[1] == 0, "made later, uncounted");
    Quiet(Hc0);
    End();
}

/* (e) */
static void BetweenTwo(void)
{
    Fresh("a run with the other processor between its two callbacks");
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    Hc0 = Cm[0].Hc;
    Busy(&X1, &P0, &Na);
    Busy(&X2, &P0, &Nb);
    UsbXferDrainOpen(Hc0);
    EndAborted(&X1);
    EndAborted(&X2);
    Take(Hc0);
    CHECK(Parked == &X1 && X1.DoneNext == &X2 && Hc0->DoneRuns[1] == 1, "one run of the two taken");
    SplitRun = 1;
    UsbXferDrain(Hc0);
    CHECK(!X1.Busy && !X2.Busy, "both transfers ended");
    CHECK(Resumes == 2 && Sleeps >= 2, "waited past the first callback");
    CHECK(Completed == 2 && strcmp(Order, "ab") == 0, "its last callback made before the drain returned");
    Quiet(Hc0);
    End();
}

/* (f) and (g): a drain called from a callback of a run taken before it
   opened, which is that run's and not waited for; with Park, a run taken
   during it by the other processor, which is waited out. The callback
   runs on the test's thread, the drain in work context as the seam's
   work-context callback had it. */
static int ParkInDrain;
static ULONG CompletedAtReturn, ResumesAtReturn, SleepsAtReturn;
static int DrainReturned;

static void DrainInCallback(USB_XFER *x)
{
    int ctx = FhContext();

    (void)x;
    FhSetContext(FH_CTX_WORK);
    UsbXferDrainOpen(Hc0);
    EndAborted(&X1);
    if (ParkInDrain) {
        Take(Hc0);
    } else {
        UsbXferRunDone(Hc0);
    }
    UsbXferDrain(Hc0);
    DrainReturned = 1;
    CompletedAtReturn = Completed;
    ResumesAtReturn = Resumes;
    SleepsAtReturn = Sleeps;
    FhSetContext(ctx);
}

static void FromCallback(const char *name, int park)
{
    USB_XFER *own;
    UCHAR ownEpoch;
    OS_IRQL t;

    Fresh(name);
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    Hc0 = Cm[0].Hc;
    CHECK(CmOpen(&Q0, D0, 1, 0, USB_EP_BULK, 512) == USB_OK, "a second pipe opened");
    Busy(&X3, &Q0, &Nc);
    Busy(&X1, &P0, &Na);
    ParkInDrain = park;
    DrainReturned = 0;
    InCallback = DrainInCallback;
    /* X3's run taken outside a drain, made on the test's thread: its
       callback calls the drain */
    EndAborted(&X3);
    FhSetContext(FH_CTX_DEFERRED);
    t = HsLock(Hc0);
    own = DoneTake(Hc0, &ownEpoch);
    HsUnlock(Hc0, t);
    CHECK(own == &X3 && ownEpoch == 0 && Hc0->DoneRuns[0] == 1, "the run the callback is part of taken outside a drain");
    DoneRun(Hc0, own, ownEpoch);
    FhSetContext(FH_CTX_WORK);
    CHECK(DrainReturned, "the drain called from a callback returned");
    CHECK(SleepsAtReturn < 1000, "it did not wait for the run it is part of");
    CHECK(!X1.Busy && CompletedAtReturn == 2, "its own transfer called back before it returned");
    if (park) {
        CHECK(ResumesAtReturn == 1 && Parked == NULL, "a run taken during it waited out");
    } else {
        CHECK(SleepsAtReturn == 0, "nothing else to wait for: no sleep");
    }
    Quiet(Hc0);
    End();
}

/* ---- Two controllers (test_twohc.c) ---------------------------------- */

static void TwoUp(void)
{
    D0 = Up(0, &P0);
    D1 = Up(1, &P1);
    Hc0 = Cm[0].Hc;
    Hc1 = Cm[1].Hc;
}

static void StopOther(void)
{
    Fresh("a drain waits for its own runs only");
    TwoUp();
    if (D0 == NULL || D1 == NULL) {
        End();
        return;
    }
    Busy(&X1, &P0, &Na);
    Busy(&X3, &P1, &Nc);
    UsbXferDrainOpen(Hc0);
    UsbXferDrainOpen(Hc1);
    EndAborted(&X3);
    Take(Hc1);
    CHECK(Parked == &X3 && ParkedEpoch == 1 && Hc1->DoneRuns[1] == 1, "the second's run in progress");
    ResumeInSleep = 0;
    UsbXferDrain(Hc0);
    CHECK(Sleeps == 0, "the first's drain did not wait for the second's run");
    CHECK(Hc0->DoneEpoch == 0 && Hc1->DoneEpoch == 1, "only its own epoch closed");
    Resume();
    UsbXferDrain(Hc1);
    CHECK(strcmp(Order, "c") == 0, "the second's made by its own run");
    Quiet(Hc1);
    End();
}

static void OwnOrder(void)
{
    int p0, p1;

    Fresh("each controller's callbacks in its order");
    TwoUp();
    if (D0 == NULL || D1 == NULL) {
        End();
        return;
    }
    Busy(&X1, &P0, &Na);
    Busy(&X2, &P0, &Nb);
    Busy(&X3, &P1, &Nc);
    Busy(&X4, &P1, &Ne);
    CmEnd(&X3, USB_OK, 0);
    CmEnd(&X1, USB_OK, 0);
    CmEnd(&X4, USB_OK, 0);
    CmEnd(&X2, USB_OK, 0);
    CHECK(X1.Owner == NULL && X3.Owner == NULL, "no owner once ended");
    CHECK(Hc0->DoneHead == &X1 && Hc0->DoneTail == &X2, "the first controller's two");
    CHECK(Hc1->DoneHead == &X3 && Hc1->DoneTail == &X4, "the second's");
    p0 = Cm[0].Polls;
    p1 = Cm[1].Polls;
    CmDeferred(&Cm[0]);
    CHECK(strcmp(Order, "ab") == 0 && Hc1->DoneHead == &X3, "the first's run makes its own list alone, in order");
    CmDeferred(&Cm[1]);
    CHECK(Cm[0].Polls == p0 + 1 && Cm[1].Polls == p1 + 1, "each polled once, by its own run");
    CHECK(strcmp(Order, "abce") == 0, "each list in its order");
    Quiet(Hc0);
    Quiet(Hc1);
    End();
}

static void NotPolled(void)
{
    int p0, p1;
    OS_IRQL t;

    Fresh("a list of a controller not polled");
    TwoUp();
    if (D0 == NULL || D1 == NULL) {
        End();
        return;
    }
    Busy(&X1, &P0, &Na);
    Busy(&X3, &P1, &Nc);
    CmEnd(&X1, USB_OK, 0);
    CmEnd(&X3, USB_OK, 0);
    t = HsLock(Hc0);
    Hc0->Sleeping = USB_SLEEP_KEPT;
    HsUnlock(Hc0, t);
    t = HsLock(Hc1);
    Hc1->Running = 0;
    HsUnlock(Hc1, t);
    p0 = Cm[0].Polls;
    p1 = Cm[1].Polls;
    CmDeferred(&Cm[0]);
    CmDeferred(&Cm[1]);
    CHECK(Cm[0].Polls == p0 && Cm[1].Polls == p1, "neither polled: one sleeping, one not running");
    CHECK(strcmp(Order, "ac") == 0, "both lists taken, called back");
    t = HsLock(Hc0);
    Hc0->Sleeping = 0;
    HsUnlock(Hc0, t);
    t = HsLock(Hc1);
    Hc1->Running = 1;
    HsUnlock(Hc1, t);
    End();
}

static void RetainedEnd(void)
{
    OS_IRQL t;

    Fresh("a retained transfer's end on its own controller's list");
    TwoUp();
    if (D0 == NULL || D1 == NULL) {
        End();
        return;
    }
    Busy(&X1, &P0, &Na);
    /* the core's, off its pipe; the pipe's device on the other
       controller since: the end follows the controller that accepted it */
    CmDrop(&Cm[0], &X1);
    t = HsLock(Hc0);
    P0.Cur = NULL;
    P0.Tail = NULL;
    D0->Hc = Hc1;
    UsbXferDone(&X1, USB_ERR_ABORTED, 0);
    D0->Hc = Hc0;
    HsUnlock(Hc0, t);
    CHECK(Hc0->DoneHead == &X1 && Hc1->DoneHead == NULL, "on its own controller's list");
    CmDeferred(&Cm[0]);
    CHECK(strcmp(Order, "a") == 0, "called back by its own controller's run");
    End();
}

static void RefusedSubmit(void)
{
    Fresh("a refused submit");
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    CmPrep(&X1, &P0, Buf[0], Done);
    Cm[0].SubmitAnswer = USB_ERR_PARAM;
    CHECK(UsbSubmit(&X1) == USB_ERR_PARAM && !X1.Busy && X1.Owner == NULL, "refused: not busy, no owner");
    CHECK(P0.Cur == NULL, "not on its pipe's queue");
    Cm[0].SubmitAnswer = USB_OK;
    End();
}

static void LooseEnd(void)
{
    OS_IRQL t;

    Fresh("an end with no owner");
    TwoUp();
    if (D0 == NULL || D1 == NULL) {
        End();
        return;
    }
    memset(&X1, 0, sizeof(X1));
    X1.Busy = 1;
    X1.Complete = Done;
    X1.Context = (void *)&Nl;
    t = HsLock(Hc0);
    UsbXferDone(&X1, USB_ERR_IO, 0);
    HsUnlock(Hc0, t);
    CHECK(X1.Status == USB_ERR_IO && !X1.Busy, "ended with its status");
    CHECK(Hc0->DoneHead == NULL && Hc1->DoneHead == NULL, "on no controller's list");
    CHECK(LooseHead == &X1 && LooseTail == &X1, "on the list of no controller");
    t = HsLock(Hc0);
    LooseHead = LooseTail = NULL;
    HsUnlock(Hc0, t);
    End();
}

/* UsbCancelPipe's return at once on a queue that reads empty (design
   record 0045, section 3.1; test_class.c): a callback of one pipe, run
   first from a deferred run's list, cancels a second pipe whose transfer
   is later in the same list */
static int CnPolls, CnCancels, CnNested, CnBRan;

static void CnDoneB(USB_XFER *x)
{
    (void)x;
    Completed++;
    CHECK(CnNested, "the second callback after the cancel returned");
    CnBRan = 1;
}

static void CnDoneA(USB_XFER *x)
{
    (void)x;
    Completed++;
    UsbCancelPipe(&Q0);
    CnNested = 1;
    CHECK(Cm[0].Cancels == CnCancels, "the cancel of a queue that reads empty calls no core's Cancel");
    CHECK(Cm[0].Polls == CnPolls, "and makes no poll");
    CHECK(!X2.Busy && X2.Status == USB_OK && Q0.Cur == NULL, "the second pipe's transfer already ended, its end taken");
    CHECK(!CnBRan, "the cancel returned with that transfer's callback not yet run");
}

static void CancelEmpty(void)
{
    Fresh("a cancel of a queue that reads empty, from a callback");
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    Hc0 = Cm[0].Hc;
    CHECK(CmOpen(&Q0, D0, 1, 0, USB_EP_BULK, 512) == USB_OK, "a second pipe opened");
    CmPrep(&X1, &P0, Buf[0], CnDoneA);
    CmPrep(&X2, &Q0, Buf[1], CnDoneB);
    CHECK(UsbSubmit(&X1) == USB_OK && UsbSubmit(&X2) == USB_OK, "both submitted");
    CmEnd(&X1, USB_OK, 0);
    CmEnd(&X2, USB_OK, 0);
    CHECK(Hc0->DoneHead == &X1 && X1.DoneNext == &X2, "one list, the first pipe's first");
    CnNested = CnBRan = 0;
    CnCancels = Cm[0].Cancels;
    CnPolls = Cm[0].Polls + 1;
    CmDeferred(&Cm[0]);
    CHECK(CnNested && Cm[0].Polls == CnPolls, "one poll, the first callback run and its cancel returned");
    CHECK(CnBRan && Completed == 2, "the second callback run by the same run after the first");
    CHECK(Cm[0].Cancels == CnCancels, "no core's Cancel");
    End();
}

/* every transfer the core's Cancel leaves on the queue ended, in order, its
   callback the deferred run's (design record 0036's loop, record 0056) */
static void CancelQueue(void)
{
    int kicks;

    Fresh("a cancel of a queue of two");
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    CmPrep(&X1, &P0, Buf[0], Done);
    CmPrep(&X2, &P0, Buf[1], Done);
    X1.Context = "1";
    X2.Context = "2";
    CHECK(UsbSubmit(&X1) == USB_OK && UsbSubmit(&X2) == USB_OK && P0.Cur == &X1 && X1.QNext == &X2, "both given to the core");
    CnCancels = Cm[0].Cancels;
    kicks = Cm[0].Host.Kicks;
    UsbCancelPipe(&P0);
    CHECK(Cm[0].Cancels == CnCancels + 1, "the core's Cancel called once");
    CHECK(P0.Cur == NULL && X1.Status == USB_ERR_ABORTED && X2.Status == USB_ERR_ABORTED, "both ended as aborted");
    CHECK(Completed == 0 && Cm[0].Host.Kicks > kicks, "no callback in the cancel, a deferred run asked");
    CmDeferred(&Cm[0]);
    CHECK(Completed == 2 && !X1.Busy && !X2.Busy && strcmp(Order, "12") == 0, "both called back by it, in order");
    if (P0.Cur != NULL) {
        P0.Cur = NULL;                      /* a copy of the loop altered: its transfer off, so that the case ends */
    }
    End();
}

/* what a stop ends is called back by a deferred run it asks for, before the
   close as after it (UsbCtlRetire; the seam's stop polled itself) */
static void StopAsks(void)
{
    int kicks;

    Fresh("a stop with a transfer outstanding");
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    CmPrep(&X1, &P0, Buf[0], Done);
    CHECK(UsbSubmit(&X1) == USB_OK && X1.Busy, "submitted");
    kicks = Cm[0].Host.Kicks;
    CHECK(UsbCtlStop(Cm[0].Hc, FALSE), "stopped, the halt proven");
    CHECK(Completed == 0 && Cm[0].Host.Kicks > kicks, "no callback in the stop, a deferred run asked");
    CmDeferred(&Cm[0]);
    CHECK(Completed == 1 && !X1.Busy && X1.Status == USB_ERR_ABORTED, "called back by it, aborted");
    End();
}

/* the start's PCI Command register noted only when the host says it is
   valid (design record 0043; test_bios_order.c's capture, now
   RDCU_START.PciCommand and PciCommandValid) */
static void CommandNoted(void)
{
    Fresh("the Command register of the start, valid and not");
    Hc0 = CmNew(0, HC_EHCI);
    if (Hc0 == NULL) {
        End();
        return;
    }
    Cm[0].Start.PciCommand = 0x0405;
    Cm[0].Start.PciCommandValid = RDCU_TRUE;
    CHECK(CmStartIt(&Cm[0]) == USB_OK, "started");
    CHECK(Hc0->Bios.PciCmd == 0x0405 && Hc0->Bios.CmdValid == 1, "the host's value, valid");
    CHECK(UsbCtlStop(Hc0, FALSE), "stopped");
    UsbCtlClose(Hc0);
    UsbCtlRelease(Hc0);
    Cm[0].Start.PciCommand = 0xFFFF;
    Cm[0].Start.PciCommandValid = RDCU_FALSE;
    CHECK(CmStartIt(&Cm[0]) == USB_OK, "started again");
    CHECK(Hc0->Bios.CmdValid == 0, "not valid");
    End();
}

/* ---- The removal's end (UsbXferRemoved) ------------------------------- */

static USB_HC *Bare;
static int FreesInside;

static USB_HC *BareHc(void)
{
    USB_HC *hc = (USB_HC *)OsAlloc(sizeof(USB_HC));

    CHECK(hc != NULL, "a bare controller");
    FhMemHold = 1;                          /* freed too early, still readable */
    if (hc != NULL) {
        memset(hc, 0, sizeof(*hc));
        hc->Host = &Cm[1].Host;
        hc->Ops = &CmOps;
    }
    return hc;
}

static void BareEnd(USB_HC *hc, USB_XFER *x)
{
    OS_IRQL t;

    memset(x, 0, sizeof(*x));
    x->Busy = 1;
    x->Owner = hc;
    x->Complete = Done;
    x->Context = (void *)&Na;
    t = HsLock(hc);
    UsbXferDone(x, USB_OK, 0);
    HsUnlock(hc, t);
}

static void RemovedInRun(void)
{
    int mem;

    Fresh("a controller removed while a run of its own goes on");
    Bare = BareHc();
    if (Bare == NULL) {
        End();
        return;
    }
    BareEnd(Bare, &X1);
    Take(Bare);
    CHECK(Parked == &X1 && ParkedEpoch == 0, "taken outside a drain");
    mem = FhMemLive;
    CHECK(UsbXferRemoved(Bare) == FALSE, "the removal answers FALSE: a run still counts on it");
    CHECK(FhMemLive == mem && Completed == 0, "not freed, its callback not yet made");
    Resume();
    CHECK(Completed == 1 && FhMemLive == mem - 1, "freed by the run's end, its callback made");
    End();
}

static void RemovedListed(void)
{
    int mem;

    Fresh("a controller removed with an end still listed");
    Bare = BareHc();
    if (Bare == NULL) {
        End();
        return;
    }
    BareEnd(Bare, &X1);
    mem = FhMemLive;
    CHECK(UsbXferRemoved(Bare) == TRUE, "no run goes on: the caller frees it");
    CHECK(Completed == 1, "what was listed called back by the removal");
    CHECK(FhMemLive == mem, "not freed by that run's end");
    if (FhMemLive == mem) {
        OsFree(Bare);
    }
    Bare = NULL;
    End();
}

static void RemoveOwn(USB_XFER *x)
{
    int mem = FhMemLive;

    (void)x;
    CHECK(UsbXferRemoved(Bare) == FALSE, "removed from its own callback: FALSE");
    FreesInside = mem - FhMemLive;
}

static void RemovedByOwn(void)
{
    USB_XFER *list;
    UCHAR ep;
    OS_IRQL t;
    int mem;

    Fresh("a controller removed from its own callback");
    Bare = BareHc();
    if (Bare == NULL) {
        End();
        return;
    }
    BareEnd(Bare, &X1);
    InCallback = RemoveOwn;
    FreesInside = 99;
    mem = FhMemLive;
    FhSetContext(FH_CTX_DEFERRED);
    t = HsLock(Bare);
    list = DoneTake(Bare, &ep);
    HsUnlock(Bare, t);
    DoneRun(Bare, list, ep);
    FhSetContext(FH_CTX_WORK);
    CHECK(FreesInside == 0 && FhMemLive == mem - 1, "freed once, by the end of the run");
    CHECK(Completed == 1, "its callback once");
    End();
}

static void EndedAtRelease(void)
{
    Fresh("a transfer ended by the release");
    D0 = Up(0, &P0);
    if (D0 == NULL) {
        End();
        return;
    }
    Hc0 = Cm[0].Hc;
    Busy(&X1, &P0, &Na);
    /* the core holds it off its pipe */
    CmDrop(&Cm[0], &X1);
    {
        OS_IRQL t = HsLock(Hc0);
        P0.Cur = NULL;
        P0.Tail = NULL;
        HsUnlock(Hc0, t);
    }
    CHECK(UsbCtlStop(Hc0, FALSE), "stopped, the halt proven");
    UsbClosePipe(&P0);
    CHECK(X1.Busy && Completed == 0, "the held transfer not ended by the stop");
    Cm[0].EndAtRelease = &X1;
    UsbCtlClose(Hc0);
    UsbCtlRelease(Hc0);
    CHECK(Cm[0].Releases == 1 && !X1.Busy && X1.Status == USB_ERR_ABORTED, "ended by the core's release");
    CHECK(Completed == 1, "called back by the release");
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc0);
    FhSetContext(FH_CTX_WORK);
    CHECK(Completed == 1, "and by nothing else");
    UsbCtlFree(Hc0);
    Cm[0].Hc = NULL;
    End();
}

/* ---- The pools (step 3b) --------------------------------------------- */

static void *Blk[DMA_MAX_PAGES];

static void Pools(void)
{
    ULONG phys = 0, p2 = 0;
    void *a, *b;
    DMA_POOL *pa, *pb;
    ULONG n;
    int dma;

    Fresh("a pool for each controller");
    Hc0 = CmNew(0, HC_EHCI);
    Hc1 = CmNew(1, HC_EHCI);
    if (Hc0 == NULL || Hc1 == NULL) {
        End();
        return;
    }
    CHECK(CmStartIt(&Cm[0]) == USB_OK && CmStartIt(&Cm[1]) == USB_OK, "both started");
    a = HsDmaAlloc(Hc0, 64, &phys);
    b = HsDmaAlloc(Hc1, 64, &p2);
    pa = (DMA_POOL *)Hc0->Pool;
    pb = (DMA_POOL *)Hc1->Pool;
    CHECK(a != NULL && b != NULL && pa != NULL && pb != NULL && pa != pb, "each its own");
    CHECK(pa->PageCount == 1 && pb->PageCount == 1, "a page each");
    CHECK(DmaPhys(pb, b) == p2 && p2 != 0 && DmaPhys(pa, b) == 0 && DmaPhys(pb, a) == 0,
          "each block's device address its own page's, no block of another's");
    HsDmaFree(Hc0, a, 64);
    CHECK(HsDmaAlloc(Hc1, 64, &phys) != a, "a block given back by one is not the other's next");
    CHECK(HsDmaAlloc(Hc0, 64, &phys) == a, "but its own");
    HsDmaFree(Hc0, NULL, 64);

    /* one exhausted, the other not */
    n = 0;
    while (n < DMA_MAX_PAGES && (Blk[n] = HsDmaAlloc(Hc0, 4096, &phys)) != NULL) {
        n++;
    }
    CHECK(n == DMA_MAX_PAGES - 1 && HsDmaAlloc(Hc0, 4096, &phys) == NULL, "the first exhausted at its pages' limit");
    CHECK(HsDmaAlloc(Hc0, 2048, &phys) == NULL, "in every class with no free block");
    CHECK(HsDmaAlloc(Hc1, 4096, &phys) != NULL, "the second is not");
    HsDmaFree(Hc0, Blk[0], 4096);
    CHECK(HsDmaAlloc(Hc0, 4096, &phys) == Blk[0], "a block back is taken again");
    CHECK(HsDmaAlloc(Hc1, 5000, &phys) == NULL, "none above a page");

    /* a controller with no pool yet: a free changes nothing, its first
       block makes one */
    Bare = BareHc();
    if (Bare != NULL) {
        HsDmaFree(Bare, a, 64);
        CHECK(Bare->Pool == NULL, "a free before the first block changes nothing");
        CHECK(HsDmaAlloc(Bare, 32, &phys) != NULL && Bare->Pool != NULL && Bare->Pool != pa && Bare->Pool != pb,
              "its first block makes a pool of its own");
        UsbDmaRelease(Bare);
        UsbDmaDestroy(Bare);
        OsFree(Bare);
    }

    /* the first released and destroyed: its pages back; the second kept:
       its pool and pages stay with it */
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlStop(Hc0, FALSE), "the first stopped");
    UsbCtlClose(Hc0);
    UsbCtlRelease(Hc0);
    UsbCtlFree(Hc0);
    Cm[0].Hc = NULL;
    dma = FhDmaLive;
    Cm[1].HaltUnseen = 1;
    CHECK(!UsbCtlStop(Hc1, FALSE) && Hc1->DmaKept, "the second's halt not proven");
    UsbCtlClose(Hc1);
    UsbCtlRelease(Hc1);
    CHECK(Hc1->Pool == pb && pb->PageCount == 2 && FhDmaLive == dma, "its pool and pages kept with it at the release");
    {
        int mem = FhMemLive;
        int kept = Hc1->DmaKept;
        UsbCtlFree(Hc1);
        CHECK(FhMemLive == mem && FhDmaLive == dma, "and at the destroy");
        if (kept) {
            /* the kept controller freed by the test, as the host never does */
            UsbDmaRelease(Hc1);
            UsbDmaDestroy(Hc1);
            OsFree(Hc1->Devs);
            OsFree(Hc1);
        }
    }
    Cm[1].Hc = NULL;
    CHECK(FhDmaLive == 0, "every page back");
    End();
}

/* ---- One controller of two (test_ctlseam.c) --------------------------- */

static void OneOfTwo(void)
{
    int p0, stops0, cancels0, closes0;

    Fresh("the second stopped, released and destroyed while the first runs on");
    TwoUp();
    if (D0 == NULL || D1 == NULL) {
        End();
        return;
    }
    Busy(&X1, &P0, &Na);
    p0 = Cm[0].Polls;
    CmDeferred(&Cm[0]);
    CmDeferred(&Cm[1]);
    CHECK(Cm[0].Polls == p0 + 1, "the first polled before");
    stops0 = Cm[0].Stops;
    cancels0 = Cm[0].Cancels;
    closes0 = Cm[0].PipeCloses;
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlStop(Hc1, FALSE) && !Hc1->Running && Cm[1].Stops == 1, "the second stopped");
    UsbClosePipe(&P1);
    UsbCtlClose(Hc1);
    UsbCtlRelease(Hc1);
    UsbCtlFree(Hc1);
    Cm[1].Hc = NULL;
    CHECK(Hc0->Running && Hc0->RootDev[1] == D0 && D0->InUse, "the first runs on with its device");
    CHECK(X1.Busy && Completed == 0 && CmInFlight(&X1), "its transfer busy, not called back, still the core's");
    CHECK(Cm[0].Stops == stops0 && Cm[0].Cancels == cancels0 && Cm[0].PipeCloses == closes0,
          "nothing of the first stopped, cancelled or closed");
    p0 = Cm[0].Polls;
    CmDeferred(&Cm[0]);
    CHECK(Cm[0].Polls == p0 + 1, "the first polled after");
    CmEnd(&X1, USB_OK, 0);
    CmDeferred(&Cm[0]);
    CHECK(Completed == 1, "its transfer called back by its own run");
    End();
}

static void ReleaseRefused(int answer)
{
    int mem;
    int kept;
    ULONG phys = 0;

    Fresh(answer == USB_ERR_IO ? "a release answering USB_ERR_IO" : "a release answering USB_ERR_BUSY");
    Hc0 = CmNew(0, HC_UHCI);
    if (Hc0 == NULL) {
        End();
        return;
    }
    CHECK(CmStartIt(&Cm[0]) == USB_OK, "started");
    CHECK(HsDmaAlloc(Hc0, 64, &phys) != NULL, "a block of its pool, a page of the start");
    CHECK(UsbCtlStop(Hc0, FALSE) && !Hc0->DmaKept, "stopped, the halt proven");
    Cm[0].ReleaseAnswer = answer;
    UsbCtlClose(Hc0);
    UsbCtlRelease(Hc0);
    CHECK(Cm[0].Releases == 1 && Hc0->DmaKept, "the core's refusal keeps the memory");
    CHECK(Cm[0].Host.DmaKept == 1, "told once");
    CHECK(((DMA_POOL *)Hc0->Pool)->PageCount == 1 && FhDmaLive > 0, "no page given back");
    CHECK(UsbCtlStart(Hc0, &Cm[0].Start) == USB_ERR_DMAKEPT && Cm[0].Starts == 1, "never started again");
    mem = FhMemLive;
    kept = Hc0->DmaKept;
    UsbCtlFree(Hc0);
    CHECK(FhMemLive == mem, "the destroy frees nothing of it");
    if (kept) {
        /* the kept controller freed by the test, as the host never does */
        UsbDmaRelease(Hc0);
        UsbDmaDestroy(Hc0);
        OsFree(Hc0->Devs);
        OsFree(Hc0);
    }
    Cm[0].Hc = NULL;
    End();
}

static void InterruptEntry(void)
{
    RDCU_U32 c0, c1;

    Fresh("the interrupt entry of each controller");
    Hc0 = CmNew(0, HC_EHCI);
    Hc1 = CmNew(1, HC_EHCI);
    if (Hc0 == NULL || Hc1 == NULL) {
        End();
        return;
    }
    CHECK(CmStartIt(&Cm[0]) == USB_OK && CmStartIt(&Cm[1]) == USB_OK, "both started");
    c0 = Hc0->IrqClaims;
    c1 = Hc1->IrqClaims;
    Cm[1].IrqPending = 1;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(!UsbInterruptController(Hc0), "another's interrupt: FALSE");
    CHECK(Cm[0].Ints == 1 && Cm[1].Ints == 0, "no other controller asked");
    CHECK(UsbInterruptController(Hc1), "its own interrupt: TRUE");
    CHECK(Cm[0].Ints == 1 && Cm[1].Ints == 1, "only its own asked");
    CHECK(Hc0->IrqClaims == c0 && Hc1->IrqClaims == c1 + 1, "the claim counted on its own controller");
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlStop(Hc1, FALSE), "the second stopped");
    UsbCtlClose(Hc1);
    Cm[1].IrqPending = 1;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(!UsbInterruptController(Hc1) && Cm[1].Ints == 1, "a closed one: FALSE, not asked");
    FhSetContext(FH_CTX_WORK);
    Cm[1].IrqPending = 0;
    UsbCtlRelease(Hc1);
    UsbCtlFree(Hc1);
    Cm[1].Hc = NULL;
    End();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    ParkedRun("a run parked when the drain opened", 1);
    ParkedRun("a second drain, the epoch opened again", 2);
    NothingParked();
    OtherEpoch();
    BetweenTwo();
    FromCallback("a drain called from a callback", 0);
    FromCallback("a drain called from a callback, a run taken during it", 1);
    StopOther();
    OwnOrder();
    NotPolled();
    RetainedEnd();
    RefusedSubmit();
    LooseEnd();
    CancelEmpty();
    CancelQueue();
    StopAsks();
    CommandNoted();
    RemovedInRun();
    RemovedListed();
    RemovedByOwn();
    EndedAtRelease();
    Pools();
    OneOfTwo();
    ReleaseRefused(USB_ERR_IO);
    ReleaseRefused(USB_ERR_BUSY);
    InterruptEntry();
    if (Fails == 0) {
        printf("test_ct_drain: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ct_drain: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
