/*
 * test_ohci_ctdone.c - the OHCI core's use of the done queue and the
 * watchdog's evidence from it, on the fake host of the contract
 * (src/ohci/hcohci.c built with RDCU_ON_CONTRACT, through its table
 * RdcuCoreOhci and the front): a transfer completed only once the done
 * queue has returned its TDs (design record 0024), a cancel, a close and
 * the Zombie list, the walk across an ED that left its list, an
 * isochronous ring kept while its ITD is out, an address of no descriptor
 * of ours, the transfers submitted around a cancel (design record 0045,
 * section 3.1), the stop of a controller removed (design record 0041,
 * section 3.3), and the live poll's evidence for the watchdog (design
 * record 0052, section 7.2). These are the cases of the interim seam's
 * suite test_ohci_done.c that the contract suites do not cover (design
 * record 0056, section 13.4; release 2's task 2.3-2);
 * docs/testing/seam-cases-ohci.md lists the old cases and where each is
 * now.
 *
 * As test_x98_ohci.c does with test_ohci_ctm.c, it includes test_ohci_ct.c
 * for its register model, its runner and its helpers, and runs only the
 * cases below. test_ohci_ct.c rather than test_ohci_ctm.c: its model keeps
 * HcInterruptStatus and the coupled HcInterruptEnable and
 * HcInterruptDisable (OHCI 1.0a, sections 7.1.4 and 7.1.5) with a start on
 * the line made live inside the start, which the watchdog's cases need,
 * and HcFmNumber counting while the controller is operational, which the
 * poll's frame watch reads; ctm's model answers the control list itself
 * at every wait, which the cases here must not have.
 *
 * Added here: the controller's list processing as the cases drive it
 * (OHCI 1.0a, sections 4.4.2.3, 6.4.4.5.1 and 7.1): at a case's call it
 * retires TDs from an ED's head (the condition code written, the TD
 * linked at the head of its own done queue through NextTD, HeadP moved on,
 * an error halting the ED), and a frame's end writes that queue to
 * HccaDoneHead only while WritebackDoneHead is clear, then sets it. The
 * fake's device addresses are not the processor's, so the model reaches a
 * TD through the core's own tables (OED.Td and TdPhys, OISO_TD and
 * OISO_PHYS). The fake's wait hook ends a frame, runs a deferred run or
 * a case's step at a millisecond of the core's sleeps when a case asks;
 * the deferred run is RdcuCtlDeferred, the look RdcuCtlWork, the handler
 * RdcuCtlInterrupt.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#undef main
#define main ohci_ctdone_unused_main
#include "test_ohci_ct.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-ohci-seam-mutations.py);
   test_ohci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The list processing ----------------------------------------------- */

static ULONG DoneHead;          /* the controller's HcDoneHead */
static int FrameOnSleep;        /* a frame ends at each millisecond of a sleep */
static int PollOnSleep;         /* another processor's deferred run there */
static void (*SleepOnce)(void); /* a case's step at the next millisecond, once */
static int PollAtFilled;        /* a deferred run once the lock that writes CLF | BLF is let go */
static int PollAtUnlink;        /* a deferred run once the stop's detach unlinks endpoint 0 */
static ULONG RunReads;          /* the register reads of that run */
static ULONG Reads, Writes;

/* the frame's end: the done queue written back only while WD is clear */
static void Frame(void)
{
    OHC *o = OHCP(Hc);

    if (o != NULL && DoneHead != 0 && !(R.Status & INT_WDH)) {
        o->Hcca[33] = DoneHead;
        DoneHead = 0;
        R.Status |= INT_WDH;
    }
}

/* The controller retires Count TDs from the ED's head, the last with Cc
   (0 no error) and Left bytes of its buffer not moved; an error halts
   the ED */
static void Retire(OED *q, int Count, ULONG Cc, ULONG Left)
{
    while (Count-- > 0) {
        ULONG head = q->Ed[2] & ~0xFUL;
        ULONG cc = Count == 0 ? Cc : 0;
        int k;
        ULONG *t;

        if (head == (q->Ed[1] & ~0xFUL)) {
            return;
        }
        k = EdTdAt(q, head);
        if (k < 0) {
            return;
        }
        t = q->Td[k];
        t[0] = (t[0] & 0x0FFFFFFFUL) | (cc << 28);
        t[1] = (Count == 0 && Left != 0) ? t[3] + 1 - Left : 0;
        q->Ed[2] = (t[2] & ~0xFUL) | (q->Ed[2] & 3) | (cc != 0 ? ED_HALTED : 0);
        t[2] = DoneHead;
        DoneHead = head;
    }
}

/* Deferred context: the wait hook, at each virtual millisecond */
static void DoneHook(RDCU_HOST *h, void *c)
{
    void (*once)(void) = SleepOnce;

    (void)h;
    (void)c;
    if (FrameOnSleep) {
        Frame();
    }
    if (once != NULL) {
        SleepOnce = NULL;
        once();
    }
    if (PollOnSleep) {
        RdcuCtlDeferred(Ctl);
    }
}

/* Work context, as the lock is let go: another processor's deferred run,
   which waited for the lock */
static void UnlockRun(RDCU_HOST *h, void *c)
{
    int saved = FhContext();
    ULONG before = Reads;

    (void)h;
    (void)c;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(saved);
    RunReads = Reads - before;
}

static RDCU_U32 DoneRead(volatile void *base, RDCU_U32 offset, int width)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    Reads++;
    if (PollAtUnlink && off == OR_CONTROL && Hc->Shut && !Hc->Running && FhCtlHeld()) {
        PollAtUnlink = 0;
        R.StatusDead = 1;
        FhCtlUnlockHook = UnlockRun;
    }
    return ModelRead(base, offset, width);
}

static void DoneWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    Writes++;
    if (PollAtFilled && off == OR_CMDSTATUS && value == (CS_CLF | CS_BLF)) {
        PollAtFilled = 0;
        FhCtlUnlockHook = UnlockRun;
    }
    ModelWrite(base, offset, width, value);
}

/* ---- The log ----------------------------------------------------------- */

static int Unknowns;            /* lines naming no descriptor of ours */

static void Tap(const char *Line)
{
    if (strstr(Line, "no descriptor of ours") != NULL) {
        Unknowns++;
    }
}

/* ---- Set-up ------------------------------------------------------------ */

static const UCHAR EpBulk2[7] = { 7, 5, 0x82, 2, 64, 0, 0 };
static const UCHAR EpBulk3[7] = { 7, 5, 0x83, 2, 64, 0, 0 };
static const UCHAR EpIsoIn[7] = { 7, 5, 0x84, 1, 64, 0, 1 };

static USB_DEV *D;
static USB_PIPE P, P2;
static USB_XFER X1, X2, X3;
static ULONG Completed;

static void Done(USB_XFER *X)
{
    (void)X;
    Completed++;
}

/* one deferred run, as the host's */
static void Poll(void)
{
    CoDeferred();
}

/* A controller started, polled (Line 0) or on the line, its device on
   root port 1 in the shared layer's first slot with a bulk IN pipe of 64
   open; work context */
static void Machine(const char *Name, int Line)
{
    Fresh(Name);
    if (Line) {
        Start.IrqMode = RDCU_IRQ_LINE;
    }
    CHECK(DoStart() == RDCU_OK && (!Line || Hc->Irq.Live), "started");
    Host.WaitHook = DoneHook;
    FhRegRead = DoneRead;
    FhRegWrite = DoneWrite;
    UsbLogTap = Tap;
    Unknowns = 0;
    DoneHead = 0;
    FrameOnSleep = PollOnSleep = PollAtFilled = PollAtUnlink = 0;
    SleepOnce = NULL;
    RunReads = Reads = Writes = 0;
    D = HsDev(Hc, 0);
    D->Hc = Hc;
    D->InUse = 1;
    D->Address = 1;
    D->Ep0.Dev = D;
    D->Speed = USB_SPEED_FULL;
    CHECK(UsbOpenPipe(D, &P, EpBulkIn) == USB_OK && P.HcPriv != NULL, "a bulk pipe opened");
    Completed = 0;
}

static void Over(void)
{
    UsbLogTap = NULL;
    Host.WaitHook = Hook;
    FhCtlUnlockHook = NULL;
    if (!Hc->Shut) {
        CHECK(Stop() == RDCU_TRUE, "stopped");
    }
    Finish();
    Destroy();
    NoViolation();
}

static void SubmitOn(USB_XFER *X, USB_PIPE *Pipe, ULONG Phys, ULONG Len)
{
    memset(X, 0, sizeof(*X));
    X->Pipe = Pipe;
    X->Phys = Phys;
    X->Length = Len;
    X->DirIn = 1;
    X->Complete = Done;
    CHECK(UsbSubmit(X) == USB_OK && X->Busy, "submitted");
}

static void Submit(USB_XFER *X, ULONG Phys, ULONG Len)
{
    SubmitOn(X, &P, Phys, Len);
}

static int OwnCount(OED *q)
{
    int k, n = 0;

    for (k = 0; k < q->NTd; k++) {
        n += q->Td[k][TD_OWN] != 0;
    }
    return n;
}

/* a second bulk pipe on the device, opened, with a transfer outstanding */
static OED *Second(void)
{
    CHECK(UsbOpenPipe(D, &P2, EpBulk2) == USB_OK, "a second bulk pipe opened");
    SubmitOn(&X3, &P2, 0x30000, 64);
    return (OED *)P2.HcPriv;
}

/* ---- The done queue (record 0024) -------------------------------------- */

static void TestAfterWriteBack(void)
{
    OED *q;

    Machine("the ED's head at its tail before the done queue is written", 0);
    q = (OED *)P.HcPriv;
    Submit(&X1, 0x10000, 64);
    CHECK(OwnCount(q) == 1, "one TD the controller's");
    Retire(q, 1, 0, 0);
    Poll();
    CHECK(X1.Busy && Completed == 0, "not completed: its TD not back");
    Frame();
    Poll();
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 64 && Completed == 1, "completed after the write-back");
    CHECK(OwnCount(q) == 0 && !(R.Status & INT_WDH) && OHCP(Hc)->Hcca[33] == 0,
          "its TD back, the queue acknowledged");
    Submit(&X2, 0x20000, 64);
    CHECK(OwnCount(q) == 1, "the next transfer queued");
    Over();
}

static void TestShortPacket(void)
{
    OED *q;
    ULONG *second;

    Machine("a short packet on the first of two TDs", 0);
    q = (OED *)P.HcPriv;
    Submit(&X1, 0x10000, 0x3000);
    CHECK(OwnCount(q) == 2, "two TDs the controller's");
    second = q->Td[q->Chain[1]];
    Retire(q, 1, CC_DATAUNDERRUN, 0x100);
    Poll();
    CHECK(X1.Busy, "not completed before the write-back");
    Frame();
    Poll();
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 0x1F00, "completed short");
    CHECK(second[TD_OWN] == 0 && OwnCount(q) == 0,
          "the TD never retired given back, the first after the write-back");
    Over();
}

static void TestCancel(int WrittenBack)
{
    OED *q;
    ULONG *out;
    ULONG word0;

    Machine(WrittenBack ? "a cancel, the queue written during its wait" : "a cancel, the queue never written", 0);
    q = (OED *)P.HcPriv;
    Submit(&X1, 0x10000, 64);
    out = q->Td[q->Chain[0]];
    Retire(q, 1, 0, 0);
    FrameOnSleep = WrittenBack;
    UsbCancelPipe(&P);
    FrameOnSleep = 0;
    if (WrittenBack) {
        CHECK(OwnCount(q) == 0, "its TD back during the wait");
    }
    Poll();
    CHECK(!X1.Busy && Completed == 1, "the transfer ended");
    if (!WrittenBack) {
        CHECK(out[TD_OWN] != 0 && OwnCount(q) == 1, "its TD left out");
        word0 = out[0];
        Submit(&X2, 0x20000, 64);
        CHECK(out[0] == word0 && out[TD_OWN] != 0, "not reused by the next transfer");
    }
    Over();
}

static void TestClose(void)
{
    OED *q;
    OHC *o;

    Machine("a close with a TD out", 0);
    o = OHCP(Hc);
    q = (OED *)P.HcPriv;
    Submit(&X1, 0x10000, 64);
    Retire(q, 1, 0, 0);
    UsbCancelPipe(&P);
    UsbClosePipe(&P);
    CHECK(P.HcPriv == NULL && o->Zombie == q, "the ED kept");
    Frame();
    Poll();
    CHECK(OwnCount(q) == 0, "its TD back");
    CHECK(UsbOpenPipe(D, &P2, EpBulk3) == USB_OK, "another pipe opened");
    UsbClosePipe(&P2);
    CHECK(o->Zombie == NULL, "the kept ED freed by the next close");
    Over();
}

static void TestCloseDuringPoll(void)
{
    OED *q, *q2;
    OHC *o;

    Machine("a close while a poll walks the done queue", 0);
    o = OHCP(Hc);
    q = (OED *)P.HcPriv;
    Submit(&X1, 0x10000, 64);
    q2 = Second();
    Retire(q2, 1, 0, 0);
    Retire(q, 1, 0, 0);             /* the queue: q's TD, then q2's */
    Frame();
    P.Cur = P.Tail = NULL;          /* X1 is left with its pipe */
    PollAtFilled = 1;
    Hc->Ops->PipeClose(&P);
    CHECK(PollAtFilled == 0, "a poll made during the close, after the ED left its list");
    CHECK(OwnCount(q2) == 0 && !X3.Busy && X3.Status == USB_OK,
          "the TD behind the closed ED's back, its transfer completed");
    CHECK(o->Zombie == NULL, "the closed ED's TD back, the ED freed by the close");
    CHECK(!(R.Status & INT_WDH) && o->Hcca[33] == 0, "the queue acknowledged");
    CHECK(Unknowns == 0, "no address unknown");
    Over();
}

static void TestUnknownThenKnown(void)
{
    OED *q, *q2;
    OHC *o;

    Machine("a done queue address of an ED on no list at one walk, back at the next", 0);
    o = OHCP(Hc);
    q = (OED *)P.HcPriv;
    Submit(&X1, 0x10000, 64);
    q2 = Second();
    Retire(q2, 1, 0, 0);
    Retire(q, 1, 0, 0);             /* the queue: q's TD, then q2's */
    Frame();
    CHECK(o->Head[2].Next == q2, "the second ED first on the bulk list");
    o->Head[2].Next = q2->Next;     /* on no list, as between two lists */
    Poll();
    CHECK(OwnCount(q) == 0 && !X1.Busy, "the TD before it back, its transfer completed");
    CHECK(OwnCount(q2) == 1 && X3.Busy, "the unknown one not");
    CHECK((R.Status & INT_WDH) && (o->Hcca[33] & ~0xFUL) == q2->TdPhys[q2->Chain[0]],
          "the queue not acknowledged, its rest kept from that address");
    CHECK(Unknowns == 0, "nothing logged");
    o->Head[2].Next = q2;
    Poll();
    CHECK(OwnCount(q2) == 0 && !X3.Busy && X3.Status == USB_OK,
          "the rest walked at the next poll, its transfer completed");
    CHECK(!(R.Status & INT_WDH) && o->Hcca[33] == 0, "the queue acknowledged");
    Over();
}

static void TestIsoCloseDuringQueue(void)
{
    static USB_PIPE pi;
    static USB_ISO_PACKET pk[1];
    static USB_XFER xi;
    OED *q;
    OHC *o;
    OISO *iso;
    ULONG *itd;
    ULONG itdPhys;

    Machine("an isochronous pipe closed while its ITD is in the done queue", 0);
    o = OHCP(Hc);
    q = (OED *)P.HcPriv;
    CHECK(UsbOpenPipe(D, &pi, EpIsoIn) == USB_OK, "an isochronous pipe opened");
    iso = (OISO *)pi.HcPriv;
    memset(&xi, 0, sizeof(xi));
    memset(pk, 0, sizeof(pk));
    pk[0].Length = 64;
    xi.Pipe = &pi;
    xi.Phys = 0x40000;
    xi.Iso = pk;
    xi.IsoCount = 1;
    xi.IsoPolicy = USB_ISO_ASAP;
    xi.DirIn = 1;
    CHECK(UsbSubmit(&xi) == USB_OK, "an ITD queued");
    itd = OISO_TD(iso)[xi.Hc[1]];
    itdPhys = OISO_PHYS(iso)[xi.Hc[1]];
    Submit(&X1, 0x10000, 64);
    Retire(q, 1, 0, 0);             /* the bulk TD first, then the ITD */
    itd[0] &= 0x0FFFFFFFUL;         /* the ITD retired, condition code 0 */
    itd[2] = DoneHead;
    DoneHead = itdPhys;
    Frame();                        /* the queue: the ITD, then the bulk TD */
    Hc->Ops->PipeClose(&pi);
    CHECK(o->IsoZombie == iso, "the ring kept while its retired ITD is out");
    Poll();
    CHECK(OwnCount(q) == 0 && !X1.Busy && X1.Status == USB_OK,
          "the walk past the ITD: the bulk TD back, its transfer completed");
    CHECK(!(R.Status & INT_WDH) && o->Hcca[33] == 0, "the queue acknowledged");
    CHECK(Unknowns == 0, "no address unknown");
    ZombieReap(o, FALSE);
    CHECK(o->IsoZombie == NULL, "the ring freed by the next reap");
    Over();
}

static void TestStranger(void)
{
    OHC *o;
    ULONG i;

    Machine("a done queue naming no descriptor of ours", 0);
    o = OHCP(Hc);
    o->Hcca[33] = 0x00ABC000UL;
    R.Status |= INT_WDH;
    for (i = 1; i < DONE_WAIT_WALKS; i++) {
        Poll();
    }
    CHECK(Unknowns == 0, "nothing logged for DONE_WAIT_WALKS - 1 walks");
    CHECK(o->Hcca[33] == 0x00ABC000UL && (R.Status & INT_WDH), "the queue held");
    Poll();
    CHECK(Unknowns == 1, "logged at the last");
    CHECK(o->Hcca[33] == 0 && !(R.Status & INT_WDH), "the walk ended, the queue acknowledged");
    o->Hcca[33] = 0x00ABC000UL;
    R.Status |= INT_WDH;
    for (i = 0; i < DONE_WAIT_WALKS; i++) {
        Poll();
    }
    CHECK(o->Hcca[33] == 0 && !(R.Status & INT_WDH), "a second time: acknowledged");
    CHECK(Unknowns == 1, "logged once");
    Over();
}

/* Deferred context, inside the cancel's first sleep: another processor's
   run completes X1, whose TD the controller has retired and written back,
   and X2 is submitted on the queue it left empty */
static void PollThenSubmit(void)
{
    OED *q = (OED *)P.HcPriv;

    Retire(q, 1, 0, 0);
    Frame();
    RdcuCtlDeferred(Ctl);
    CHECK(!X1.Busy && X1.Status == USB_OK && Completed == 1, "the transfer completed by a poll during the cancel's wait");
    Submit(&X2, 0x20000, 64);
    CHECK(P.Cur == &X2 && OwnCount(q) == 1, "another submitted on the queue it left, its TD the controller's");
}

static void TestSubmitDuringCancel(void)
{
    OED *q;

    Machine("a transfer submitted during the core's cancel", 0);
    q = (OED *)P.HcPriv;
    Submit(&X1, 0x10000, 64);
    SleepOnce = PollThenSubmit;
    UsbCancelPipe(&P);
    CHECK(SleepOnce == NULL, "the cancel slept");
    CHECK(!X2.Busy && X2.Status == USB_ERR_ABORTED && X2.Actual == 0, "still queued when the loop ran: ended as aborted");
    Poll();
    CHECK(Completed == 2, "its callback run by the deferred run the cancel asked for");
    CHECK(P.Cur == NULL && P.Tail == NULL && OwnCount(q) == 0, "nothing left on the pipe, its TD back");
    Over();
}

/* X1's callback when it is to submit X2 on the pipe, once */
static int ResubmitLeft;
static void ResubmitDone(USB_XFER *X)
{
    (void)X;
    Completed++;
    if (ResubmitLeft > 0) {
        ResubmitLeft--;
        Submit(&X2, 0x20000, 64);
    }
}

static void TestSubmitFromCancelPoll(void)
{
    OED *q;

    Machine("a transfer submitted from a callback after the cancel", 0);
    q = (OED *)P.HcPriv;
    Submit(&X1, 0x10000, 64);
    X1.Complete = ResubmitDone;
    ResubmitLeft = 1;
    UsbCancelPipe(&P);
    Poll();
    CHECK(!X1.Busy && X1.Status == USB_ERR_ABORTED && Completed == 1, "the transfer queued ended as aborted, its callback run");
    CHECK(ResubmitLeft == 0, "its callback submitted another, from the deferred run after the cancel");
    CHECK(X2.Busy && P.Cur == &X2 && P.Tail == &X2, "that one stays queued after the cancel returns");
    CHECK(OwnCount(q) == 1, "its TD the controller's");
    Retire(q, 1, 0, 0);
    Frame();
    Poll();
    CHECK(!X2.Busy && X2.Status == USB_OK && X2.Actual == 64 && Completed == 2, "and it completes as any transfer");
    CHECK(P.Cur == NULL && OwnCount(q) == 0, "its TD back");
    Over();
}

/* The shared stop (design record 0041, section 3.3, on the contract
   UsbCtlStop): Marked 0 the host's stop gone, 1 a controller marked
   removed before an ordinary stop, as its poll marks it on reading all
   ones, 2 an ordinary stop during whose detach another processor's run
   finds HcInterruptStatus reading all ones */
static void TestRemovedStop(int Marked)
{
    RDCU_BOOL proven;
    ULONG frees, writes;

    Machine(Marked == 2 ? "the shared stop, a deferred run during its detach reading all ones"
            : Marked ? "the shared stop of a controller marked removed" : "the shared stop, gone", 0);
    Hc->RootDev[1] = D;
    if (Marked == 2) {
        /* endpoint 0 open, so that the detach's close unlinks an ED and
           takes the lock the run waits for */
        CHECK(Hc->Ops->PipeOpen(&D->Ep0) == USB_OK, "endpoint 0 opened");
        D->Ep0.Opened = 1;
    }
    Submit(&X1, 0x10000, 64);
    if (Marked == 1) {
        Hc->Removed = 1;
    }
    frees = DmaFrees;
    writes = Writes;
    PollAtUnlink = (Marked == 2);
    FhSetContext(FH_CTX_WORK);
    if (Marked == 0) {
        Host.Cancel = RDCU_CANCEL_GONE;
        proven = RdcuCtlStop(Ctl, RDCU_TRUE);
    } else {
        Host.Cancel = RDCU_CANCEL_STOPPING;
        proven = RdcuCtlStop(Ctl, RDCU_FALSE);
    }
    Poll();
    CHECK(Hc->RootDev[1] == NULL && !D->InUse, "its device detached");
    CHECK(!X1.Busy && X1.Status == USB_ERR_ABORTED && Completed == 1, "its transfer ended as aborted and called back");
    if (Marked == 2) {
        CHECK(PollAtUnlink == 0 && RunReads == 0 && !Hc->Removed,
              "the run during the detach reads no register and marks nothing: the controller is stopped");
        CHECK(proven == RDCU_TRUE && !Hc->DmaKept && DmaFrees > frees,
              "the halt proven: endpoint 0's ED given back at the detach");
        UsbClosePipe(&P);
        R.StatusDead = 0;
    } else {
        CHECK(proven == RDCU_FALSE && Hc->Removed && Hc->DmaKept && !Hc->Running, "removed and kept: not proven");
        CHECK(Host.DmaKept == 1, "the memory told kept once");
        CHECK(Writes == writes, "no register written by the stop of a controller removed");
        /* the contract's form: the host fences a removed controller
           (bus mastering off, record 0018), and the retirement then takes
           the TDs back as after a proven halt; the core's memory stays
           kept */
        CHECK(Host.BusMasterOffs == 1 && P.HcPriv != NULL && OwnCount((OED *)P.HcPriv) == 0,
              "fenced by the host: the retirement takes its TDs back, the ED still its pipe's");
        UsbClosePipe(&P);
        CHECK(DmaFrees == frees, "no TD taken back and no ED freed to the DMA pool at the close");
        Finish();
        CHECK(DmaFrees == frees, "the release frees nothing of a removed controller");
        Destroy();
        UsbLogTap = NULL;
        Host.WaitHook = Hook;
        NoViolation();
        return;
    }
    Over();
}

/* ---- The watchdog's evidence (design record 0052, section 7.2) -------- */

/* one completion: a transfer submitted, its TD retired, the frame's end
   writing the done queue back */
static void Complete(void)
{
    OED *q = (OED *)P.HcPriv;

    if (!X1.Busy) {
        Submit(&X1, 0x10000, 64);
    }
    Retire(q, 1, 0, 0);
    Frame();
}

/* the controller's line, as the handler would be asked for it */
static int OhciLine(void)
{
    return (R.Enable & INT_MIE) && (R.Status & R.Enable & 0x7FUL) != 0;
}

/* the host's handler for the line, in interrupt context */
static void Handler(void)
{
    int saved = FhContext();

    FhSetContext(FH_CTX_INTERRUPT);
    while (OhciLine()) {
        if (!RdcuCtlInterrupt(Ctl)) {
            break;
        }
    }
    FhSetContext(saved);
}

static RDCU_U32 Look(RDCU_U32 Ms)
{
    RDCU_U32 nb = 0;

    FhSetClock(Ms);
    FhSetContext(FH_CTX_WORK);
    (void)RdcuCtlWork(Ctl, &nb);
    return Hc->Irq.Fallback;
}

/* the line masked, the host's timer poll every millisecond and its looks
   every 200 ms: the poll walks each queue before the look, and its count
   moves the controller after three looks */
static void TestMaskedWithTimer(void)
{
    RDCU_U32 t0, ms;

    Machine("the watchdog: the line masked, a timer poll every millisecond", 1);
    t0 = RdcuSvcClockMs();
    for (ms = 1; ms <= 2000 && Hc->Irq.Live; ms++) {
        FhSetClock(t0 + ms);
        if (ms % 10 == 0) {
            Complete();
        }
        Poll();
        if (ms % 200 == 0) {
            (void)Look(t0 + ms);
        }
    }
    CHECK(Hc->Irq.Fallback == USB_IRQ_UNROUTED && !Hc->Irq.Live, "moved to polling");
    CHECK(ms <= 801, "after the first look and three more");
    CHECK(OHCP(Hc)->PollTook > 0, "by the poll's count");
    CHECK(Completed > 10 && Hc->IrqClaims == 0, "the transfers completed by the poll, none by a handler");
    Over();
}

/* the line delivered, each completion landing just before a timer poll,
   the handler run Delay ms later: a working line stays live under 20 ms
   real; held past the threshold at every look, the controller moves */
static void TestInterleaved(RDCU_U32 Delay, int Moves)
{
    RDCU_U32 t0, ms, due = 0;
    int moved = 0;

    Machine(Moves ? "the watchdog: the line delivered, the handler held past the threshold" :
            Delay == 5 ? "the watchdog: the line delivered, every poll ahead of the handler by 5 ms" :
                         "the watchdog: the line delivered, every poll ahead of the handler by 19 ms", 1);
    t0 = RdcuSvcClockMs();
    for (ms = 1; ms <= 1300; ms++) {
        FhSetClock(t0 + ms);
        if (ms % 200 == 150) {
            Complete();
            due = ms + Delay;
        }
        Poll();
        if (due != 0 && ms == due) {
            Handler();
            due = 0;
        }
        if (ms % 200 == 0 && Look(t0 + ms) != 0) {
            moved = 1;
            break;
        }
    }
    if (Moves) {
        CHECK(moved && Hc->Irq.Fallback == USB_IRQ_UNROUTED, "moved to polling");
        CHECK(OHCP(Hc)->PollTook > 0 && Hc->IrqClaims == 0,
              "the poll walked each queue first: counted, the handler found nothing");
    } else {
        CHECK(!moved && Hc->Irq.Live, "live after six looks");
        CHECK(OHCP(Hc)->PollTook == 0, "nothing counted");
        CHECK(Hc->IrqClaims == 6 && Completed == 6, "each queue masked by the handler, then walked by the poll");
    }
    Over();
}

/* the threshold against the clock: DoneHeld reached through the deferred
   run with WritebackDoneHead set and enabled, the clock as the case reads
   it */
static void TestHeldAt(RDCU_U32 First, RDCU_U32 Then, int Counted, const char *Name)
{
    OHC *o;
    ULONG took;

    Machine(Name, 1);
    o = OHCP(Hc);
    R.Status |= INT_WDH;
    FhSetClock(First);
    Poll();
    CHECK(o->WdhSeen && (R.Status & INT_WDH) && o->PollTook == 0, "first sight: left, noted");
    took = o->PollTook;
    FhSetClock(Then);
    Poll();
    if (Counted) {
        CHECK(o->PollTook == took + 1 && !(R.Status & INT_WDH) && !o->WdhSeen, "counted, walked and acknowledged");
    } else {
        CHECK(o->PollTook == took && (R.Status & INT_WDH), "not counted, still left");
    }
    Over();
}

/* real time in microseconds read through a clock of 16 ms steps, floored
   or rounded to the nearest step, or through a millisecond count whose
   every reading lags real time by 0 to 15 ms, at random, kept monotonic:
   each reading's error in one window narrower than a step (the clock
   assumption, rdcuhost.h, RdcuSvcClockMs). The first count must come
   after more than 20 ms real and by 52 ms real plus the poll interval
   (1 ms) */
static RDCU_U32 ClockPrev;

static RDCU_U32 ClockRead(RDCU_U32 Us, int Kind, RDCU_U32 Jit)
{
    RDCU_U32 v;

    if (Kind == 0) {
        return (Us / 16000) * 16;
    }
    if (Kind == 1) {
        return ((Us + 8000) / 16000) * 16;
    }
    v = Us / 1000 - Jit % 16;
    if (v < ClockPrev) {
        v = ClockPrev;
    }
    ClockPrev = v;
    return v;
}

static void TestClocks(void)
{
    static const char *const name[3] = {
        "the threshold: a clock of 16 ms steps, floored",
        "the threshold: a clock rounded to the nearest 16 ms",
        "the threshold: a clock whose readings jitter within one step"
    };
    int kind;
    RDCU_U32 phase, base;
    RDCU_U32 seed = 12345;
    int early, late, n;

    for (kind = 0; kind < 3; kind++) {
        Machine(name[kind], 1);
        early = late = n = 0;
        /* each sight 128 ms after the last, a whole number of steps, so
           that the clock never moves back and each phase is as asked */
        base = 1000000;
        for (phase = 0; phase < 32000; phase += 250, base += 128000) {
            OHC *o = OHCP(Hc);
            RDCU_U32 us = base + phase;
            ULONG took = o->PollTook;

            R.Status |= INT_WDH;
            ClockPrev = 0;
            seed = seed * 1103515245UL + 12345UL;
            FhSetClock(ClockRead(us, kind, (seed >> 8) % 16000));
            Poll();
            while (o->PollTook == took && us < base + phase + 100000) {
                us += 1000;
                seed = seed * 1103515245UL + 12345UL;
                FhSetClock(ClockRead(us, kind, (seed >> 8) % 16000));
                Poll();
            }
            n++;
            if (us - (base + phase) <= 20000) {
                early++;
            }
            if (us - (base + phase) > 53000) {
                late++;
            }
        }
        CHECK(n > 100 && early == 0, "never counted at or before 20 ms real");
        CHECK(late == 0, "always counted by 52 ms real plus the poll interval");
        Over();
    }
}

/* the note belongs to one queue: a poll notes queue A, EdWaitBack walks
   and acknowledges A, the controller writes queue B, the next poll finds
   B: B noted afresh, nothing counted until B has aged */
static void TestNotePerQueue(void)
{
    OHC *o;
    OED *q;
    RDCU_U32 t;

    Machine("the note: queue A walked by EdWaitBack, queue B aged from its own sight", 1);
    o = OHCP(Hc);
    q = (OED *)P.HcPriv;
    t = RdcuSvcClockMs() + 1000;
    FhSetClock(t);
    Complete();
    Poll();
    CHECK(o->WdhSeen && o->WdhSince == t, "queue A noted");
    FhSetClock(t + 30);
    FhSetContext(FH_CTX_WORK);
    EdWaitBack(o, q);
    CHECK(!(R.Status & INT_WDH) && !o->WdhSeen, "A walked and acknowledged by EdWaitBack: the note cleared");
    Poll();
    CHECK(!X1.Busy && o->PollTook == 0, "its transfer completed by the next poll, nothing counted");
    Complete();
    FhSetClock(t + 40);
    Poll();
    CHECK(o->PollTook == 0 && o->WdhSeen && o->WdhSince == t + 40 && (R.Status & INT_WDH),
          "B noted afresh, nothing counted");
    FhSetClock(t + 75);
    Poll();
    CHECK(o->PollTook == 0, "35 after B's sight: not yet");
    FhSetClock(t + 76);
    Poll();
    CHECK(o->PollTook == 1 && !(R.Status & INT_WDH), "36 after B's sight: counted and walked");
    Over();
}

int main(void)
{
    TestAfterWriteBack();
    TestShortPacket();
    TestCancel(1);
    TestCancel(0);
    TestClose();
    TestCloseDuringPoll();
    TestUnknownThenKnown();
    TestIsoCloseDuringQueue();
    TestStranger();
    TestSubmitDuringCancel();
    TestSubmitFromCancelPoll();
    TestRemovedStop(0);
    TestRemovedStop(1);
    TestRemovedStop(2);
    TestMaskedWithTimer();
    TestInterleaved(5, 0);
    TestInterleaved(19, 0);
    TestInterleaved(40, 1);
    TestHeldAt(1600, 1632, 0, "the threshold: a 16 ms clock, one step after first sight");
    TestHeldAt(1600, 1648, 1, "the threshold: a 16 ms clock, two steps after first sight");
    TestHeldAt(1000, 1035, 0, "the threshold: a 1 ms clock, 35 after first sight");
    TestHeldAt(1000, 1036, 1, "the threshold: a 1 ms clock, 36 after first sight");
    TestClocks();
    TestNotePerQueue();
    if (Fails == 0) {
        printf("test_ohci_ctdone: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ohci_ctdone: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
