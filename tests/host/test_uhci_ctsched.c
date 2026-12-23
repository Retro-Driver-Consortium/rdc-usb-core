/*
 * test_uhci_ctsched.c - the UHCI core's schedule and its zero-length
 * packet on the fake host of the contract (src/uhci/hcuhci.c built with
 * RDCU_ON_CONTRACT, through its table RdcuCoreUhci and the front): the
 * static tree of interrupt QHs and each interrupt endpoint's QH reached in
 * the frames of its polling period (design record 0021), isochronous TDs
 * linked in front of a leaf, the periodic budget (design record 0022), the
 * controller's execution of control, bulk, interrupt and isochronous
 * transfers (roadmap task 3.3), the zero-length packet (design record
 * 0045) and the figures of roadmap task 6.3. These are the cases of the
 * interim seam's suites test_sched_uhci.c and test_zlp_uhci.c that
 * test_uhci_ct.c does not cover (design record 0056, section 13.4;
 * release 2's task 2.3-2); docs/testing/seam-cases-uhci.md lists the old
 * cases and where each is now.
 *
 * As test_x98_uhci.c does, it includes test_uhci_ct.c for its register
 * model, its runner and its helpers, and runs only the cases below; a
 * device is enumerated on port 1 through that model, then this suite's own
 * controller takes over (the fake's wait hook and the test's frames).
 *
 * The walker is written from UHCI 1.1, chapter 3: a frame list entry and a
 * link pointer hold the address in bits 31:4, Q (bit 1) for a queue head,
 * T (bit 0) for the end; a QH's horizontal link and a TD's link are their
 * first dword (sections 3.1, 3.2.1 and 3.3.1). The fake's device
 * addresses are not the processor's, so the walker and the controller
 * find each address in the core's own lists (its tree, skeleton, queue
 * heads and TDs) and in the test's buffer, as a controller reads memory
 * by its address. For each of the 1,024 frames the walker follows the
 * links to the end and notes every QH reached.
 *
 * The controller: a frame at a time while Run/Stop is set, the controller
 * not halted and FLBASEADD the core's frame list: isochronous TDs executed
 * once, each QH's element TD executed and the queue advanced by the TD's
 * link on success (the next TD in the same frame with Vf set), left where
 * it is on a NAK, an error or a short packet with SPD; four transactions a
 * frame, so that transfers span frames (UHCI 1.1, sections 3.2 to 3.4).
 * Behind it a full-speed device at address 1 that answers SETUP, IN and
 * OUT, NAKs and stalls on request, and counts every packet whose data
 * toggle it did not expect, taking an OUT with the wrong toggle as a
 * repeat whose data it drops (USB 2.0, section 8.6.4); its IN packets are
 * as long as its data and its maximum packet size, and one longer than the
 * TD's MaxLen is babble. Each frame is a millisecond of the fake's clock
 * and is followed by the deferred run (RdcuCtlDeferred); a wait of the
 * core's runs the frames of its length.
 *
 * The figures, one "size uhci KEY VALUE" line each (scripts/sizes.py):
 * state, sizeof(UHC); mem-start, the bytes of plain memory the core asks
 * of the host (RdcuSvcMemAlloc) at the create and the start;
 * dma-start, the DMA memory the start asks of the pool, each request at
 * its pool class (src/common/dmapool.c: 32 bytes doubled until it fits);
 * mem-pipe-T and dma-pipe-T the same for opening a control, bulk,
 * interrupt or isochronous pipe (T control, bulk, interrupt, isoch; max
 * packet 64, 64, 64 and 1,023). The counts are the core's own calls,
 * which this suite leads through counting functions of its own; the shared
 * layer's are not counted.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

/* the core's allocations counted, for the figures of roadmap task 6.3:
   both names lead to this suite's functions in this unit alone */
#define RdcuSvcMemAlloc SchedMemAlloc
#define HsDmaAlloc SchedDmaAlloc

#undef main
#define main uhci_ctsched_unused_main
#include "test_uhci_ct.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

#undef RdcuSvcMemAlloc
#undef HsDmaAlloc

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-uhci-seam-mutations.py);
   test_uhci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

void *RdcuSvcMemAlloc(RDCU_SIZE size);
void *HsDmaAlloc(USB_HC *Hc, ULONG Size, ULONG *Phys);

static ULONG MemBytes, DmaBytes;

/* Any context the service allows */
void *SchedMemAlloc(RDCU_SIZE size)
{
    MemBytes += (ULONG)size;
    return RdcuSvcMemAlloc(size);
}

/* Any context the pool allows; each request at its class */
void *SchedDmaAlloc(USB_HC *H, ULONG Size, ULONG *Phys)
{
    ULONG c = 32;

    while (c < Size) {
        c <<= 1;
    }
    DmaBytes += c;
    return HsDmaAlloc(H, Size, Phys);
}

/* ---- Memory by its device address -------------------------------------- */

#define BUF_PHYS    0x40000000UL
static UCHAR Mem[65536];

/* the processor's address of a device address the core gave the
   controller, or NULL */
static ULONG *Map(ULONG Phys)
{
    UHC *u = UHCP(Hc);
    ULONG i;
    int k;
    UQH *q;
    UISO *iso;

    if (Phys >= BUF_PHYS && Phys < BUF_PHYS + sizeof(Mem)) {
        return (ULONG *)(void *)(Mem + (Phys - BUF_PHYS));
    }
    if (u == NULL) {
        return NULL;
    }
    for (i = 0; i < USB_SCHED_NODES; i++) {
        if (u->TreePhys[i] == Phys) {
            return u->Tree[i];
        }
    }
    for (k = 1; k <= UHCI_ASYNC_QHS; k++) {
        if (u->Skel[k].QhPhys == Phys) {
            return u->Skel[k].Qh;
        }
    }
    for (k = 0; k <= UHCI_ASYNC_QHS; k++) {
        for (q = u->Skel[k].Next; q != NULL; q = q->Next) {
            if (q->QhPhys == Phys) {
                return q->Qh;
            }
            for (i = 0; i < q->NTd; i++) {
                if (q->TdPhys[i] == Phys) {
                    return q->Td[i];
                }
            }
        }
    }
    for (iso = u->IsoList; iso != NULL; iso = iso->Next) {
        for (i = 0; i < UISO_TDS; i++) {
            if (iso->TdPhys[i] == Phys) {
                return iso->Td[i];
            }
        }
    }
    return NULL;
}

static UCHAR *Bytes(ULONG Phys)
{
    if (Phys >= BUF_PHYS && Phys < BUF_PHYS + sizeof(Mem)) {
        return Mem + (Phys - BUF_PHYS);
    }
    return NULL;
}

/* ---- The walker -------------------------------------------------------- */

#define MAX_STEPS   200

/* the QHs reached in frame F, in order; -1 for a loop, no end, or an
   address the core did not give */
static int Walk(ULONG F, ULONG *Qh, int Max)
{
    ULONG link = UHCP(Hc)->Frames[F & 1023];
    int n = 0;
    int steps = 0;

    while (!(link & LINK_T)) {
        ULONG *p = Map(link & ~0xFUL);
        if (++steps > MAX_STEPS || p == NULL) {
            return -1;
        }
        if (link & LINK_QH) {
            if (n < Max) {
                Qh[n] = link & ~0xFUL;
            }
            n++;
        }
        link = p[0];
    }
    return n;
}

static BOOLEAN Reached(ULONG F, ULONG Phys)
{
    ULONG qh[MAX_STEPS];
    int n = Walk(F, qh, MAX_STEPS);
    int i;

    for (i = 0; i < n; i++) {
        if (qh[i] == Phys) {
            return TRUE;
        }
    }
    return FALSE;
}

/* every frame reaches the control skeleton once, then the bulk skeleton
   once, the interrupt part before them */
static void CheckWhole(void)
{
    UHC *u = UHCP(Hc);
    ULONG qh[MAX_STEPS];
    ULONG f;
    BOOLEAN ok = TRUE;

    for (f = 0; f < 1024; f++) {
        int n = Walk(f, qh, MAX_STEPS);
        int i, ctl = 0, bulk = 0, ictl = -1, ibulk = -1;
        if (n < 2 || n > MAX_STEPS) {
            ok = FALSE;
            continue;
        }
        for (i = 0; i < n; i++) {
            if (qh[i] == u->Skel[1].QhPhys) {
                ctl++;
                ictl = i;
            }
            if (qh[i] == u->Skel[2].QhPhys) {
                bulk++;
                ibulk = i;
            }
        }
        if (ctl != 1 || bulk != 1 || ibulk < ictl) {
            ok = FALSE;
        }
    }
    CHECK(ok, "every frame reaches the control skeleton once, then the bulk skeleton once, with no loop");
}

/* the frames an endpoint is reached in: 1,024 / P of them, P apart;
   answers its phase, or -1 */
static int CheckPeriod(const char *What, ULONG Phys, ULONG P)
{
    ULONG f;
    ULONG n = 0;
    ULONG first = 0;
    BOOLEAN bad = FALSE;
    char what[120];

    for (f = 0; f < 1024; f++) {
        if (Reached(f, Phys)) {
            if (n == 0) {
                first = f;
            } else if ((f - first) % P != 0) {
                bad = TRUE;
            }
            n++;
        }
    }
    sprintf(what, "%s: reached in %lu frames, %lu apart (got %lu)", What,
            (unsigned long)(1024 / P), (unsigned long)P, (unsigned long)n);
    CHECK(!bad && n == 1024 / P, what);
    return (!bad && n == 1024 / P) ? (int)first : -1;
}

/* ---- Devices and pipes ------------------------------------------------- */

static USB_DEV *Dev;

/* the log's lines, counted */
static char Lines[64][160];
static int NLines;

static void Tap(const char *Line)
{
    if (NLines < 64) {
        strncpy(Lines[NLines], Line, sizeof(Lines[0]) - 1);
        Lines[NLines][sizeof(Lines[0]) - 1] = 0;
        NLines++;
    }
}

static int Count(const char *Text)
{
    int i, n = 0;

    for (i = 0; i < NLines; i++) {
        if (strstr(Lines[i], Text) != NULL) {
            n++;
        }
    }
    return n;
}

static void SchedHook(RDCU_HOST *h, void *c);

/* started, a full-speed device enumerated at address 1 on port 1; from
   here this suite's controller runs the schedule */
static int Up(const char *Name)
{
    Fresh(Name);
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && Hc->Running, "started");
    Dev = Attach();
    CHECK(Dev != NULL && Dev->Ready && Dev->Address == 1 && Dev->Speed == USB_SPEED_FULL,
          "a full-speed device at address 1");
    U.FrameFreeze = 1;
    Host.WaitHook = SchedHook;
    UsbLogTap = Tap;
    NLines = 0;
    Case = Name;
    return Dev != NULL && Dev->Ready;
}

static void Down(void)
{
    UsbLogTap = NULL;
    Host.WaitHook = Hook;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block and page back");
    NoViolation();
}

/* an endpoint descriptor */
static void EpDesc(UCHAR *E, UCHAR Addr, UCHAR Type, USHORT Mps, UCHAR Interval)
{
    E[0] = 7;
    E[1] = 5;
    E[2] = Addr;
    E[3] = Type;
    E[4] = (UCHAR)Mps;
    E[5] = (UCHAR)(Mps >> 8);
    E[6] = Interval;
}

static int TryOpen(USB_PIPE *P, UCHAR Type, UCHAR Ep, UCHAR In, UCHAR Interval, USHORT Mps)
{
    UCHAR e[7];

    EpDesc(e, (UCHAR)(Ep | (In ? 0x80 : 0)), Type, Mps, Interval);
    return UsbOpenPipe(Dev, P, e);
}

/* an open the case expects refused: one that is not is closed again, so
   that the case goes on */
static int Refused(USB_PIPE *P, UCHAR Type, UCHAR Ep, UCHAR In, UCHAR Interval, USHORT Mps)
{
    int r = TryOpen(P, Type, Ep, In, Interval, Mps);

    if (r == USB_OK) {
        UsbClosePipe(P);
    }
    return r;
}

static void Open(USB_PIPE *P, UCHAR Type, UCHAR Ep, UCHAR In, UCHAR Interval, USHORT Mps)
{
    CHECK(TryOpen(P, Type, Ep, In, Interval, Mps) == USB_OK && P->HcPriv != NULL, "an endpoint opened");
}

static ULONG PhysOf(USB_PIPE *P)
{
    return ((UQH *)P->HcPriv)->QhPhys;
}

static ULONG LoadSum(void)
{
    ULONG s, sum = 0;

    for (s = 0; s < USB_SCHED_FRAMES; s++) {
        sum += UHCP(Hc)->Load[s];
    }
    return sum;
}

/* ---- The tree (record 0021) -------------------------------------------- */

static const UCHAR In[] =      { 1, 2, 3, 4, 7, 8, 10, 16, 31, 32, 33, 255, 0 };
static const ULONG Frames[] =  { 1, 2, 2, 4, 4, 8,  8, 16, 16, 32, 32,  32, 1 };
#define NIN     (sizeof(In) / sizeof(In[0]))

static void Intervals(void)
{
    static USB_PIPE p[NIN];
    ULONG i, f;
    char what[80];
    BOOLEAN once = TRUE;

    if (!Up("intervals, full and low speed")) {
        Down();
        return;
    }
    CheckWhole();
    for (i = 0; i < NIN; i++) {
        Dev->Speed = (UCHAR)((i & 1) ? USB_SPEED_LOW : USB_SPEED_FULL);
        Open(&p[i], USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, In[i], 8);
    }
    Dev->Speed = USB_SPEED_FULL;
    CheckWhole();
    for (i = 0; i < NIN; i++) {
        sprintf(what, "bInterval %u", In[i]);
        CheckPeriod(what, PhysOf(&p[i]), Frames[i]);
    }
    for (f = 0; f < 1024; f++) {
        if (!Reached(f, ((UQH *)Dev->Ep0.HcPriv)->QhPhys)) {
            once = FALSE;
        }
    }
    CHECK(once, "endpoint 0 reached in every frame");

    /* closes in another order, a cancel and a reset, walked after each */
    Case = "closes, a cancel and a reset";
    UsbCancelPipe(&p[5]);
    CheckWhole();
    CheckPeriod("after a cancel", PhysOf(&p[5]), Frames[5]);
    CHECK(Hc->Ops->PipeReset(&p[9]) == USB_OK, "a reset");
    CheckWhole();
    CheckPeriod("after a reset", PhysOf(&p[9]), Frames[9]);
    for (i = 0; i < NIN; i += 2) {
        ULONG phys = PhysOf(&p[i]);
        BOOLEAN gone = TRUE;
        ULONG j;
        UsbClosePipe(&p[i]);
        CheckWhole();
        for (f = 0; f < 1024; f++) {
            if (Reached(f, phys)) {
                gone = FALSE;
            }
        }
        CHECK(gone && p[i].HcPriv == NULL, "a closed endpoint reached in no frame");
        for (j = 1; j < NIN; j += 2) {
            sprintf(what, "bInterval %u, after a close", In[j]);
            CheckPeriod(what, PhysOf(&p[j]), Frames[j]);
        }
    }
    for (i = NIN - 2; i < NIN; i -= 2) {
        UsbClosePipe(&p[i]);
        CheckWhole();
    }
    CHECK(LoadSum() == 0, "the load table empty after the last close");
    Down();
}

static void Spread(void)
{
    static USB_PIPE p[8];
    int phase[8];
    ULONG i, j;
    BOOLEAN distinct = TRUE;

    if (!Up("eight endpoints of 8 ms")) {
        Down();
        return;
    }
    for (i = 0; i < 8; i++) {
        Open(&p[i], USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 10, 8);
    }
    for (i = 0; i < 8; i++) {
        phase[i] = CheckPeriod("bInterval 10", PhysOf(&p[i]), 8);
        for (j = 0; j < i; j++) {
            if (phase[i] < 0 || phase[i] == phase[j]) {
                distinct = FALSE;
            }
        }
    }
    CHECK(distinct, "eight different phases");
    for (i = 0; i < 8; i++) {
        UsbClosePipe(&p[i]);
    }
    CheckWhole();
    Down();
}

static void Done2(USB_XFER *x);

/* isochronous TDs linked in front of a leaf: the same QHs reached behind
   them, the tree whole, the interrupt endpoint's period kept; unlinked at
   the cancel */
static void Iso(void)
{
    static USB_PIPE p, s;
    static USB_XFER x;
    static USB_ISO_PACKET pk[4];
    UHC *u;
    ULONG qh[MAX_STEPS];
    int before[1024];
    ULONG f, linked = 0;
    BOOLEAN same = TRUE, td = TRUE;
    int i;

    if (!Up("isochronous TDs in front of a leaf")) {
        Down();
        return;
    }
    u = UHCP(Hc);
    Open(&p, USB_EP_INTERRUPT, 1, 1, 4, 8);
    for (f = 0; f < 1024; f++) {
        before[f] = Walk(f, qh, MAX_STEPS);
    }
    Open(&s, USB_EP_ISOCH, 2, 1, 1, 64);
    memset(&x, 0, sizeof(x));
    x.Pipe = &s;
    x.Buf = Mem;
    x.Phys = BUF_PHYS;
    x.Length = 4 * 64;
    x.DirIn = 1;
    x.Complete = Done2;
    for (i = 0; i < 4; i++) {
        pk[i].Offset = (ULONG)i * 64;
        pk[i].Length = 64;
    }
    x.Iso = pk;
    x.IsoCount = 4;
    CHECK(UsbSubmit(&x) == USB_OK, "four packets submitted");
    for (f = 0; f < 1024; f++) {
        if (u->IsoFirst[f] != NULL) {
            linked++;
            if (u->Frames[f] & LINK_QH) {
                td = FALSE;
            }
            if (Walk(f, qh, MAX_STEPS) != before[f]) {
                same = FALSE;
            }
            if (Walk(f + 1024, qh, MAX_STEPS) != before[f]) {
                same = FALSE;
            }
        }
    }
    CHECK(linked == 4 && td, "four frame list entries point at a TD");
    CHECK(same, "the same QHs reached behind them, at frame f + 1,024 too");
    CheckWhole();
    CheckPeriod("bInterval 4 behind the TDs", PhysOf(&p), 4);
    UsbCancelPipe(&s);
    CHECK(IsoOff(u), "unlinked at the cancel");
    CheckWhole();
    CheckPeriod("bInterval 4", PhysOf(&p), 4);
    UsbClosePipe(&s);
    UsbClosePipe(&p);
    Down();
}

/* ---- The periodic budget (record 0022) --------------------------------- */

/*
 * Full-speed interrupt endpoints of 64 bytes polled every frame: 9,107 +
 * 600 * 83.54 = 59,231 ns each by USB 2.0, section 5.11.3, with the core's
 * host delay of 1,000 ns 60,231; fourteen fit in 90% of the frame
 * (843,234 ns), the fifteenth (903,465) is refused with USB_ERR_NOBW and
 * one log line, nothing moved; a hub's status endpoint is placed over the
 * budget; a close gives its time back. A full-speed isochronous IN of
 * 1,023 bytes, 805,159 + 1,000 ns, charged in every frame: a second
 * refused, one interrupt endpoint of 64 bytes beside it admitted and a
 * second refused.
 */
static void Budget(void)
{
    static USB_PIPE p[16];
    static USB_PIPE iso[2];
    ULONG copy[USB_SCHED_FRAMES];
    UCHAR node[14];
    ULONG i;
    int r;

    if (!Up("the frame's budget")) {
        Down();
        return;
    }
    for (i = 0; i < 14; i++) {
        r = TryOpen(&p[i], USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 1, 64);
        CHECK(r == USB_OK, "a 64-byte interrupt endpoint of 1 ms admitted");
        node[i] = (UCHAR)((r == USB_OK) ? ((UQH *)p[i].HcPriv)->Node : 0xFF);
    }
    CHECK(UHCP(Hc)->Load[0] == 14 * 60231UL && UHCP(Hc)->Load[31] == 14 * 60231UL,
          "every frame slot charged 14 * 60,231 ns");
    memcpy(copy, UHCP(Hc)->Load, sizeof(copy));
    NLines = 0;
    r = Refused(&p[14], USB_EP_INTERRUPT, 15, 1, 1, 64);
    CHECK(r == USB_ERR_NOBW && p[14].HcPriv == NULL, "the fifteenth refused, USB_ERR_NOBW, no head");
    CHECK(Count("endpoint 8f: no periodic bandwidth; refused") == 1 && NLines == 1, "one line logged");
    CHECK(memcmp(copy, UHCP(Hc)->Load, sizeof(copy)) == 0, "nothing charged");
    for (i = 0; i < 14; i++) {
        CHECK(p[i].HcPriv != NULL && ((UQH *)p[i].HcPriv)->Node == node[i], "nothing moved");
    }
    CheckWhole();
    /* a 64-byte endpoint of 32 ms is refused as well: every frame is full */
    CHECK(Refused(&p[14], USB_EP_INTERRUPT, 15, 1, 32, 64) == USB_ERR_NOBW, "at 32 ms too");
    /* a smaller one still fits: 56,766 ns left, an 8-byte one takes 16,540 */
    CHECK(TryOpen(&p[14], USB_EP_INTERRUPT, 15, 1, 1, 8) == USB_OK, "an 8-byte endpoint fits in what is left");
    UsbClosePipe(&p[14]);

    Case = "a hub's status endpoint";
    Dev->IsHub = 1;
    NLines = 0;
    r = TryOpen(&p[15], USB_EP_INTERRUPT, 1, 1, 1, 64);
    CHECK(r == USB_OK && p[15].HcPriv != NULL, "placed over the budget");
    CHECK(Count("a hub's status endpoint, placed over the budget") == 1, "with one line logged");
    CHECK(UHCP(Hc)->Load[0] == 15 * 60231UL, "and charged");
    if (p[15].HcPriv != NULL) {
        CheckPeriod("the hub's status endpoint", ((UQH *)p[15].HcPriv)->QhPhys, 1);
    }
    Dev->IsHub = 0;
    CHECK(Refused(&p[14], USB_EP_INTERRUPT, 15, 1, 1, 8) == USB_ERR_NOBW,
          "the 8-byte endpoint that fitted before now refused: the overcommit goes no further");
    UsbClosePipe(&p[15]);

    Case = "a close gives the time back";
    UsbClosePipe(&p[3]);
    r = TryOpen(&p[14], USB_EP_INTERRUPT, 15, 1, 1, 64);
    CHECK(r == USB_OK, "the refused endpoint admitted after a close");
    for (i = 0; i < 15; i++) {
        if (i != 3) {
            UsbClosePipe(&p[i]);
        }
    }
    CHECK(LoadSum() == 0, "the load table empty after the last close");
    CheckWhole();

    Case = "isochronous endpoints charged in every frame";
    r = TryOpen(&iso[0], USB_EP_ISOCH, 1, 1, 1, 1023);
    CHECK(r == USB_OK, "a 1,023-byte isochronous IN admitted");
    CHECK(UHCP(Hc)->Load[0] == 806159UL && UHCP(Hc)->Load[17] == 806159UL, "805,159 + 1,000 ns in every slot");
    NLines = 0;
    r = Refused(&iso[1], USB_EP_ISOCH, 2, 0, 1, 1023);
    CHECK(r == USB_ERR_NOBW && iso[1].HcPriv == NULL, "a second refused");
    CHECK(Count("endpoint 02: no periodic bandwidth; refused") == 1, "one line logged");
    CHECK(TryOpen(&p[0], USB_EP_INTERRUPT, 3, 1, 1, 64) == USB_OK, "a 64-byte interrupt endpoint beside it: 866,390 ns");
    CHECK(Refused(&p[1], USB_EP_INTERRUPT, 4, 1, 1, 64) == USB_ERR_NOBW, "a second refused: 926,621 ns");
    UsbClosePipe(&p[0]);
    UsbClosePipe(&iso[0]);
    CHECK(LoadSum() == 0, "the isochronous charge given back");
    r = TryOpen(&iso[1], USB_EP_ISOCH, 2, 0, 1, 1023);
    CHECK(r == USB_OK, "the refused one admitted after the close");
    UsbClosePipe(&iso[1]);
    CHECK(LoadSum() == 0, "the load table empty");
    Down();
}

/* ---- The controller's execution of the schedule (roadmap task 3.3) ----- */

/* the transactions the model fits in one frame: few, so that a transfer of
   several packets spans frames and a cancel can come part-way */
static int FrameTxns = 4;

#define R_DONE      0
#define R_SHORT     1       /* a short IN with SPD set: the queue not advanced */
#define R_NAK       2
#define R_ERR       3

#define DEV_ADDR    1

/* the device: one function at address 1, full speed, endpoint 0 (max
   packet 8), 1 bulk IN, 2 bulk OUT, 3 interrupt IN, 4 isochronous IN, 5
   isochronous OUT; it keeps the data toggle of each endpoint and direction
   as a device does (USB 2.0, section 8.6) and counts every packet whose
   toggle it did not expect; an OUT with the wrong toggle is a repeat to it,
   ACKed and its data discarded, the toggle not advanced (section 8.6.4).
   An IN packet is as long as the device has data for, at most the
   endpoint's maximum packet size (DevMps), never cut to the TD's MaxLen;
   the controller model handles a longer one as babble (Exec). Endpoint 0
   stalls a request it does not support until the next SETUP (USB 1.1,
   section 8.5.2, protocol stall) */
static const ULONG DevMps[6] = { 8, 64, 64, 8, 192, 192 };
static const UCHAR Desc[18] = { 18, 1, 0x10, 0x01, 0, 0, 0, 8, 0x34, 0x12, 0x78, 0x56, 0, 1, 1, 2, 0, 1 };
static UCHAR SetupSeen[8];
static ULONG Ep0Left, Ep0Pos, Ep0Status;
static int Ep0Phase;            /* 1 data stage, 2 status stage */
static int Ep0In, Ep0Stall;
static UCHAR Tog[16][2];
static ULONG BadToggles, Stray, Txns, Babbles;
static ULONG BulkInLeft, BulkStall;
static UCHAR BulkInNext;
static UCHAR Sink[4096];
static ULONG SinkLen;
static ULONG Reports, IntNaks, IntPolls, IntSpacing;
static ULONG IntLastFrame;
static UCHAR ReportNext;
static ULONG IsoInLen[4];
static ULONG IsoInK, IsoInBadFrame, IsoInLastFrame;
static ULONG IsoOutGot[8];
static ULONG IsoOutN;
static UCHAR IsoNext;
static ULONG FrameCount;        /* frames run, as the device counts them */

static void Toggle(UCHAR Ep, int Dir, int D)
{
    if (D != Tog[Ep][Dir]) {
        BadToggles++;
    }
    Tog[Ep][Dir] ^= 1;
}

/* an OUT data packet: FALSE for a repeat, whose data the device drops */
static BOOLEAN ToggleOut(UCHAR Ep, int D)
{
    if (D != Tog[Ep][0]) {
        BadToggles++;
        return FALSE;
    }
    Tog[Ep][0] ^= 1;
    return TRUE;
}

static int Device(UCHAR Pid, UCHAR Addr, UCHAR Ep, int D, UCHAR *Buf, ULONG Max, ULONG *Len)
{
    int in = (Pid == PID_IN);
    ULONG n;

    *Len = 0;
    if (Addr != DEV_ADDR) {
        Stray++;
        return R_NAK;
    }
    Txns++;
    switch (Ep) {
    case 0:
        if (Pid == PID_SETUP) {
            /* SETUP is always DATA0 and makes the next data packet of
               either direction DATA1 (USB 2.0, section 8.5.3) */
            memcpy(SetupSeen, Buf, 8);
            if (D != 0 || Max != 8) {
                BadToggles++;
            }
            Tog[0][0] = Tog[0][1] = 1;
            Ep0In = (SetupSeen[0] & 0x80) != 0;
            Ep0Left = SetupSeen[6] | ((ULONG)SetupSeen[7] << 8);
            if (Ep0In && SetupSeen[1] == 6 && Ep0Left > sizeof(Desc)) {
                Ep0Left = sizeof(Desc);
            }
            Ep0Pos = 0;
            Ep0Phase = Ep0Left ? 1 : 2;
            Ep0Stall = (SetupSeen[1] == 0xFF);
            *Len = 8;
            return R_DONE;
        }
        if (Ep0Stall) {
            return R_ERR;
        }
        if (Ep0Phase == 1 && in == Ep0In) {
            if (!in) {
                *Len = Max;
                if (ToggleOut(0, D)) {
                    Ep0Left -= (Max < Ep0Left) ? Max : Ep0Left;
                }
                return R_DONE;
            }
            Toggle(0, in, D);
            n = (DevMps[0] < Ep0Left) ? DevMps[0] : Ep0Left;
            memcpy(Buf, Desc + Ep0Pos, n);
            Ep0Pos += n;
            Ep0Left -= n;
            *Len = n;
            return R_DONE;
        }
        /* the status stage: the other direction, or IN with no data
           stage, always DATA1 and of no data (section 8.5.3) */
        if (D != 1 || Max != 0 || (Ep0Phase == 1 && in == Ep0In) || (Ep0Phase == 2 && !in)) {
            BadToggles++;
        }
        Ep0Phase = 0;
        Ep0Status++;
        return R_DONE;
    case 1:
        if (BulkStall) {
            return R_ERR;
        }
        if (BulkInLeft == 0) {
            return R_NAK;
        }
        Toggle(1, 1, D);
        n = (DevMps[1] < BulkInLeft) ? DevMps[1] : BulkInLeft;
        for (*Len = 0; *Len < n; (*Len)++) {
            Buf[*Len] = BulkInNext++;
        }
        BulkInLeft -= n;
        return R_DONE;
    case 2:
        *Len = Max;
        if (!ToggleOut(2, D)) {
            return R_DONE;
        }
        if (SinkLen + Max <= sizeof(Sink)) {
            memcpy(Sink + SinkLen, Buf, Max);
        }
        SinkLen += Max;
        return R_DONE;
    case 3:
        if (IntPolls != 0 && FrameCount - IntLastFrame != 4) {
            IntSpacing++;
        }
        IntPolls++;
        IntLastFrame = FrameCount;
        if (Reports == 0) {
            IntNaks++;
            return R_NAK;
        }
        Toggle(3, 1, D);
        n = DevMps[3];
        for (*Len = 0; *Len < n; (*Len)++) {
            Buf[*Len] = ReportNext++;
        }
        Reports--;
        return R_DONE;
    case 4:
        /* isochronous: no handshake, no toggle (DATA0 at full speed,
           section 5.6.4), one packet a frame */
        if (IsoInK != 0 && FrameCount != IsoInLastFrame + 1) {
            IsoInBadFrame++;
        }
        IsoInLastFrame = FrameCount;
        n = IsoInLen[IsoInK++ % 4];
        for (*Len = 0; *Len < n; (*Len)++) {
            Buf[*Len] = IsoNext++;
        }
        return R_DONE;
    case 5:
        if (IsoOutN < 8) {
            IsoOutGot[IsoOutN] = Max;
        }
        IsoOutN++;
        *Len = Max;
        return R_DONE;
    default:
        Stray++;
        return R_NAK;
    }
}

/*
 * One transaction of a TD (UHCI 1.1, section 3.2): MaxLen in the token,
 * bits 31:21, n - 1 with 7FFh for none (section 3.2.3); on completion
 * Active cleared and ActLen, bits 10:0, written n - 1 (section 3.2.2). A
 * NAK sets the NAK bit and leaves the TD active; a STALL clears Active,
 * sets Stalled and USB Error Interrupt (section 2.1.2); IOC sets USB
 * Interrupt. An isochronous TD (IOS) takes no handshake and is retired
 * whatever it moved. A short IN with SPD set also sets USB Interrupt and
 * answers R_SHORT: the queue is not advanced (section 3.2.2, SPD). An IN
 * packet longer than MaxLen is babble: Babble Detected and Stalled set,
 * Active cleared, MaxLen bytes written (section 3.2.2); the controller
 * sends no handshake, so the device keeps its toggle and its data. An
 * isochronous TD given one is retired with Babble Detected.
 */
static UCHAR InPkt[2048];
static UCHAR NoData[1];

static int Exec(ULONG *T)
{
    ULONG ctl = T[1];
    ULONG tok = T[2];
    UCHAR pid = (UCHAR)(tok & 0xFF);
    UCHAR ep = (UCHAR)((tok >> 15) & 0xF);
    ULONG max = ((tok >> 21) + 1) & 0x7FF;
    ULONG len = 0;
    UCHAR *buf = max ? Bytes(T[3]) : NoData;
    int r;

    if (buf == NULL) {
        Stray++;
        T[1] = (ctl & ~(TD_ACTIVE | 0x7FFUL)) | TD_DBERR | 0x7FF;
        return R_ERR;
    }
    r = Device(pid, (UCHAR)((tok >> 8) & 0x7F), ep, (int)((tok >> 19) & 1),
               (pid == PID_IN) ? InPkt : buf, max, &len);
    if (pid == PID_IN && r == R_DONE) {
        memcpy(buf, InPkt, (len < max) ? len : max);
        if (len > max) {
            Babbles++;
            if (ctl & TD_IOS) {
                T[1] = (ctl & ~(TD_ACTIVE | 0x7FFUL)) | TD_BABBLE | ((max - 1) & 0x7FF);
                return R_DONE;
            }
            if (ep == 1) {
                Tog[1][1] ^= 1;
                BulkInLeft += len;
                BulkInNext = (UCHAR)(BulkInNext - len);
            }
            T[1] = (ctl & ~(TD_ACTIVE | 0x7FFUL)) | TD_BABBLE | TD_STALLED | ((max - 1) & 0x7FF);
            U.Sts |= STS_ERR;
            return R_ERR;
        }
    }
    if (ctl & TD_IOS) {
        r = R_DONE;
    }
    if (r == R_NAK) {
        T[1] = ctl | TD_NAK;
        return R_NAK;
    }
    if (r == R_ERR) {
        T[1] = (ctl & ~(TD_ACTIVE | 0x7FFUL)) | TD_STALLED | 0x7FF;
        U.Sts |= STS_ERR;
        return R_ERR;
    }
    T[1] = (ctl & ~(TD_ACTIVE | TD_NAK | 0x7FFUL)) | ((len - 1) & 0x7FF);
    if (ctl & TD_IOC) {
        U.Sts |= STS_USBINT;
    }
    if (pid == PID_IN && len < max && (ctl & TD_SPD) && !(ctl & TD_IOS)) {
        U.Sts |= STS_USBINT;
        return R_SHORT;
    }
    return R_DONE;
}

/*
 * One frame, while Run/Stop is set, the controller not halted and
 * FLBASEADD the core's frame list: from the frame list entry of FRNUM
 * (sections 2.1.6, 2.1.7 and 3.1), each TD reached outside a queue executed
 * if active and passed by its link (section 3.2.1); at each QH the TD of
 * its element link executed (section 3.3.2); a TD that completes advances
 * the queue, its link written into the element link, and with Vf set the
 * next TD of the queue is taken in the same frame, else the walk goes on
 * by the QH's horizontal link; a NAK, an error or a short packet with SPD
 * leaves the element link where it is (section 3.4, transfer queuing). The
 * walk ends at T, and FRNUM advances.
 */
static void Frame(void)
{
    UHC *u = UHCP(Hc);
    ULONG link;
    int budget = FrameTxns;
    int steps = 0;

    if (u == NULL || !(U.Cmd & CMD_RS) || U.Halted || U.Frbase != u->FramesPhys) {
        return;
    }
    FrameCount++;
    link = u->Frames[U.Frnum & 1023];
    while (!(link & LINK_T) && ++steps < MAX_STEPS) {
        ULONG *p = Map(link & ~0xFUL);
        if (p == NULL) {
            Stray++;
            break;
        }
        if (!(link & LINK_QH)) {
            if (p[1] & TD_ACTIVE) {
                (void)Exec(p);
            }
            link = p[0];
            continue;
        }
        for (;;) {
            ULONG el = p[1];
            ULONG *t;
            if ((el & (LINK_T | LINK_QH)) != 0) {
                break;
            }
            t = Map(el & ~0xFUL);
            if (t == NULL || !(t[1] & TD_ACTIVE) || budget == 0) {
                break;
            }
            budget--;
            if (Exec(t) != R_DONE) {
                break;
            }
            p[1] = t[0] & ~(ULONG)LINK_VF;
            if (!(t[0] & LINK_VF)) {
                break;
            }
        }
        link = p[0];
    }
    U.Frnum = (USHORT)((U.Frnum + 1) & 0x7FF);
}

/* the core's waits let the controller run, a frame a millisecond, each
   followed by the controller's deferred run, as test_uhci_ct.c's runner */
static void SchedHook(RDCU_HOST *h, void *c)
{
    (void)h;
    (void)c;
    Frame();
    if (UHCP(Hc) != NULL) {
        UsbCtlDeferred(Hc);
    }
}

static ULONG Completed;
static void Done2(USB_XFER *X) { (void)X; Completed++; }

/* N frames, each a millisecond, each followed by the deferred run */
static void Run(ULONG N)
{
    ULONG i;

    for (i = 0; i < N; i++) {
        Frame();
        FhSetClock(RdcuSvcClockMs() + 1);
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        FhSetContext(FH_CTX_WORK);
    }
}

static void RunUntil(USB_XFER *X, ULONG Max)
{
    ULONG i;

    for (i = 0; i < Max && X->Busy; i++) {
        Run(1);
    }
}

static void Live(void)
{
    memset(Tog, 0, sizeof(Tog));
    BadToggles = Stray = Txns = 0;
    Ep0Phase = 0;
    Ep0Status = 0;
    Ep0Stall = 0;
    BulkInLeft = BulkStall = 0;
    BulkInNext = 0;
    SinkLen = 0;
    Reports = IntNaks = IntPolls = IntSpacing = 0;
    ReportNext = 0;
    IsoInK = IsoInBadFrame = 0;
    IsoOutN = 0;
    IsoNext = 0;
    Completed = 0;
}

static void Off(void)
{
    CHECK(Stray == 0, "no transaction to another address or endpoint, no address the core did not give");
}

/* a transfer of Len bytes at Off in the test's buffer; one still queued
   from a step that failed is cancelled first, its callback run while the
   request still stands, so that the case goes on */
static void MakeXfer(USB_XFER *X, USB_PIPE *P, ULONG Off, ULONG Len, UCHAR DirIn)
{
    if (X->Busy && X->Pipe != NULL) {
        UsbCancelPipe(X->Pipe);
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        FhSetContext(FH_CTX_WORK);
    }
    memset(X, 0, sizeof(*X));
    X->Pipe = P;
    X->Buf = Mem + Off;
    X->Phys = BUF_PHYS + Off;
    X->Length = Len;
    X->DirIn = DirIn;
    X->Complete = Done2;
}

#define SETUP_OFF   0xF000UL

static void Setup(USB_XFER *X, const UCHAR *S)
{
    memcpy(Mem + SETUP_OFF, S, 8);
    X->Setup = Mem + SETUP_OFF;
    X->SetupPhys = BUF_PHYS + SETUP_OFF;
}

static void StartCase(void)
{
    USHORT f;

    if (!Up("the start")) {
        Down();
        return;
    }
    Live();
    CHECK((U.Cmd & CMD_RS) && !U.Halted, "running");
    CHECK(U.Frbase == UHCP(Hc)->FramesPhys, "the frame list given to the controller");
    f = U.Frnum;
    Run(40);
    CHECK(Txns == 0 && U.Frnum == ((f + 40) & 0x7FF), "frames run over an idle schedule, no transaction");
    Off();
    Down();
}

static void Control(void)
{
    static USB_XFER x;
    UCHAR *buf = Mem;
    static const UCHAR getdesc[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    static const UCHAR getlong[8] = { 0x80, 6, 0, 1, 0, 0, 64, 0 };
    static const UCHAR setcfg[8] = { 0x00, 9, 1, 0, 0, 0, 0, 0 };
    static const UCHAR bad[8] = { 0xC0, 0xFF, 0, 0, 0, 0, 8, 0 };
    USB_PIPE *ctl;

    if (!Up("a control IN with an 18-byte data stage")) {
        Down();
        return;
    }
    Live();
    ctl = &Dev->Ep0;
    memset(buf, 0xEE, 64);
    MakeXfer(&x, ctl, 0, 18, 1);
    Setup(&x, getdesc);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 18, "completed, 18 bytes");
    CHECK(memcmp(buf, Desc, 18) == 0 && buf[18] == 0xEE, "the descriptor's bytes, nothing past them");
    CHECK(memcmp(SetupSeen, getdesc, 8) == 0 && Ep0Status == 1, "the setup packet as given, one status stage");
    CHECK(Txns == 5 && Completed == 1 && BadToggles == 0, "setup, three data packets, status; the callback once; the toggles right");

    Case = "a control IN answered short";
    memset(buf, 0xEE, 64);
    MakeXfer(&x, ctl, 0, 64, 1);
    Setup(&x, getlong);
    Completed = 0;
    Ep0Status = 0;
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 18, "completed with the 18 bytes the device had");
    CHECK(memcmp(buf, Desc, 18) == 0 && buf[18] == 0xEE, "the bytes");
    CHECK(Ep0Status == 1 && Completed == 1 && BadToggles == 0, "the status stage taken after the short packet");

    Case = "a control OUT with no data stage";
    MakeXfer(&x, ctl, 0, 0, 0);
    Setup(&x, setcfg);
    Completed = 0;
    Ep0Status = 0;
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 0, "completed, no data");
    CHECK(Ep0Status == 1 && Completed == 1 && BadToggles == 0, "an IN status stage, DATA1");

    Case = "a control request stalled, and the next";
    MakeXfer(&x, ctl, 0, 8, 1);
    Setup(&x, bad);
    Completed = 0;
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_ERR_STALL && Completed == 1, "ended with USB_ERR_STALL, the callback once");
    memset(buf, 0xEE, 64);
    MakeXfer(&x, ctl, 0, 18, 1);
    Setup(&x, getdesc);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 18 && memcmp(buf, Desc, 18) == 0, "the next request completed");
    Off();
    Down();
}

static void Bulk(void)
{
    static USB_PIPE in, out;
    static USB_XFER x;
    UCHAR *buf = Mem;
    ULONG i;
    BOOLEAN same = TRUE;

    if (!Up("a bulk IN ending in a short packet")) {
        Down();
        return;
    }
    Live();
    Open(&in, USB_EP_BULK, 1, 1, 0, 64);
    Open(&out, USB_EP_BULK, 2, 0, 0, 64);
    BulkInLeft = 150;
    memset(buf, 0xEE, 512);
    MakeXfer(&x, &in, 0, 512, 1);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 150 && Completed == 1, "completed, 150 bytes, the callback once");
    for (i = 0; i < 150; i++) {
        if (buf[i] != (UCHAR)i) {
            same = FALSE;
        }
    }
    CHECK(same && buf[150] == 0xEE, "the bytes, nothing past them");
    CHECK(Txns == 3 && in.Toggle == 1 && BadToggles == 0, "three packets, the toggle kept at DATA1");

    Case = "a second bulk IN, the toggle carried";
    BulkInLeft = 64;
    MakeXfer(&x, &in, 0, 64, 1);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 64 && buf[0] == 150, "completed, the next bytes");
    CHECK(in.Toggle == 0 && BadToggles == 0, "sent as DATA1, the toggle now DATA0");

    Case = "bulk OUT";
    for (i = 0; i < 200; i++) {
        buf[i] = (UCHAR)(i * 3);
    }
    MakeXfer(&x, &out, 0, 200, 0);
    Completed = 0;
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 200 && Completed == 1, "completed, 200 bytes");
    CHECK(SinkLen == 200 && memcmp(Sink, buf, 200) == 0, "the device received them");
    MakeXfer(&x, &out, 0, 64, 0);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && SinkLen == 264 && BadToggles == 0, "a second, the toggle carried");

    Case = "a bulk IN NAKed, then answered";
    BulkInLeft = 0;
    MakeXfer(&x, &in, 0, 64, 1);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    Run(10);
    CHECK(x.Busy, "still outstanding while the device NAKs");
    BulkInLeft = 10;
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 10 && BadToggles == 0, "completed when the device answers");

    Case = "a bulk IN given a packet longer than its TD";
    BulkInLeft = 128;
    BulkInNext = 0;
    Babbles = 0;
    Completed = 0;
    memset(buf, 0xEE, 512);
    MakeXfer(&x, &in, 0, 100, 1);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted, TDs of 64 and 36");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_ERR_BABBLE && Completed == 1,
          "64 bytes, then 64 into the TD of 36: babble, USB_ERR_BABBLE, the callback once");
    same = TRUE;
    for (i = 0; i < 100; i++) {
        if (buf[i] != (UCHAR)i) {
            same = FALSE;
        }
    }
    CHECK(Babbles == 1 && same && buf[100] == 0xEE, "the device's whole packet, what fits written, nothing past");
    BulkInLeft = 0;

    Case = "a bulk IN stalled";
    BulkStall = 1;
    Completed = 0;
    MakeXfer(&x, &in, 0, 64, 1);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_ERR_STALL && in.Halted && Completed == 1, "ended with USB_ERR_STALL, the pipe halted");
    UsbClosePipe(&in);
    UsbClosePipe(&out);
    Off();
    Down();
}

static void Interrupt(void)
{
    static USB_PIPE p;
    static USB_XFER x;
    UCHAR *buf = Mem;
    ULONG i;

    if (!Up("an interrupt IN of bInterval 4")) {
        Down();
        return;
    }
    Live();
    Open(&p, USB_EP_INTERRUPT, 3, 1, 4, 8);
    MakeXfer(&x, &p, 0, 8, 1);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    Run(32);
    CHECK(x.Busy && IntNaks == 8, "NAKed in 8 of 32 frames, still outstanding");
    Reports = 3;
    for (i = 0; i < 3; i++) {
        RunUntil(&x, 20);
        CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 8 && buf[0] == (UCHAR)(8 * i), "a report");
        if (i < 2) {
            MakeXfer(&x, &p, 0, 8, 1);
            CHECK(UsbSubmit(&x) == USB_OK, "submitted again");
        }
    }
    CHECK(Completed == 3 && BadToggles == 0 && p.Toggle == 1, "three callbacks, the toggle carried");
    CHECK(IntSpacing == 0, "polled every 4 frames, never closer");
    UsbClosePipe(&p);
    Off();
    Down();
}

static void Isochronous(void)
{
    static USB_PIPE in, out;
    static USB_XFER x;
    static USB_ISO_PACKET pk[4];
    UCHAR *buf = Mem;
    static const USHORT got[4] = { 192, 100, 192, 0 };
    static const USHORT sent[3] = { 100, 50, 192 };
    ULONG i;
    BOOLEAN ok = TRUE;

    if (!Up("an isochronous IN of four packets")) {
        Down();
        return;
    }
    Live();
    Open(&in, USB_EP_ISOCH, 4, 1, 1, 192);
    Open(&out, USB_EP_ISOCH, 5, 0, 1, 192);
    for (i = 0; i < 4; i++) {
        IsoInLen[i] = got[i];
        pk[i].Offset = i * 192;
        pk[i].Length = 192;
    }
    memset(buf, 0xEE, 1024);
    MakeXfer(&x, &in, 0, 4 * 192, 1);
    x.Iso = pk;
    x.IsoCount = 4;
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 40);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 484 && Completed == 1, "completed, 484 bytes, the callback once");
    for (i = 0; i < 4; i++) {
        if (pk[i].Status != USB_OK || pk[i].Actual != got[i]) {
            ok = FALSE;
        }
    }
    CHECK(ok, "each packet's length as the device sent it, each USB_OK");
    CHECK(buf[0] == 0 && buf[192] == 192 && buf[192 + 99] == (UCHAR)291 && buf[192 + 100] == 0xEE, "each packet at its offset");
    CHECK(IsoInK == 4 && IsoInBadFrame == 0, "one packet a frame, in consecutive frames");

    Case = "an isochronous OUT of three packets";
    for (i = 0; i < 3; i++) {
        pk[i].Offset = i * 192;
        pk[i].Length = sent[i];
    }
    MakeXfer(&x, &out, 0, 3 * 192, 0);
    x.Iso = pk;
    x.IsoCount = 3;
    Completed = 0;
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    RunUntil(&x, 40);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 342 && Completed == 1, "completed, 342 bytes");
    ok = (BOOLEAN)(IsoOutN == 3);
    for (i = 0; i < 3; i++) {
        if (IsoOutGot[i] != sent[i] || pk[i].Actual != sent[i] || pk[i].Status != USB_OK) {
            ok = FALSE;
        }
    }
    CHECK(ok, "each packet sent at its length, each USB_OK");
    UsbClosePipe(&in);
    UsbClosePipe(&out);
    Off();
    Down();
}

static void Cancel(void)
{
    static USB_PIPE p;
    static USB_XFER x;
    UCHAR *buf = Mem;
    ULONG sent, i;

    if (!Up("a bulk OUT cancelled part-way")) {
        Down();
        return;
    }
    Live();
    Open(&p, USB_EP_BULK, 2, 0, 0, 64);
    for (i = 0; i < 1024; i++) {
        buf[i] = (UCHAR)(i * 5 + 3);
    }
    MakeXfer(&x, &p, 0, 1024, 0);
    CHECK(UsbSubmit(&x) == USB_OK, "16 packets submitted");
    FrameTxns = 3;
    Run(1);
    FrameTxns = 4;
    CHECK(x.Busy && SinkLen == 3 * 64, "three sent in the first frame");
    UsbCancelPipe(&p);
    Run(1);
    CHECK(!x.Busy && x.Status == USB_ERR_ABORTED && Completed == 1, "ended as aborted, the callback once");
    sent = SinkLen;
    Run(10);
    CHECK(sent == 3 * 64 && SinkLen == sent, "nothing more sent");
    CHECK(p.Toggle == 1 && Tog[2][0] == 1, "after DATA0, DATA1, DATA0 the pipe's toggle DATA1, as the device's");
    MakeXfer(&x, &p, 192, 128, 0);
    CHECK(UsbSubmit(&x) == USB_OK, "a new transfer submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 128 && Completed == 2, "completed");
    CHECK(BadToggles == 0 && SinkLen == sent + 128 && memcmp(Sink + sent, buf + 192, 128) == 0,
          "DATA1, DATA0, its bytes taken by the device");
    MakeXfer(&x, &p, 320, 64, 0);
    CHECK(UsbSubmit(&x) == USB_OK, "another submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && BadToggles == 0 && SinkLen == sent + 192 &&
          memcmp(Sink + sent + 128, buf + 320, 64) == 0 && p.Toggle == 0, "DATA1 again, its bytes, the toggle DATA0 after");
    UsbClosePipe(&p);
    Off();
    Down();
}

/* the release of a halted controller gives back the skeleton's two queue
   heads, the tree's and the frame list */
static void ReleaseFrees(void)
{
    ULONG frees;

    Fresh("the release's frees");
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    frees = DmaFrees;
    CloseRelease();
    CHECK(DmaFrees - frees == 2 + USB_SCHED_NODES + 1, "the skeleton, the tree and the frame list given back");
    CHECK(UHCP(Hc) == NULL && FhDmaLive == 0, "released, every page back");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* ---- The zero-length packet (record 0045) ------------------------------ */

static BOOLEAN Rule(UCHAR Type, UCHAR DirIn, USHORT Mps, ULONG Len, UCHAR Zero)
{
    USB_PIPE p;
    USB_XFER x;

    memset(&p, 0, sizeof(p));
    memset(&x, 0, sizeof(x));
    p.Type = Type;
    p.DirIn = DirIn;
    p.MaxPacket = Mps;
    x.Pipe = &p;
    x.Length = Len;
    x.ZeroPacket = Zero;
    /* the control data stage's direction is not the pipe's: a transfer's
       own DirIn is not read */
    x.DirIn = (UCHAR)!DirIn;
    return UsbXferZlp(&x);
}

/* read at run time, so that the checks below are not constant (a
   compiler warns of code it finds unreachable) */
static volatile ULONG Layout[3] = {
    offsetof(USB_XFER, Status), offsetof(USB_XFER, ZeroPacket), offsetof(USB_XFER, Busy)
};

static void TheRule(void)
{
    Case = "the rule";
    CHECK(Rule(USB_EP_BULK, 0, 64, 64, 1), "a bulk OUT of one packet");
    CHECK(Rule(USB_EP_BULK, 0, 512, 1024, 1), "a bulk OUT of two packets");
    CHECK(Rule(USB_EP_INTERRUPT, 0, 8, 16, 1), "an interrupt OUT of two packets");
    CHECK(Rule(USB_EP_BULK, 0, 64, 0x10000, 1), "a bulk OUT of 1,024 packets");
    CHECK(Rule(USB_EP_BULK, 0, 64, 64, 2), "any non-zero flag");
    CHECK(!Rule(USB_EP_BULK, 1, 64, 64, 1), "not on an IN pipe");
    CHECK(!Rule(USB_EP_INTERRUPT, 1, 8, 8, 1), "not on an interrupt IN pipe");
    CHECK(!Rule(USB_EP_CONTROL, 0, 64, 64, 1), "not on a control pipe");
    CHECK(!Rule(USB_EP_ISOCH, 0, 64, 64, 1), "not on an isochronous pipe");
    CHECK(!Rule(USB_EP_BULK, 0, 64, 0, 1), "not for a length of 0");
    CHECK(!Rule(USB_EP_BULK, 0, 64, 100, 1), "not for a short last packet");
    CHECK(!Rule(USB_EP_BULK, 0, 64, 63, 1), "not for a length below one packet");
    CHECK(!Rule(USB_EP_BULK, 0, 64, 65, 1), "not for one byte past a packet");
    CHECK(!Rule(USB_EP_BULK, 0, 64, 64, 0), "not with the flag clear");
    CHECK(!Rule(USB_EP_BULK, 0, 0, 64, 1), "not for a MaxPacket of 0");
    /* the flag in the place of the first byte of Pad, after Busy, Status
       where it was (design record 0045, section 2.1) */
    CHECK(Layout[0] == 36U, "Status at 36 in a 32-bit build");
    CHECK(Layout[1] == Layout[2] + 1, "ZeroPacket after Busy");
}

static USB_PIPE ZP;
static USB_XFER ZX;

static UQH *Q(void) { return (UQH *)ZP.HcPriv; }
/* the slot of the I-th TD queued */
static ULONG Slot(ULONG I) { return Q()->Kind == 1 ? I : Q()->Chain[I]; }
static ULONG *Td(ULONG I) { return Q()->Td[Slot(I)]; }
static ULONG TdPid(ULONG I) { return Td(I)[2] & 0xFF; }
static ULONG TdTog(ULONG I) { return (Td(I)[2] >> 19) & 1; }
static ULONG TdMaxLen(ULONG I) { return (Td(I)[2] >> 21) & 0x7FF; }

static int ZOpen(UCHAR Type, UCHAR DirIn, USHORT Mps)
{
    memset(&ZX, 0, sizeof(ZX));
    if (Type == USB_EP_CONTROL) {
        UCHAR e[7];
        EpDesc(e, 0, USB_EP_CONTROL, Mps, 0);
        return UsbOpenPipe(Dev, &ZP, e) == USB_OK;
    }
    return TryOpen(&ZP, Type, 2, DirIn, 1, Mps) == USB_OK;
}

static int ZSubmit(ULONG Len, UCHAR Zero)
{
    static const UCHAR out16[8] = { 0x40, 1, 0, 0, 0, 0, 16, 0 };

    MakeXfer(&ZX, &ZP, 0, Len, ZP.DirIn);
    ZX.ZeroPacket = Zero;
    if (ZP.Type == USB_EP_CONTROL) {
        Setup(&ZX, out16);
    }
    Completed = 0;
    return UsbSubmit(&ZX);
}

/* the controller retires the first N TDs queued whole, each its full
   length moved (ActLen n - 1, 7FFh for none; UHCI 1.1, section 3.2.2), the
   element link advanced past each, and stalls the next when Stall is set;
   then the deferred run */
static void Retire(ULONG N, int Stall)
{
    ULONG i;

    for (i = 0; i < N; i++) {
        ULONG len = TdMaxLen(i) == 0x7FF ? 0 : TdMaxLen(i) + 1;
        Td(i)[1] = (Td(i)[1] & ~(ULONG)(TD_ACTIVE | 0x7FF)) | ((len - 1) & 0x7FF);
        Q()->Qh[1] = Td(i)[0] & ~(ULONG)LINK_VF;
    }
    if (Stall) {
        Td(N)[1] = (Td(N)[1] & ~(ULONG)(TD_ACTIVE | 0x7FF)) | TD_STALLED | 0x7FF;
        U.Sts |= STS_ERR;
    }
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
}

/* the zero-length TD expected as the N-th, after N data TDs whose first
   toggle was First */
static void ZeroTdAt(ULONG N, ULONG First)
{
    ULONG i;
    int links = 1;
    int iocs = 0;

    CHECK(Q()->Used == N + 1, "one TD more than the data's");
    CHECK(TdPid(N) == PID_OUT, "the zero-length TD an OUT");
    CHECK(TdMaxLen(N) == 0x7FF, "its Maximum Length 7FFh, no data");
    CHECK(Td(N)[3] == 0, "no buffer");
    CHECK(TdTog(N) == ((First + N) & 1), "its toggle the next after the last data TD's");
    CHECK(Q()->TdLen[Slot(N)] == 0, "its length 0");
    CHECK((Td(N)[1] & TD_ACTIVE) && !(Td(N)[1] & TD_SPD), "active, short packet detect off");
    for (i = 0; i < N; i++) {
        if (Td(i)[0] != QueueLink(Q(), Slot(i + 1))) {
            links = 0;
        }
        if (Td(i)[1] & TD_IOC) {
            iocs++;
        }
        if (TdPid(i) != PID_OUT || TdTog(i) != ((First + i) & 1)) {
            links = 0;
        }
    }
    CHECK(links, "each data TD OUT, its toggle alternating, linked to the next, the last to the zero-length TD");
    CHECK(iocs == 0 && (Td(N)[1] & TD_IOC), "the interrupt on completion on the zero-length TD alone");
    CHECK(Td(N)[0] & LINK_T, "the zero-length TD the last");
    CHECK(Q()->Qh[1] == Q()->TdPhys[Slot(0)], "the queue head's element the first");
}

static void ZBulk(USHORT Mps, ULONG Len)
{
    static char name[100];
    ULONG n = Len / Mps;

    sprintf(name, "a bulk OUT of %lu packets of %u bytes with the flag", (unsigned long)n, (unsigned)Mps);
    if (!Up(name)) {
        Down();
        return;
    }
    CHECK(ZOpen(USB_EP_BULK, 0, Mps), "the pipe opened");
    ZP.Toggle = 1;
    CHECK(ZSubmit(Len, 1) == USB_OK, "submitted");
    ZeroTdAt(n, 1);
    if (Mps == 8 && Len == 4096) {
        CHECK(Q()->Used == Q()->NTd, "the bulk pipe's last TD taken");
    }
    Retire(n + 1, 0);
    CHECK(!ZX.Busy && ZX.Status == USB_OK && ZX.Actual == Len && Completed == 1, "completed once, USB_OK, the whole length");
    CHECK(ZP.Toggle == ((1 + n + 1) & 1), "the pipe's toggle the one after the zero-length TD's");
    UsbClosePipe(&ZP);
    Down();
}

static void ZInterrupt(void)
{
    if (!Up("an interrupt OUT of two packets with the flag")) {
        Down();
        return;
    }
    CHECK(ZOpen(USB_EP_INTERRUPT, 0, 8), "the pipe opened");
    CHECK(ZSubmit(16, 1) == USB_OK, "submitted");
    ZeroTdAt(2, 0);
    Retire(3, 0);
    CHECK(!ZX.Busy && ZX.Status == USB_OK && ZX.Actual == 16 && Completed == 1, "completed once, 16 bytes");
    CHECK(ZP.Toggle == 1, "the toggle after three packets");
    UsbClosePipe(&ZP);
    Down();
}

static void ZNoCase(void)
{
    if (!Up("a bulk IN of whole packets with the flag")) {
        Down();
        return;
    }
    CHECK(ZOpen(USB_EP_BULK, 1, 64), "the pipe opened");
    CHECK(ZSubmit(128, 1) == USB_OK, "submitted");
    CHECK(Q()->Used == 2 && TdPid(1) == PID_IN && TdMaxLen(1) == 63, "two TDs, no zero-length TD");
    Retire(2, 0);
    CHECK(!ZX.Busy && ZX.Status == USB_OK && ZX.Actual == 128, "128 bytes");
    UsbClosePipe(&ZP);

    Case = "a bulk OUT with a short last packet and the flag";
    CHECK(ZOpen(USB_EP_BULK, 0, 64), "the pipe opened");
    CHECK(ZSubmit(100, 1) == USB_OK, "submitted");
    CHECK(Q()->Used == 2 && TdMaxLen(1) == 35, "two TDs, the last of 36 bytes, no zero-length TD");
    Retire(2, 0);
    CHECK(!ZX.Busy && ZX.Status == USB_OK && ZX.Actual == 100, "100 bytes");

    Case = "a bulk OUT of length 0 with the flag";
    CHECK(ZSubmit(0, 1) == USB_OK, "submitted");
    CHECK(Q()->Used == 1 && TdMaxLen(0) == 0x7FF, "its one TD of no data, no second");
    Retire(1, 0);
    CHECK(!ZX.Busy && ZX.Status == USB_OK && ZX.Actual == 0, "completed, nothing moved");

    Case = "a bulk OUT of whole packets, the flag clear";
    CHECK(ZSubmit(128, 0) == USB_OK, "submitted");
    CHECK(Q()->Used == 2 && TdMaxLen(1) == 63, "two TDs, no zero-length TD");
    Retire(2, 0);
    UsbClosePipe(&ZP);

    Case = "a control OUT of whole packets with the flag";
    CHECK(ZOpen(USB_EP_CONTROL, 0, 8), "the pipe opened");
    CHECK(ZSubmit(16, 1) == USB_OK, "submitted");
    CHECK(Q()->Used == 4 && TdPid(0) == PID_SETUP && TdPid(1) == PID_OUT && TdPid(2) == PID_OUT &&
          TdPid(3) == PID_IN, "SETUP, two data TDs, STATUS: nothing more");
    UsbClosePipe(&ZP);
    Down();
}

static void ZStall(void)
{
    if (!Up("a stall on the zero-length TD")) {
        Down();
        return;
    }
    CHECK(ZOpen(USB_EP_BULK, 0, 64), "the pipe opened");
    CHECK(ZSubmit(128, 1) == USB_OK, "submitted");
    ZeroTdAt(2, 0);
    Retire(2, 1);
    CHECK(!ZX.Busy && ZX.Status == USB_ERR_STALL && ZX.Actual == 128 && Completed == 1,
          "USB_ERR_STALL, Actual the whole length");
    CHECK(ZP.Halted, "the pipe marked halted");
    CHECK(Q()->Qh[1] & LINK_T, "the queue head's element emptied");
    UsbClosePipe(&ZP);

    Case = "a stall on the last data TD before the zero-length TD";
    CHECK(ZOpen(USB_EP_BULK, 0, 64), "the pipe opened");
    CHECK(ZSubmit(128, 1) == USB_OK, "submitted");
    Retire(1, 1);
    CHECK(!ZX.Busy && ZX.Status == USB_ERR_STALL && ZX.Actual == 64 && Completed == 1, "USB_ERR_STALL, the first packet's 64 bytes");
    UsbClosePipe(&ZP);
    Down();
}

/* ---- The figures of roadmap task 6.3 ----------------------------------- */

static void Sizes(void)
{
    static USB_PIPE p;
    static const UCHAR type[4] = { USB_EP_CONTROL, USB_EP_BULK, USB_EP_INTERRUPT, USB_EP_ISOCH };
    static const char *name[4] = { "control", "bulk", "interrupt", "isoch" };
    static const USHORT mps[4] = { 64, 64, 64, 1023 };
    ULONG mem[4], dma[4], memStart, dmaStart;
    int i;

    MemBytes = DmaBytes = 0;
    Fresh("sizes");
    CHECK(DoStart() == RDCU_OK, "started");
    memStart = MemBytes;
    dmaStart = DmaBytes;
    Dev = Attach();
    CHECK(Dev != NULL && Dev->Ready, "a device attached");
    for (i = 0; i < 4 && Dev != NULL; i++) {
        UCHAR e[7];
        EpDesc(e, (UCHAR)(i == 0 ? 0 : (0x80 | (i + 1))), type[i], mps[i], 1);
        MemBytes = DmaBytes = 0;
        CHECK(UsbOpenPipe(Dev, &p, e) == USB_OK, "the pipe opened");
        mem[i] = MemBytes;
        dma[i] = DmaBytes;
        UsbClosePipe(&p);
    }
    printf("size uhci state %lu\n", (unsigned long)sizeof(UHC));
    printf("size uhci mem-start %lu\n", (unsigned long)memStart);
    printf("size uhci dma-start %lu\n", (unsigned long)dmaStart);
    if (Dev != NULL) {
        for (i = 0; i < 4; i++) {
            printf("size uhci mem-pipe-%s %lu\n", name[i], (unsigned long)mem[i]);
        }
        for (i = 0; i < 4; i++) {
            printf("size uhci dma-pipe-%s %lu\n", name[i], (unsigned long)dma[i]);
        }
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    NoViolation();
}

int main(void)
{
    Intervals();
    Spread();
    Iso();
    Budget();
    StartCase();
    Control();
    Bulk();
    Interrupt();
    Isochronous();
    Cancel();
    ReleaseFrees();
    TheRule();
    ZBulk(64, 64);
    ZBulk(64, 128);
    ZBulk(64, 4096);
    ZBulk(8, 4096);
    ZBulk(32, 64);
    ZInterrupt();
    ZNoCase();
    ZStall();
    Sizes();
    if (Fails == 0) {
        printf("test_uhci_ctsched: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_uhci_ctsched: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
