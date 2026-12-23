/*
 * test_ohci_ctparts.c - the OHCI core's OUT packet budget and its control
 * data stage in parts of one data TD, on the fake host of the contract
 * (src/ohci/hcohci.c built with RDCU_ON_CONTRACT, through its table
 * RdcuCoreOhci and the front): the setting RDCU_SET_OHCI_OUT_PACKETS read
 * at the start (design record 0009, option D; roadmap questions 22 and
 * 23), an OUT transfer queued in parts of at most that many service steps,
 * each next part queued by CheckEd once the last part's TDs have come back
 * from the done queue (record 0024), the zero-length packet in the part
 * that ends the data or in a part of its own (design record 0045, section
 * 2.3), and a control data stage in parts of one data TD each (design
 * record 0055, sections 4 and 8). These are the cases of the interim
 * seam's suites test_ohci_parts.c and test_ohci_ctlsplit.c that
 * test_ohci_ct.c and test_ohci_ctm.c do not cover (design record 0056,
 * section 13.4; release 2's task 2.3-2); docs/testing/seam-cases-ohci.md
 * lists the old cases and where each is now.
 *
 * As test_x98_ohci.c does, it includes test_ohci_ctm.c for its register
 * model (HcControl, HcCommandStatus, the interrupt status and enables, a
 * root hub of two ports), its set-up and its helpers, and runs only the
 * cases below. Its own wait hook replaces ctm's list processing: at each
 * virtual millisecond of a wait the controller's frame may end (the done
 * queue written back) and a deferred run may follow, as a case asks. Its
 * own wrapper of the model's register write counts ControlListFilled.
 * The fake's device addresses are not the processor's: the models reach a
 * TD through the core's own tables (OED.Td, OED.TdPhys); the data buffers
 * are addresses that are only followed, never read or written.
 *
 * Two controller models over one ED, each driven by the case:
 *
 * The parts model (OHCI 1.0a, sections 4.3.1, 4.4.2.3, 6.4.4.5.1): one
 * pass services every TD from HeadP to TailP, each retired whole with
 * condition code NoError, linked at the head of its done queue through
 * NextTD, HeadP moved on and toggleCarry left as the TD's last packet
 * leaves it (the TD's own T when its MSB is set, else the carry; section
 * 4.3.1.3.4); a pass's service steps counted as one per packet of an OUT
 * or SETUP TD and one per TD of no data. Every TD serviced is logged with
 * its direction, toggle, buffer and length and the pass it was in, so a
 * case checks the packets the device would see across the parts.
 *
 * The packet model, for the control split: the TD at HeadP run packet by
 * packet with its toggle from its own T when that field's MSB is set,
 * else from the ED's toggleCarry; packets of the ED's MaximumPacketSize or
 * what is left; the page crossing from BufferEnd's upper 20 bits (section
 * 4.3.1.3.1) and the remaining size by the 13-bit subtraction (6.4.4.2);
 * a short IN packet NoError with bufferRounding set, else DataUnderrun
 * with the ED halted (4.3.1.3.5); an error its code, the ED halted; the
 * retired TD linked into the done queue and the carry written. Behind it
 * ctldev.h's device, which follows addresses only.
 *
 * A frame's end writes the done queue to HccaDoneHead only while
 * WritebackDoneHead is clear, then sets it (section 6.4.4.5).
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#undef main
#define main ohci_ctparts_unused_main
#include "test_ohci_ctm.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-ohci-seam-mutations.py);
   test_ohci_ctm.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

#include "ctldev.h"

extern void (*UsbLogTap)(const char *Line);

/* ---- The log ----------------------------------------------------------- */

static char Lines[32][160];
static int NLines;

static void Tap(const char *Line)
{
    if (NLines < 32) {
        strncpy(Lines[NLines], Line, sizeof(Lines[0]) - 1);
        Lines[NLines][sizeof(Lines[0]) - 1] = 0;
        NLines++;
    }
}

static int Logged(const char *Text)
{
    int i, n = 0;

    for (i = 0; i < NLines; i++) {
        if (strstr(Lines[i], Text) != NULL) {
            n++;
        }
    }
    return n;
}

/* ---- The machine ------------------------------------------------------- */

static ULONG DoneHead;          /* the controller's HcDoneHead */
static int Live;                /* the case's controller started: the hook may poll */
static int FrameOnSleep;        /* a wait's millisecond ends a frame */
static int PollOnSleep;         /* and a deferred run follows it, as the host's during a wait */
static int QueuedInSleep;       /* a TD the controller's after such a run */
static ULONG Filled;            /* ControlListFilled written */
static USB_DEV PDev;
static USB_PIPE P;
static USB_XFER X1;
static ULONG Completed;

static OED *Q(void)
{
    return (OED *)P.HcPriv;
}

static int OwnCount(OED *q)
{
    int k, n = 0;

    for (k = 0; k < q->NTd; k++) {
        n += q->Td[k][TD_OWN] != 0;
    }
    return n;
}

/* the frame's end: the done queue written back only while WD is clear */
static void DoneFrame(void)
{
    OHC *o = (OHC *)Hc->Priv;

    if (o->Started && DoneHead != 0 && !(R.Status & INT_WDH)) {
        o->Hcca[33] = DoneHead;
        DoneHead = 0;
        R.Status |= INT_WDH;
    }
}

/* one deferred run, as the host's; the context restored after it */
static void Poll(void)
{
    int saved = FhContext();

    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(saved);
}

/* At each virtual millisecond of a wait, once the case's controller has
   started: the frame's end and a deferred run, as the case asks */
static void PartsHook(RDCU_HOST *h, void *c)
{
    (void)h;
    (void)c;
    if (!Live) {
        return;
    }
    if (FrameOnSleep) {
        DoneFrame();
    }
    if (PollOnSleep) {
        Poll();
        if (P.HcPriv != NULL && OwnCount(Q()) != 0) {
            QueuedInSleep = 1;
        }
    }
}

/* Any context, as the model */
static void CountWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    if ((ULONG)((volatile UCHAR *)base - Space) + offset == OR_CMDSTATUS && (value & CS_CLF)) {
        Filled++;
    }
    ModelWrite(base, offset, width, value);
}

static void XDone(USB_XFER *X)
{
    (void)X;
    Completed++;
}

/* A fresh controller started with the budget, a device at address 1 and
   one pipe of the type opened on the core; work context */
static void Machine(const char *Name, ULONG Budget, UCHAR Type, UCHAR DirIn, USHORT Mp, UCHAR Speed)
{
    if (Live) {
        NoViolation();
    }
    Live = 0;
    Fresh(Name);
    Host.WaitHook = PartsHook;
    FhRegWrite = CountWrite;
    UsbLogTap = Tap;
    NLines = 0;
    DoneHead = 0;
    FrameOnSleep = PollOnSleep = QueuedInSleep = 0;
    Filled = 0;
    Completed = 0;
    Settings[RDCU_SET_OHCI_OUT_PACKETS].Value = Budget;
    CHECK(DoStart() == RDCU_OK && Hc->Running, "started");
    Live = 1;
    memset(&PDev, 0, sizeof(PDev));
    PDev.Hc = Hc;
    PDev.Address = 1;
    PDev.Speed = Speed;
    memset(&P, 0, sizeof(P));
    P.Dev = &PDev;
    P.Type = Type;
    P.Endpoint = (UCHAR)(Type == USB_EP_CONTROL ? 0 : 1);
    P.DirIn = DirIn;
    P.Interval = 1;
    P.MaxPacket = Mp;
    CHECK(Hc->Ops->PipeOpen(&P) == USB_OK && P.HcPriv != NULL, "the pipe opened");
    P.Opened = 1;
    FhSetContext(FH_CTX_WORK);
}

/* ---- The parts model --------------------------------------------------- */

/* every TD the parts model serviced, in order */
typedef struct {
    ULONG Dp;           /* TD_DP_SETUP, TD_DP_OUT or TD_DP_IN */
    ULONG T;            /* the TD's T field as queued */
    ULONG Toggle;       /* the toggle of its first packet */
    ULONG Start;
    ULONG Len;
    int Part;
} TDREC;

static TDREC Log[600];
static int LogN;
static int Parts;
static int MaxSteps;
static UCHAR SubmitZero;        /* the next PSubmit asks for the zero-length packet */

/* Max TDs from the ED's head (all of them to its tail when Max is -1)
   retired whole; the service steps */
static int ServiceN(OED *q, int Max)
{
    ULONG mp = P.MaxPacket;
    int steps = 0;

    while (Max-- != 0 && (q->Ed[2] & ~0xFUL) != (q->Ed[1] & ~0xFUL)) {
        ULONG head = q->Ed[2] & ~0xFUL;
        ULONG *t = TdOf(q, head);
        ULONG len, tf, carry, tog, pk;

        if (t == NULL) {
            CHECK(0, "the head names a TD of the ED");
            break;
        }
        len = t[1] != 0 ? t[3] - t[1] + 1 : 0;
        tf = (t[0] >> 24) & 3;
        carry = (q->Ed[2] & ED_CARRY) ? 1 : 0;
        tog = (tf & 2) ? (tf & 1) : carry;
        pk = len != 0 ? (len + mp - 1) / mp : 1;
        if (LogN < (int)(sizeof(Log) / sizeof(Log[0]))) {
            Log[LogN].Dp = t[0] & 0x00180000UL;
            Log[LogN].T = tf;
            Log[LogN].Toggle = tog;
            Log[LogN].Start = t[1];
            Log[LogN].Len = len;
            Log[LogN].Part = Parts;
            LogN++;
        }
        steps += (int)pk;
        tog ^= pk & 1;
        t[0] = (t[0] & 0x00FFFFFFUL) | 0x02000000UL | (tog << 24);  /* NoError, T written back */
        t[1] = 0;
        q->Ed[2] = (t[2] & ~0xFUL) | (tog ? ED_CARRY : 0);
        t[2] = DoneHead;
        DoneHead = head;
    }
    return steps;
}

static int Service(OED *q)
{
    return ServiceN(q, -1);
}

/* parts serviced, written back and polled until the transfer ends */
static void RunToEnd(USB_XFER *X)
{
    OED *q = Q();
    int guard = 0;

    while (X->Busy && guard++ < 200) {
        int s = Service(q);
        if (s > MaxSteps) {
            MaxSteps = s;
        }
        Parts++;
        DoneFrame();
        Poll();
    }
}

static void PMachine(const char *Name, ULONG Budget, UCHAR Type, UCHAR DirIn, USHORT Mp)
{
    Machine(Name, Budget, Type, DirIn, Mp, USB_SPEED_FULL);
    LogN = Parts = MaxSteps = 0;
}

static void PSubmit(USB_XFER *X, ULONG Phys, ULONG Len, UCHAR DirIn)
{
    memset(X, 0, sizeof(*X));
    X->ZeroPacket = SubmitZero;
    SubmitZero = 0;
    X->Pipe = &P;
    X->Phys = Phys;
    X->Length = Len;
    X->DirIn = DirIn;
    X->SetupPhys = 0x7000;
    X->Complete = XDone;
    CHECK(UsbSubmit(X) == USB_OK && X->Busy, "submitted");
}

/* the controller stalls the TD at the ED's head at its first packet, the
   done queue written back, a deferred run */
static void StallHead(OED *q)
{
    ULONG head = q->Ed[2] & ~0xFUL;
    ULONG *t = TdOf(q, head);

    if (t == NULL) {
        CHECK(0, "a TD at the head to stall");
        return;
    }
    t[0] = (t[0] & 0x0FFFFFFFUL) | ((ULONG)CC_STALL << 28);
    q->Ed[2] = (t[2] & ~0xFUL) | ED_HALTED | (q->Ed[2] & ED_CARRY);
    t[2] = DoneHead;
    DoneHead = head;
    DoneFrame();
    Poll();
}

/* the data TDs of the log: contiguous from Phys, Len in all, each packet's
   toggle the one after the last (the first is First) */
static int DataGood(ULONG Phys, ULONG Len, ULONG First, ULONG Dp)
{
    ULONG at = Phys;
    ULONG tog = First;
    int i;

    for (i = 0; i < LogN; i++) {
        ULONG pk;
        if (Log[i].Dp != Dp || Log[i].Len == 0) {
            continue;
        }
        if (Log[i].Start != at || Log[i].Toggle != tog) {
            return 0;
        }
        pk = (Log[i].Len + P.MaxPacket - 1) / P.MaxPacket;
        at += Log[i].Len;
        tog ^= pk & 1;
    }
    return at == Phys + Len;
}

/* the TDs of 0 bytes of the direction in the log, and the last's index */
static int ZeroTds(ULONG Dp, int *Last)
{
    int i, n = 0;

    *Last = -1;
    for (i = 0; i < LogN; i++) {
        if (Log[i].Dp == Dp && Log[i].Len == 0) {
            n++;
            *Last = i;
        }
    }
    return n;
}

/* exactly one TD of 0 bytes, the last serviced, in part Part, its toggle
   from the carry and the one after the data's, the data before it as one
   transfer's */
static void OneZeroTd(ULONG Phys, ULONG Len, int Part)
{
    int last;

    CHECK(ZeroTds(TD_DP_OUT, &last) == 1, "exactly one TD of 0 bytes");
    CHECK(last == LogN - 1, "after all the data");
    if (last >= 0) {
        CHECK(Log[last].Part == Part, "in the part expected");
        CHECK(!(Log[last].T & 2) && Log[last].Toggle == ((Len / P.MaxPacket) & 1),
              "its toggle from the carry, the one after the data's");
        CHECK(Log[last].Start == 0, "CurrentBufferPointer 0");
    }
    CHECK(DataGood(Phys, Len, 0, TD_DP_OUT), "the data contiguous, the toggles alternating");
}

/* ---- The parts cases --------------------------------------------------- */

static void Setting(void)
{
    PMachine("the setting 0", 0, USB_EP_BULK, 0, 64);
    CHECK(OHCP(Hc)->OutPackets == 0, "0: no budget");
    CHECK(Logged("OUT transfers in parts") == 0, "0: nothing logged");
    PMachine("the setting 1", 1, USB_EP_BULK, 0, 64);
    CHECK(OHCP(Hc)->OutPackets == OHCI_OUT_MIN && OHCI_OUT_MIN == 3, "1: raised to 3");
    PMachine("the setting 2", 2, USB_EP_BULK, 0, 64);
    CHECK(OHCP(Hc)->OutPackets == 3, "2: raised to 3");
    PMachine("the setting 32", 32, USB_EP_BULK, 0, 64);
    CHECK(OHCP(Hc)->OutPackets == 32, "32: taken");
    CHECK(Logged("ohci: OUT transfers in parts of at most 32 packets") == 1, "32: logged once");
}

/* WINUSB 1.4's bulk TDs, as its OhciSubmit builds them: up to the end of
   the second 4 KB page each, a TD that is cut a multiple of the packet
   size, the last rounding */
static void ParentBulk(ULONG Dp)
{
    OED *q = Q();
    ULONG done = 0;
    int n = 0;
    int ok = 1;

    do {
        ULONG phys = X1.Phys + done;
        ULONG len = X1.Length - done;
        ULONG room = 0x2000 - (phys & 0xFFF);
        ULONG *t = q->Td[q->Chain[n]];
        ULONG next = n + 1 < q->Used ? q->TdPhys[q->Chain[n + 1]] : q->TdPhys[q->Dummy];
        ULONG flags;
        if (len > room) {
            len = room - room % P.MaxPacket;
        }
        done += len;
        flags = Dp | TD_CC_NOTACC | (done == X1.Length ? TD_ROUNDING : 0);
        if (t[0] != flags || t[1] != phys || t[3] != phys + len - 1 || t[2] != next) {
            ok = 0;
        }
        n++;
    } while (done < X1.Length && n < q->Used);
    CHECK(ok && q->Used == n && done == X1.Length, "the parent's TDs, field for field");
    CHECK((q->Ed[1] & ~0xFUL) == q->TdPhys[q->Dummy], "the tail the new dummy");
}

static void NoBudget(void)
{
    OED *q;
    ULONG *t;

    PMachine("no budget: a bulk OUT of 64 KB", 0, USB_EP_BULK, 0, 64);
    PSubmit(&X1, 0x10000, 0x10000, 0);
    CHECK(X1.Hc[1] == 0x10000 && X1.Hc[2] == 0, "all of it queued at once");
    ParentBulk(TD_DP_OUT);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 0x10000 && Completed == 1 && Parts == 1,
          "one part, 65,536 bytes");

    PMachine("no budget: a bulk OUT of 48 KB not page aligned", 0, USB_EP_BULK, 0, 64);
    PSubmit(&X1, 0x10200, 0xC000, 0);
    ParentBulk(TD_DP_OUT);

    /* a stage of one data TD: the record 0055 split leaves it whole */
    PMachine("no budget: a control OUT of 2,048 bytes", 0, USB_EP_CONTROL, 0, 64);
    q = Q();
    PSubmit(&X1, 0x10000, 2048, 0);
    t = q->Td[q->Chain[0]];
    CHECK(t[0] == (TD_DP_SETUP | TD_T_DATA0 | TD_CC_NOTACC) && t[1] == 0x7000 && t[3] == 0x7007, "the SETUP");
    t = q->Td[q->Chain[1]];
    CHECK(t[0] == (TD_DP_OUT | TD_T_DATA1 | TD_ROUNDING | TD_CC_NOTACC) && t[1] == 0x10000 &&
          t[3] == 0x10000 + 2047, "one data TD");
    t = q->Td[q->Chain[2]];
    CHECK(t[0] == (TD_DP_IN | TD_T_DATA1 | TD_CC_NOTACC) && t[1] == 0 && t[3] == 0, "the STATUS");
    CHECK(q->Used == 3 && X1.Hc[1] == 2048, "three TDs, all queued");
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 2048 && Parts == 1, "one part, 2,048 bytes");
}

static void InNotSplit(void)
{
    PMachine("a bulk IN of 64 KB under the budget 32", 32, USB_EP_BULK, 1, 64);
    PSubmit(&X1, 0x10000, 0x10000, 1);
    CHECK(X1.Hc[1] == 0x10000, "all of it queued at once");
    ParentBulk(TD_DP_IN);
}

static void BulkParts(void)
{
    int i, ok = 1;

    PMachine("a bulk OUT of 64 KB under the budget 32", 32, USB_EP_BULK, 0, 64);
    PSubmit(&X1, 0x10000, 0x10000, 0);
    CHECK(X1.Hc[1] == 2048, "the first part queued: 32 packets");
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 0x10000 && Completed == 1, "completed once, 65,536 bytes");
    CHECK(Parts == 32 && MaxSteps == 32, "32 parts of 32 packets");
    CHECK(DataGood(0x10000, 0x10000, 0, TD_DP_OUT), "the data contiguous, the toggles alternating across the parts");
    for (i = 0; i < LogN; i++) {
        if (Log[i].T & 2) {
            ok = 0;
        }
    }
    CHECK(ok, "every TD's toggle from the carry");

    PMachine("a bulk OUT of 64 KB not page aligned under the budget 32", 32, USB_EP_BULK, 0, 64);
    PSubmit(&X1, 0x10E40, 0x10000, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 0x10000 && Parts == 32 && MaxSteps <= 32,
          "32 parts within the budget");
    CHECK(DataGood(0x10E40, 0x10000, 0, TD_DP_OUT), "the data contiguous, the toggles alternating");

    PMachine("an interrupt OUT of 4,096 bytes under the budget 32", 32, USB_EP_INTERRUPT, 0, 64);
    PSubmit(&X1, 0x20000, 4096, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 4096 && Parts == 2 && MaxSteps == 32,
          "two parts of 32 packets");
    CHECK(DataGood(0x20000, 4096, 0, TD_DP_OUT), "the data contiguous, the toggles alternating");
}

static void ControlParts(ULONG Budget, int WantParts)
{
    int i, setups = 0, statuses = 0, laterT = 1;
    int firstData = -1;
    static char name[4][80];
    static int names;
    char *n = name[names++ & 3];

    sprintf(n, "a control OUT of 2,048 bytes under the budget %lu", (unsigned long)Budget);
    PMachine(n, Budget, USB_EP_CONTROL, 0, 64);
    PSubmit(&X1, 0x10000, 2048, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 2048 && Completed == 1,
          "completed once, the data's 2,048 bytes");
    CHECK(Parts == WantParts, "the parts expected");
    CHECK(MaxSteps <= (int)(Budget < 3 ? 3 : Budget), "every part within the budget");
    for (i = 0; i < LogN; i++) {
        if (Log[i].Dp == TD_DP_SETUP) {
            setups++;
            CHECK(i == 0 && Log[i].T == 2 && Log[i].Start == 0x7000 && Log[i].Len == 8, "the SETUP first, DATA0, 8 bytes");
        } else if (Log[i].Dp == TD_DP_IN) {
            statuses++;
            CHECK(i == LogN - 1 && Log[i].Len == 0 && Log[i].T == 3 && Log[i].Part == WantParts - 1,
                  "the STATUS last, DATA1, in the last part");
        } else if (firstData < 0) {
            firstData = i;
            CHECK(Log[i].T == 3, "the first data TD DATA1");
        } else if (Log[i].T & 2) {
            laterT = 0;
        }
    }
    CHECK(setups == 1 && statuses == 1, "one SETUP, one STATUS");
    CHECK(laterT, "every later data TD's toggle from the carry");
    CHECK(DataGood(0x10000, 2048, 1, TD_DP_OUT), "the data contiguous, the toggles alternating across the parts");
}

static void SecondPartError(void)
{
    OED *q;

    PMachine("a stall on the second part", 32, USB_EP_BULK, 0, 64);
    q = Q();
    PSubmit(&X1, 0x10000, 4096, 0);
    Service(q);
    DoneFrame();
    Poll();
    CHECK(X1.Busy && X1.Hc[1] == 4096 && X1.Hc[2] == 2048, "the second part queued, 2,048 bytes moved");
    StallHead(q);
    CHECK(!X1.Busy && X1.Status == USB_ERR_STALL && X1.Actual == 2048 && Completed == 1,
          "a stall, the first part's 2,048 bytes");
    CHECK(OwnCount(q) == 0, "every TD back");
}

/* UsbCancelPipe's completions are called back by the next deferred run */
static void Cancel(void)
{
    FhSetContext(FH_CTX_WORK);
    UsbCancelPipe(&P);
    Poll();
}

static void CancelAtBoundary(void)
{
    OED *q;

    PMachine("a cancel at a part boundary", 32, USB_EP_BULK, 0, 64);
    q = Q();
    PSubmit(&X1, 0x10000, 8192, 0);
    Service(q);
    DoneFrame();                    /* the first part's TDs back on the done queue; no run */
    FrameOnSleep = 1;
    Cancel();
    CHECK(!X1.Busy && X1.Status == USB_ERR_ABORTED && X1.Actual == 0 && Completed == 1,
          "one completion, aborted, length 0");
    CHECK(OwnCount(q) == 0 && (q->Ed[2] & ~0xFUL) == (q->Ed[1] & ~0xFUL), "no next part queued");

    PMachine("a deferred run during the cancel's wait, the first part retired", 32, USB_EP_BULK, 0, 64);
    q = Q();
    PSubmit(&X1, 0x10000, 8192, 0);
    Service(q);                     /* retired; the done queue written at the wait's frame */
    FrameOnSleep = 1;
    PollOnSleep = 1;
    Cancel();
    PollOnSleep = 0;
    CHECK(!QueuedInSleep, "no part queued during the wait");
    CHECK(!X1.Busy && X1.Status == USB_ERR_ABORTED && X1.Actual == 0 && Completed == 1,
          "one completion, aborted, length 0");
    CHECK(OwnCount(q) == 0, "every TD back");

    PMachine("a cancel before the first part retired", 32, USB_EP_BULK, 0, 64);
    q = Q();
    PSubmit(&X1, 0x10000, 8192, 0);
    FrameOnSleep = 1;
    Cancel();
    CHECK(!X1.Busy && X1.Status == USB_ERR_ABORTED && X1.Actual == 0 && Completed == 1,
          "one completion, aborted, length 0");
    CHECK(OwnCount(q) == 0, "every TD taken back");
    PSubmit(&X1, 0x20000, 512, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 512, "the next transfer on the pipe");
}

static void WaitsForDoneQueue(void)
{
    OED *q;

    PMachine("a part not continued before its TDs come back", 32, USB_EP_BULK, 0, 64);
    q = Q();
    PSubmit(&X1, 0x10000, 4096, 0);
    Service(q);                     /* the ED's head at its tail, the done queue not written */
    Poll();
    CHECK(X1.Busy && X1.Hc[1] == 2048 && OwnCount(q) == 1, "no next part while the first part's TD is out");
    DoneFrame();
    Poll();
    CHECK(X1.Busy && X1.Hc[1] == 4096 && X1.Hc[2] == 2048, "the next part after the write-back");

    /* a part of two TDs (8,192 bytes from 0x10E40: 4,544 to the end of the
       second page, then 3,648) whose first TD comes back at one write-back
       and whose second is retired after it and comes back at the next */
    PMachine("a part of two TDs, its TDs back at two write-backs", 128, USB_EP_BULK, 0, 64);
    q = Q();
    PSubmit(&X1, 0x10E40, 16384, 0);
    CHECK(X1.Hc[1] == 8192 && OwnCount(q) == 2, "the first part queued in two TDs");
    ServiceN(q, 1);
    DoneFrame();
    Poll();
    CHECK(X1.Busy && X1.Hc[1] == 8192 && OwnCount(q) == 1, "the first TD back, the second still out: no next part");
    ServiceN(q, 1);                 /* the ED's head at its tail; its write-back not yet made */
    Poll();
    CHECK(X1.Busy && X1.Hc[1] == 8192 && OwnCount(q) == 1, "the second TD retired but not back: no next part");
    DoneFrame();
    Poll();
    CHECK(X1.Busy && X1.Hc[1] == 16384 && X1.Hc[2] == 8192,
          "the next part after the second write-back, 8,192 bytes moved");
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 16384 && Completed == 1, "completed once, 16,384 bytes");
    CHECK(DataGood(0x10E40, 16384, 0, TD_DP_OUT), "the data contiguous, the toggles alternating");
}

static void ZlpLastPart(void)
{
    OED *q;
    ULONG *t;

    PMachine("the zero-length packet, no budget: a bulk OUT of 4,096 bytes", 0, USB_EP_BULK, 0, 64);
    q = Q();
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 4096, 0);
    CHECK(q->Used == 2 && X1.Hc[1] == 4096 && X1.Hc[3] == 1, "one data TD and the zero-length TD, queued");
    t = q->Td[q->Chain[0]];
    CHECK(!(t[0] & TD_ROUNDING), "the rounding bit not on the data TD");
    t = q->Td[q->Chain[1]];
    CHECK(t[0] == (TD_DP_OUT | TD_ROUNDING | TD_CC_NOTACC) && t[1] == 0 && t[3] == 0 &&
          t[2] == q->TdPhys[q->Dummy], "the zero-length TD: OUT, the carry's toggle, rounding, no buffer, then the dummy");
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 4096 && Completed == 1 && Parts == 1,
          "one part, completed once, 4,096 bytes");
    OneZeroTd(0x10000, 4096, 0);

    PMachine("the zero-length packet, the budget 32: an OUT of 31 packets", 32, USB_EP_BULK, 0, 64);
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 31 * 64, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 31 * 64 && Completed == 1, "completed once, the whole length");
    CHECK(Parts == 1 && MaxSteps == 32, "one part of 32 steps, the zero-length TD in it");
    OneZeroTd(0x10000, 31 * 64, 0);

    PMachine("the zero-length packet: an interrupt OUT of two packets", 0, USB_EP_INTERRUPT, 0, 8);
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 16, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 16 && Completed == 1 && Parts == 1, "one part, 16 bytes");
    OneZeroTd(0x10000, 16, 0);
}

static void ZlpOwnPart(void)
{
    OED *q;
    int k, held = 0, spare;

    PMachine("the zero-length packet, the budget 32: an OUT of 32 packets", 32, USB_EP_BULK, 0, 64);
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 2048, 0);
    CHECK(X1.Hc[1] == 2048 && X1.Hc[3] == 0, "the data queued, the zero-length TD not: no step left");
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 2048 && Completed == 1, "completed once, 2,048 bytes");
    CHECK(Parts == 2 && MaxSteps == 32, "a part of 32 packets, then a part of its own");
    OneZeroTd(0x10000, 2048, 1);

    PMachine("the zero-length packet, the budget 32: an OUT of 64 packets", 32, USB_EP_BULK, 0, 64);
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 4096, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 4096 && Completed == 1 && Parts == 3,
          "three parts, 4,096 bytes");
    OneZeroTd(0x10000, 4096, 2);

    /* every TD of the bulk ED but the dummy taken by the data, TDs of 8 KB
       from a page boundary, so the part that ends the data has none to
       spare (a direct submission longer than a client's transfer). The ED
       has OHCI_QUEUE_TDS TDs on the contract, eleven before (OHCI_MAX_TDS
       less the dummy) */
    spare = OHCI_QUEUE_TDS - 1;
    PMachine("the zero-length packet, no budget: the data in every free TD", 0, USB_EP_BULK, 0, 64);
    q = Q();
    SubmitZero = 1;
    PSubmit(&X1, 0x100000, (ULONG)spare * 0x2000, 0);
    CHECK(q->Used == spare && X1.Hc[3] == 0, "a data TD in every free TD, the zero-length TD left for a part of its own");
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == (ULONG)spare * 0x2000 && Completed == 1 && Parts == 2,
          "two parts, the whole length");
    OneZeroTd(0x100000, (ULONG)spare * 0x2000, 1);

    /* the free TDs but two held out on the done queue, as when their
       write-back has not come: so a part of two data TDs has no TD for the
       zero-length packet (record 0024) */
    PMachine("the zero-length packet, no budget: TDs held out on the done queue", 0, USB_EP_BULK, 0, 64);
    q = Q();
    for (k = 0; k < q->NTd && held < q->NTd - 3; k++) {
        if (k != q->Dummy) {
            q->Td[k][TD_OWN] = 1;
            held++;
        }
    }
    SubmitZero = 1;
    PSubmit(&X1, 0x100000, 2 * 0x2000, 0);
    CHECK(q->Used == 2 && X1.Hc[3] == 0, "two data TDs, no free TD for the zero-length TD");
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 2 * 0x2000 && Completed == 1 && Parts == 2,
          "two parts, the whole length");
    OneZeroTd(0x100000, 2 * 0x2000, 1);
}

static void ZlpNoCase(void)
{
    int last;

    PMachine("the zero-length packet asked for on a bulk IN", 0, USB_EP_BULK, 1, 64);
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 4096, 1);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 4096, "4,096 bytes");
    CHECK(ZeroTds(TD_DP_IN, &last) == 0 && LogN == 1, "one TD, none of 0 bytes");

    PMachine("the zero-length packet asked for with a short last packet", 32, USB_EP_BULK, 0, 64);
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 2047, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 2047 && Parts == 1, "one part, 2,047 bytes");
    CHECK(ZeroTds(TD_DP_OUT, &last) == 0, "no TD of 0 bytes");

    PMachine("the zero-length packet asked for on a transfer of length 0", 0, USB_EP_BULK, 0, 64);
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 0, 0);
    RunToEnd(&X1);
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 0 && Parts == 1, "one part, no data");
    CHECK(ZeroTds(TD_DP_OUT, &last) == 1 && LogN == 1, "its one TD of 0 bytes, no second");
}

static void ZlpStall(void)
{
    OED *q;

    PMachine("a stall on the zero-length TD in the last part", 0, USB_EP_BULK, 0, 64);
    q = Q();
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 128, 0);
    ServiceN(q, 1);                 /* the data TD retired */
    StallHead(q);
    CHECK(!X1.Busy && X1.Status == USB_ERR_STALL && X1.Actual == 128 && Completed == 1,
          "USB_ERR_STALL, Actual the whole length");
    CHECK(OwnCount(q) == 0, "every TD back");

    PMachine("a stall on the zero-length TD in its own part", 32, USB_EP_BULK, 0, 64);
    q = Q();
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 2048, 0);
    Service(q);
    DoneFrame();
    Poll();
    CHECK(X1.Busy && X1.Hc[3] == 1 && X1.Hc[2] == 2048 && q->Used == 1, "the part of its own queued, 2,048 bytes moved");
    StallHead(q);
    CHECK(!X1.Busy && X1.Status == USB_ERR_STALL && X1.Actual == 2048 && Completed == 1,
          "USB_ERR_STALL, Actual the whole length");
    CHECK(OwnCount(q) == 0, "every TD back");
}

static void ZlpCancel(void)
{
    OED *q;
    int last;

    PMachine("a cancel before the zero-length packet's part is queued", 32, USB_EP_BULK, 0, 64);
    q = Q();
    SubmitZero = 1;
    PSubmit(&X1, 0x10000, 2048, 0);
    Service(q);
    DoneFrame();                    /* the data's TDs back on the done queue; no run */
    FrameOnSleep = 1;
    Cancel();
    CHECK(!X1.Busy && X1.Status == USB_ERR_ABORTED && X1.Actual == 0 && Completed == 1,
          "one completion, aborted, length 0");
    CHECK(OwnCount(q) == 0 && (q->Ed[2] & ~0xFUL) == (q->Ed[1] & ~0xFUL), "the part never queued");
    CHECK(ZeroTds(TD_DP_OUT, &last) == 0, "no TD of 0 bytes serviced");
}

/* ---- The control split (design record 0055) ---------------------------- */

static ULONG CBudget;
static int DataTds, NoRound, TooBig;
static int CParts;
static int Delay;               /* runs a done queue is held back */

static void CMachine(const char *Name, ULONG Budget, USHORT Mp)
{
    CBudget = Budget;
    Machine(Name, Budget, USB_EP_CONTROL, 0, Mp, (UCHAR)(Mp == 8 ? USB_SPEED_LOW : USB_SPEED_FULL));
    FrameOnSleep = 1;
}

static int CSubmit(ULONG Phys, ULONG Len, int In)
{
    memset(&X1, 0, sizeof(X1));
    X1.Pipe = &P;
    X1.SetupPhys = 0x7000;
    X1.Phys = Phys;
    X1.Length = Len;
    X1.DirIn = (UCHAR)In;
    X1.Complete = XDone;
    Completed = 0;
    FhSetContext(FH_CTX_WORK);
    return UsbSubmit(&X1);
}

/* the buffer of a TD, by the controller's 13-bit subtraction */
static ULONG Remaining(const ULONG *t)
{
    ULONG a = (t[3] & 0xFFF) | (((t[3] ^ t[1]) & ~0xFFFUL) ? 0x1000 : 0);

    return t[1] == 0 ? 0 : a - (t[1] & 0xFFF) + 1;
}

/* One TD executed to its retirement; FALSE with the ED empty or halted. */
static BOOLEAN Step(void)
{
    OED *q = Q();
    ULONG head = q->Ed[2] & ~0xFUL;
    ULONG mp = (q->Ed[0] >> 16) & 0x7FF;
    ULONG *t;
    ULONG dp, tf, cc = CC_NOERROR;
    int tog, isData;

    if ((q->Ed[2] & ED_HALTED) || (q->Ed[0] & ED_SKIP) || head == (q->Ed[1] & ~0xFUL)) {
        return FALSE;
    }
    t = TdOf(q, head);
    if (t == NULL) {
        CHECK(0, "the head names a TD of the ED");
        return FALSE;
    }
    dp = t[0] & 0x00180000UL;
    tf = (t[0] >> 24) & 3;
    tog = (int)((tf & 2) ? (tf & 1) : ((q->Ed[2] & ED_CARRY) ? 1 : 0));
    isData = (dp != TD_DP_SETUP && t[1] != 0);
    if (isData) {
        ULONG span = t[3] - t[1] + 1;
        DataTds++;
        if (!(t[0] & TD_ROUNDING)) {
            NoRound++;
        }
        if (span > 0x2000 - (t[1] & 0xFFF)) {
            TooBig++;
        }
    }
    for (;;) {
        ULONG room = Remaining(t);
        ULONG got = 0;
        int r;
        if (dp == TD_DP_SETUP) {
            CdSetup(tog, room);
            got = room;
            r = DEV_OK;
        } else if (!isData) {
            r = CdStatus(dp == TD_DP_IN, tog, room);
        } else {
            r = CdData(dp == TD_DP_IN, tog, room, &got);
        }
        if (r != DEV_OK) {
            cc = (r == DEV_STALL) ? CC_STALL : (r == DEV_BABBLE) ? CC_DATAOVERRUN : CC_NORESPONSE;
            break;
        }
        tog ^= 1;
        if (dp == TD_DP_SETUP || !isData) {
            t[1] = 0;
            break;
        }
        CdAt(t[1], got);
        if (got == room) {
            t[1] = 0;
            break;
        }
        if ((t[1] & 0xFFF) + got > 0xFFF) {
            t[1] = (t[3] & ~0xFFFUL) | ((t[1] + got) & 0xFFF);
        } else {
            t[1] += got;
        }
        if (got < mp) {
            if (!(t[0] & TD_ROUNDING)) {
                cc = CC_DATAUNDERRUN;
            }
            break;
        }
    }
    t[0] = (t[0] & 0x00FFFFFFUL) | 0x02000000UL | ((ULONG)tog << 24) | (cc << 28);
    q->Ed[2] = (t[2] & ~0xFUL) | (tog ? ED_CARRY : 0) | (cc != CC_NOERROR ? ED_HALTED : 0);
    t[2] = DoneHead;
    DoneHead = head;
    return TRUE;
}

/* the ED emptied, the done queue returned, a deferred run; to the end */
static void CRun(void)
{
    int guard = 0;

    CParts = 0;
    while (X1.Busy && guard++ < 20000) {
        int n = 0;
        while (Step()) {
            n++;
        }
        if (n == 0) {
            break;
        }
        CParts++;
        for (n = 0; n < Delay; n++) {
            int was = DataTds;
            Poll();                 /* the TDs still out: nothing queued */
            CHECK((Q()->Ed[2] & ~0xFUL) == (Q()->Ed[1] & ~0xFUL) || (Q()->Ed[2] & ED_HALTED), "nothing queued yet");
            CHECK(was == DataTds && X1.Busy, "not ended");
        }
        DoneFrame();
        Poll();
    }
}

static int OutLeft(void)
{
    return OwnCount(Q());
}

static void Arm(ULONG Phys, ULONG Len, ULONG DevLen, int In)
{
    CdArm(P.MaxPacket, Phys, Len, DevLen, In);
    DataTds = NoRound = TooBig = 0;
    Filled = 0;
}

/* the parts section 4.2 of record 0055 gives */
static int PartsOf(ULONG Phys, ULONG Len, int In)
{
    ULONG done = 0;
    int n = 0;

    if (Len == 0) {
        return 1;
    }
    while (done < Len) {
        ULONG len = Len - done;
        ULONG room = 0x2000 - ((Phys + done) & 0xFFF);
        if (CBudget != 0 && !In && len > (CBudget - 2) * P.MaxPacket) {
            len = (CBudget - 2) * P.MaxPacket;
        }
        if (len > room) {
            len = room;
        }
        if (len < Len - done) {
            len -= len % P.MaxPacket;
        }
        done += len;
        n++;
    }
    return n;
}

/* the case whose first failure Whole has printed: one line a case */
static const char *WholeFailed;

static void Whole(ULONG Phys, ULONG Len, int In)
{
    int want;

    Arm(Phys, Len, Len, In);
    want = PartsOf(Phys, Len, In);
    CHECK(CSubmit(Phys, Len, In) == USB_OK, "submitted");
    CRun();
    Checks++;
    if (X1.Busy || X1.Status != USB_OK || X1.Actual != Len || Completed != 1 || Cd.Moved != Len || Cd.Statuses != 1 ||
        !CdGood() || NoRound != 0 || TooBig != 0 || CParts != want || DataTds != (Len == 0 ? 0 : want) ||
        Filled != (ULONG)want || OutLeft() != 0) {
        if (Case != WholeFailed) {
            WholeFailed = Case;
            printf("FAIL [%s] budget %lu mps %u phys %08lx len %lu %s: busy %d status %ld actual %lu moved %lu toggles %d "
                   "addr %d stage %d after %d rounding %d big %d parts %d of %d data %d filled %lu out %d\n",
                   Case, (unsigned long)CBudget, P.MaxPacket, (unsigned long)Phys, (unsigned long)Len, In ? "IN" : "OUT",
                   X1.Busy, (long)X1.Status, (unsigned long)X1.Actual, (unsigned long)Cd.Moved, Cd.BadToggle, Cd.BadAddr,
                   Cd.BadStage, Cd.DataAfterEnd, NoRound, TooBig, CParts, want, DataTds, (unsigned long)Filled, OutLeft());
        }
        Fails++;
        if (X1.Busy) {
            Cancel();
        }
    }
}

static const ULONG Offsets[] = { 0, 1, 2, 64, 0xFC1, 0xFFF };
static const ULONG Lengths[] = { 0, 1, 8, 63, 64, 65, 2048, 4096, 4097, 4098, 8128, 8129, 8191, 8192, 8193, 16384, 20480,
                                 65472, 65535 };
static const USHORT Mps[] = { 8, 16, 32, 64 };
static const ULONG Budgets[] = { 0, 3, 32 };

static void Lengthwise(void)
{
    int b, s, o, l, in;
    static char name[3][4][64];

    for (b = 0; b < 3; b++) {
        for (s = 0; s < 4; s++) {
            sprintf(name[b][s], "every length and offset, budget %lu, packets of %u",
                    (unsigned long)Budgets[b], Mps[s]);
            CMachine(name[b][s], Budgets[b], Mps[s]);
            for (o = 0; o < (int)(sizeof(Offsets) / sizeof(Offsets[0])); o++) {
                for (l = 0; l < (int)(sizeof(Lengths) / sizeof(Lengths[0])); l++) {
                    for (in = 0; in < 2; in++) {
                        if (b == 1 && !in && Lengths[l] > 8193 && o != 3 && Lengths[l] != 65535) {
                            continue;
                        }
                        Whole(0x100000 + Offsets[o], Lengths[l], in);
                    }
                }
            }
        }
    }
    CMachine("the parts of 65,535 bytes", 0, 64);
    CHECK(PartsOf(0x100000, 65535, 1) == 8 && PartsOf(0x100001, 65535, 1) == 15 && PartsOf(0x100002, 65535, 1) == 16 &&
          PartsOf(0x100040, 65535, 1) == 9, "8, 15, 16 and 9 at offsets 0, 1, 2 and 64");
    CMachine("the parts of 65,535 bytes, budget 3", 3, 8);
    CHECK(PartsOf(0x100000, 65535, 0) == 8192, "8,192 for an OUT of 8-byte packets under budget 3");

    CMachine("the budget not undone by the rounding", 3, 64);
    Arm(0x100000, 4096, 4096, 0);
    CHECK(CSubmit(0x100000, 4096, 0) == USB_OK && X1.Hc[1] == 64, "64 bytes in the first part of 4,096");
    Cancel();
}

/* a stage of one TD, TD for TD as it was before the split */
static void AsBefore(void)
{
    OED *q;
    ULONG *t;
    int in;

    CMachine("2,048 bytes as before the split", 0, 64);
    for (in = 0; in < 2; in++) {
        CHECK(CSubmit(0x100040, 2048, in) == USB_OK, "submitted");
        q = Q();
        CHECK(q->Used == 3 && q->DataIdx == 1, "SETUP, data, STATUS");
        t = q->Td[q->Chain[0]];
        CHECK(t[0] == (TD_DP_SETUP | TD_T_DATA0 | TD_CC_NOTACC) && t[1] == 0x7000 && t[3] == 0x7007, "the SETUP TD");
        t = q->Td[q->Chain[1]];
        CHECK(t[0] == ((in ? TD_DP_IN : TD_DP_OUT) | TD_T_DATA1 | TD_ROUNDING | TD_CC_NOTACC) && t[1] == 0x100040 &&
              t[3] == 0x100040 + 2047, "the data TD");
        t = q->Td[q->Chain[2]];
        CHECK(t[0] == ((in ? TD_DP_OUT : TD_DP_IN) | TD_T_DATA1 | TD_CC_NOTACC) && t[1] == 0 && t[3] == 0,
              "the STATUS TD");
        Cancel();
    }
}

static void Afterwards(void)
{
    CHECK(P.Cur == NULL && Completed == 1, "the pipe empty, one completion");
    CHECK(!(Q()->Ed[2] & ED_HALTED), "the ED not halted");
    CHECK(OutLeft() == 0, "every TD back");
    P.Halted = 0;
    Whole(0x300000, 18, 1);
}

/* 65,535 bytes at offset 64: the ends of its nine parts */
static ULONG EndOf(int k)
{
    return (k >= 8) ? 65535 : 8128 + 8192UL * k;
}

static void Shorts(void)
{
    int k, j, late;

    for (late = 0; late < 2; late++) {
        CMachine(late ? "a short packet in each part, its done queue late" : "a short packet in each part", 0, 64);
        Delay = late ? 2 : 0;
        for (k = 0; k < 9; k++) {
            ULONG from = (k == 0) ? 0 : EndOf(k - 1);
            ULONG lens[4];
            lens[0] = from;
            lens[1] = from + 1;
            lens[2] = from + 63;
            lens[3] = EndOf(k) - 1;
            for (j = 0; j < 4; j++) {
                Arm(0x100040, 65535, lens[j], 1);
                CHECK(CSubmit(0x100040, 65535, 1) == USB_OK, "submitted");
                CRun();
                CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == lens[j], "USB_OK, Actual what the device sent");
                CHECK(CdGood() && Cd.Statuses == 1, "one STATUS after it, no data packet more, no SETUP more");
                CHECK(CParts == ((k == 8) ? 9 : k + 2), "STATUS a part of its own, or in the last part");
                CHECK(NoRound == 0, "rounding on each data TD");
                if (X1.Busy) {
                    Cancel();
                }
                Delay = 0;
                Afterwards();
                Delay = late ? 2 : 0;
            }
        }
        Delay = 0;
    }
    /* the short packet ends at the first page's last byte, its TD of two pages */
    CMachine("a short packet that ends at a page's end", 0, 64);
    Arm(0x100FFF - 10 + 1, 5000, 10, 1);
    CHECK(CSubmit(0x100FFF - 10 + 1, 5000, 1) == USB_OK, "submitted");
    CRun();
    CHECK(!X1.Busy && X1.Status == USB_OK && X1.Actual == 10 && CdGood() && Cd.Statuses == 1, "10 bytes, STATUS");
}

static void Failures(void)
{
    static const int how[3] = { DEV_STALL, DEV_ERROR, DEV_BABBLE };
    static const int want[3] = { USB_ERR_STALL, USB_ERR_IO, USB_ERR_BABBLE };
    int k, h, in;

    CMachine("a failure in each part", 0, 64);
    for (k = 0; k < 9; k++) {
        for (h = 0; h < 3; h++) {
            for (in = 0; in < 2; in++) {
                ULONG from = (k == 0) ? 0 : EndOf(k - 1);
                int skip = (k == 8) ? 0 : 2;    /* the last part is one packet */
                Arm(0x100040, 65535, 65535, in);
                Cd.FailAt = (long)(from / 64) + skip;
                Cd.FailHow = how[h];
                CHECK(CSubmit(0x100040, 65535, in) == USB_OK, "submitted");
                CRun();
                CHECK(!X1.Busy && X1.Status == want[h], "its status");
                CHECK(X1.Actual == from + 64UL * skip, "Actual the parts before it and what it moved");
                CHECK(Cd.Statuses == 0 && Cd.Setups == 1, "no STATUS, one SETUP");
                if (X1.Busy) {
                    Cancel();
                }
                DoneFrame();
                Poll();
                Afterwards();
            }
        }
    }
    CMachine("STATUS failing", 0, 64);
    for (h = 0; h < 2; h++) {
        for (k = 0; k < 2; k++) {
            Arm(0x100040, 65535, k ? 100 : 65535, 1);
            Cd.FailStatus = how[h];
            CHECK(CSubmit(0x100040, 65535, 1) == USB_OK, "submitted");
            CRun();
            CHECK(!X1.Busy && X1.Status == want[h] && Cd.Statuses == 1, "its status, STATUS once");
            CHECK(X1.Actual == (k ? 100UL : 65535UL), "Actual the data moved");
            if (X1.Busy) {
                Cancel();
            }
            Afterwards();
        }
    }
}

/* part At reached; Point 0 before its TDs run, 1 after one of them, 2 after
   all with the done queue not back, 3 with it back and no run; a deferred
   run during the cancel's wait when Poll is set */
static void Cancels(void)
{
    int at, point, poll, sh;

    for (sh = 0; sh < 2; sh++) {
        for (at = 0; at < (sh ? 3 : 9); at++) {
            for (point = 0; point < 4; point++) {
                for (poll = 0; poll < 2; poll++) {
                    int k, queued, ends;
                    ULONG filled;
                    CMachine("a cancel at each point", 0, 64);
                    Arm(0x100040, 65535, sh ? 8128 + 5 : 65535, 1);
                    CHECK(CSubmit(0x100040, 65535, 1) == USB_OK, "submitted");
                    for (k = 0; k < at; k++) {
                        while (Step()) {
                        }
                        DoneFrame();
                        Poll();
                    }
                    CHECK(X1.Busy, "still on its way");
                    if (point == 1) {
                        Step();
                    } else if (point >= 2) {
                        while (Step()) {
                        }
                        if (point == 3) {
                            DoneFrame();
                        }
                    }
                    queued = DataTds;
                    filled = Filled;
                    /* a part of one TD is all retired after one */
                    ends = (Cd.Statuses == 1);
                    PollOnSleep = poll;
                    FhSetContext(FH_CTX_WORK);
                    UsbCancelPipe(&P);
                    PollOnSleep = 0;
                    CHECK(Filled == filled, "no part queued in the cancel's wait");
                    Poll();
                    CHECK(!X1.Busy && Completed == 1, "ended once");
                    /* a run in the wait may collect it, as CheckEd in the
                       cancel may; not collected, it is aborted */
                    CHECK((X1.Status == USB_ERR_ABORTED && X1.Actual == 0) ||
                          (ends && X1.Status == USB_OK && X1.Actual == (sh ? 8128UL + 5 : 65535UL)),
                          "aborted, or ended before it");
                    while (Step()) {
                    }
                    CHECK(DataTds == queued && Cd.Statuses == ends, "no part queued by or after the cancel");
                    DoneFrame();
                    Poll();
                    Afterwards();
                }
            }
        }
    }
}

static void Fatal(void)
{
    static char name[4][64];
    int at;

    for (at = 0; at < 4; at++) {
        int k;
        sprintf(name[at], "a fatal error after %d parts", at);
        CMachine(name[at], 0, 64);
        Arm(0x100040, 65535, 65535, 1);
        CHECK(CSubmit(0x100040, 65535, 1) == USB_OK, "submitted");
        for (k = 0; k < at; k++) {
            while (Step()) {
            }
            DoneFrame();
            Poll();
        }
        R.Status |= INT_UE;
        Poll();
        CHECK(Hc->Failed && !X1.Busy && X1.Status == USB_ERR_IO && Completed == 1, "failed, the transfer ended once");
    }
}

int main(void)
{
    Setting();
    NoBudget();
    InNotSplit();
    BulkParts();
    ControlParts(32, 2);
    ControlParts(9, 5);
    ControlParts(3, 32);
    ControlParts(1, 32);
    SecondPartError();
    CancelAtBoundary();
    WaitsForDoneQueue();
    ZlpLastPart();
    ZlpOwnPart();
    ZlpNoCase();
    ZlpStall();
    ZlpCancel();
    Lengthwise();
    AsBefore();
    Shorts();
    Failures();
    Cancels();
    Fatal();
    if (Live) {
        NoViolation();
    }
    UsbLogTap = NULL;
    if (Fails == 0) {
        printf("test_ohci_ctparts: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ohci_ctparts: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
