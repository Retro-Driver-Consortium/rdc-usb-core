/*
 * test_ohci_ctsched.c - the OHCI core's periodic schedule and the
 * controller's execution of its lists on the fake host of the contract
 * (src/ohci/hcohci.c built with RDCU_ON_CONTRACT, through its table
 * RdcuCoreOhci and the front): the static tree of skipped interrupt EDs
 * and each interrupt endpoint's ED reached in the frames of its polling
 * period, the tree whole after every open, cancel, reset and close, the
 * isochronous head behind it (design record 0021), the periodic budget
 * (design record 0022), control, bulk, interrupt and isochronous transfers
 * run by a frame-by-frame controller (roadmap task 3.3), the isochronous
 * slice's placement (design record 0063, section 4.4), a cancel part-way
 * with its data toggle (design record 0029), and the figures of roadmap
 * task 6.3. These are the cases of the interim seam's suite
 * test_sched_ohci.c that the contract suites do not cover (design record
 * 0056, section 13.4; release 2's task 2.3-2);
 * docs/testing/seam-cases-ohci.md lists the old cases and where each is
 * now.
 *
 * As test_x98_ohci.c does, it includes test_ohci_ctm.c for its runner and
 * its helpers, and runs only the cases below, with a register model and a
 * wait hook of its own.
 *
 * The walker is written from OHCI 1.0a: the controller takes
 * HccaInterruptTable entry (frame number mod 32) as the head of the
 * frame's interrupt list (sections 4.4.2.1 and 5.2.7.2) and follows each
 * ED's NextED, dword 3, bits 31:4, to 0 (section 4.2.1). The fake's device
 * addresses are not the processor's, so the walker and the controller
 * find each address in the core's own tables (its HCCA, head EDs, tree,
 * EDs and their TDs, isochronous rings) and in the test's buffer, as a
 * controller reads memory by its address.
 *
 * The register model (OHCI 1.0a, chapter 7): HcControl,
 * HcCommandStatus's ControlListFilled and BulkListFilled (section 7.1.3,
 * HostControllerReset ending at once in USBSUSPEND with the frame counter
 * and the controller's queue state cleared), HcInterruptStatus written one
 * to clear (7.1.4), the enables, HcFmNumber (7.3.2), the controller's own
 * done queue head and DoneQueueInterruptCounter (6.4.4.5, 7.2.6); a root
 * hub of two empty ports with no power switching. A controller that ignores
 * the halt keeps USBOPERATIONAL when written USBRESET.
 *
 * The controller executes the schedule as OHCI 1.0a describes it
 * (sections 4.2, 4.3.1, 4.3.2, 4.4.2.3, 6.4), frame by frame in
 * USBOPERATIONAL only: the periodic list from the HCCA with one
 * transaction per interrupt ED and isochronous EDs with IsochronousEnable,
 * then the control and bulk lists from HcControlHeadED and HcBulkHeadED
 * with their enables and filled bits; general TDs packet by packet with
 * the data toggle from the TD or the ED's toggleCarry, a short IN ending
 * its TD, each retired TD put on the done queue, written to HccaDoneHead
 * only when the DelayInterrupt counter has run out and WritebackDoneHead
 * is clear; isochronous TDs a packet a frame by their PSWs. Behind it a
 * device that answers SETUP, IN and OUT and counts every packet whose
 * toggle it did not expect, taking an OUT with the wrong toggle as a
 * repeat whose data it drops (USB 2.0, section 8.6.4); its IN packets are
 * as long as its data and its maximum packet size, and one longer than the
 * buffer left is DataOverrun. A frame is a millisecond of the fake's
 * clock, followed by the deferred run (RdcuCtlDeferred); a wait of the
 * core's runs a frame at each of its milliseconds.
 *
 * The figures, one "size ohci KEY VALUE" line each (scripts/sizes.py):
 * state, sizeof(OHC); mem-start, the bytes of plain memory the core asks
 * of the host (RdcuSvcMemAlloc) at the create and the start; dma-start,
 * the DMA memory the start asks of the pool, each request at its pool
 * class (src/common/dmapool.c: 32 bytes doubled until it fits);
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
#define main ohci_ctsched_unused_main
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

#undef RdcuSvcMemAlloc
#undef HsDmaAlloc

void *RdcuSvcMemAlloc(RDCU_SIZE size);
void *HsDmaAlloc(USB_HC *Hc, ULONG Size, ULONG *Phys);

extern void (*UsbLogTap)(const char *Line);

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

static ULONG *InOed(OED *q, ULONG Phys)
{
    int i;

    if (q->EdPhys == Phys) {
        return q->Ed;
    }
    for (i = 0; i < q->NTd; i++) {
        if (q->TdPhys[i] == Phys) {
            return q->Td[i];
        }
    }
    return NULL;
}

static ULONG *InIso(OISO *iso, ULONG Phys)
{
    ULONG i;

    if (iso->Q.EdPhys == Phys) {
        return iso->Q.Ed;
    }
    for (i = 0; i < iso->Tds; i++) {
        if (OISO_PHYS(iso)[i] == Phys) {
            return OISO_TD(iso)[i];
        }
    }
    return NULL;
}

/* the processor's address of a device address the core gave the
   controller, or NULL */
static void *Map(ULONG Phys)
{
    OHC *o = OHCP(Hc);
    ULONG i;
    int k;
    OED *q;
    OISO *iso;
    ULONG *w;

    if (Phys >= BUF_PHYS && Phys < BUF_PHYS + sizeof(Mem)) {
        return Mem + (Phys - BUF_PHYS);
    }
    if (o == NULL) {
        return NULL;
    }
    if (Phys >= o->HccaPhys && Phys < o->HccaPhys + OHCI_HCCA_SIZE) {
        return (UCHAR *)o->Hcca + (Phys - o->HccaPhys);
    }
    for (k = 1; k <= OHCI_HEAD_EDS; k++) {
        if (o->Head[k].EdPhys == Phys) {
            return o->Head[k].Ed;
        }
    }
    for (i = 0; i < USB_SCHED_NODES; i++) {
        if (o->TreePhys[i] == Phys) {
            return o->Tree[i];
        }
    }
    for (k = 0; k < 4; k++) {
        for (q = (k < 3) ? o->Head[k].Next : o->Zombie; q != NULL; q = q->Next) {
            if ((w = InOed(q, Phys)) != NULL) {
                return w;
            }
        }
    }
    for (k = 0; k < 2; k++) {
        for (iso = (k == 0) ? o->IsoList : o->IsoZombie; iso != NULL; iso = iso->IsoNext) {
            if ((w = InIso(iso, Phys)) != NULL) {
                return w;
            }
        }
    }
    return NULL;
}

static ULONG *W(ULONG Phys)
{
    return (ULONG *)Map(Phys & ~0xFUL);
}

/* ---- The register model ------------------------------------------------ */

static struct Sched {
    ULONG   Ctl;
    ULONG   Filled;             /* CLF | BLF */
    ULONG   IntSts;
    ULONG   Enable;
    ULONG   FrameNo;
    ULONG   DoneHead;           /* the controller's HcDoneHead */
    ULONG   Dqic;               /* DoneQueueInterruptCounter */
    int     HaltNever;          /* HCFS stays USBOPERATIONAL when written USBRESET */
    ULONG   Reg[0x40];
} S;

static RDCU_U32 SRead(volatile void *base, RDCU_U32 offset, int width)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    (void)width;
    switch (off) {
    case OR_REVISION:   return 0x10;
    case OR_CONTROL:    return S.Ctl;
    case OR_CMDSTATUS:  return S.Filled;    /* HostControllerReset reads 0: the reset ends at once */
    case OR_INTSTATUS:  return S.IntSts;
    case OR_INTENABLE:
    case OR_INTDISABLE: return S.Enable;
    case OR_FMNUMBER:   return S.FrameNo & 0xFFFF;
    case OR_RHDESCA:    return 0x00000202UL;    /* two ports, no power switching */
    case 0x54:
    case 0x58:          return RH_PPS;
    default:            return S.Reg[(off / 4) & 0x3F];
    }
}

static void SWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    (void)width;
    switch (off) {
    case OR_CONTROL:
        if (S.HaltNever && (value & CTL_HCFS_MASK) == CTL_HCFS_RESET &&
            (S.Ctl & CTL_HCFS_MASK) == CTL_HCFS_OPER) {
            return;
        }
        S.Ctl = value;
        return;
    case OR_CMDSTATUS:
        if (value & CS_HCR) {
            /* a software reset ends in USBSUSPEND with the frame counter
               and the controller's queue state cleared (7.1.3, 6.2) */
            S.Ctl = 0xC0;
            S.Filled = S.IntSts = S.FrameNo = S.DoneHead = 0;
            S.Enable = 0;
            S.Dqic = 7;
        }
        S.Filled |= value & (CS_CLF | CS_BLF);
        return;
    case OR_INTSTATUS:
        S.IntSts &= ~value;
        return;
    case OR_INTENABLE:
        S.Enable |= value;
        return;
    case OR_INTDISABLE:
        S.Enable &= ~value;
        return;
    default:
        S.Reg[(off / 4) & 0x3F] = value;
        return;
    }
}

/* ---- The walker -------------------------------------------------------- */

#define MAX_STEPS   200

/* the EDs reached from HCCA entry F, in order; -1 for a loop or an
   address of nothing */
static int Walk(ULONG F, ULONG *Ed, int Max)
{
    OHC *o = OHCP(Hc);
    ULONG p = o->Hcca[F & 31] & ~0xFUL;
    int n = 0;

    while (p != 0) {
        ULONG *ed = W(p);

        if (n >= MAX_STEPS || ed == NULL) {
            return -1;
        }
        if (n < Max) {
            Ed[n] = p;
        }
        n++;
        p = ed[3] & ~0xFUL;
    }
    return n;
}

static int Reached(ULONG F, ULONG Phys)
{
    ULONG ed[MAX_STEPS];
    int n = Walk(F, ed, MAX_STEPS);
    int i;

    for (i = 0; i < n; i++) {
        if (ed[i] == Phys) {
            return 1;
        }
    }
    return 0;
}

/* every entry reaches the isochronous head once, then only isochronous EDs */
static void CheckWhole(ULONG IsoEds)
{
    OHC *o = OHCP(Hc);
    ULONG ed[MAX_STEPS];
    ULONG f;
    int ok = 1;

    for (f = 0; f < 32; f++) {
        int n = Walk(f, ed, MAX_STEPS);
        int i, head = -1, heads = 0;

        if (n < 1) {
            ok = 0;
            continue;
        }
        for (i = 0; i < n; i++) {
            if (ed[i] == o->Head[3].EdPhys) {
                head = i;
                heads++;
            }
        }
        if (heads != 1 || (ULONG)(n - 1 - head) != IsoEds) {
            ok = 0;
        }
    }
    CHECK(ok, "every entry reaches the isochronous head once, then the isochronous EDs, with no loop");
}

static int CheckPeriod(const char *What, ULONG Phys, ULONG P)
{
    ULONG f;
    ULONG n = 0;
    ULONG first = 0;
    int bad = 0;
    char what[120];

    for (f = 0; f < 32; f++) {
        if (Reached(f, Phys)) {
            if (n == 0) {
                first = f;
            } else if ((f - first) % P != 0) {
                bad = 1;
            }
            n++;
        }
    }
    sprintf(what, "%s: reached in %lu of 32 entries, %lu apart (got %lu)", What,
            (unsigned long)(32 / P), (unsigned long)P, (unsigned long)n);
    CHECK(!bad && n == 32 / P, what);
    return (!bad && n == 32 / P) ? (int)first : -1;
}

/* ---- The log ----------------------------------------------------------- */

static char Lines[32][200];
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

/* ---- The device -------------------------------------------------------- */

/*
 * One function at address 1: endpoint 0 a control endpoint answering
 * GET_DESCRIPTOR (device, 18 bytes) and SET_CONFIGURATION, every other
 * endpoint a source of Src[] for IN or a sink into Sink[] for OUT. Each
 * endpoint keeps its data toggle as a device does (USB 2.0, section 8.6):
 * SETUP leaves it DATA1 after its own DATA0, the status stage is DATA1
 * whatever the data stage left (section 8.5.3), every packet accepted
 * flips it; a packet whose toggle differs is counted in ToggleBad. An OUT
 * whose toggle differs is a repeat to the device: ACKed and its data
 * discarded, the toggle not advanced (USB 2.0, section 8.6.4). An IN
 * packet is as long as the device has data for, at most the endpoint's
 * maximum packet size; never cut to the room the host's TD has left.
 * Endpoint 0 answers a request it does not support with a STALL of the
 * data or status stage, which the next SETUP clears (USB 1.1, section
 * 8.5.2, protocol stall).
 */
typedef struct _DEVEP {
    UCHAR       Tog;
    UCHAR       NakWhenEmpty;   /* interrupt: NAK with nothing to send */
    UCHAR       Stall;
    UCHAR       Pad;
    ULONG       NakLeft;        /* NAKs before the data */
    UCHAR       Src[2048];
    ULONG       SrcLen;
    ULONG       SrcPos;
    UCHAR       Sink[2048];
    ULONG       SinkLen;
    ULONG       Packets;        /* data packets moved (not NAKs) */
    ULONG       IsoIn[8];       /* isochronous IN: the length of each packet sent, in turn */
    ULONG       IsoInNext;
    ULONG       IsoOut[8];      /* isochronous OUT: the length of each packet taken */
    ULONG       IsoOutCount;
    ULONG       IsoAt[8];       /* isochronous: the frame of each packet moved, in turn */
} DEVEP;

static DEVEP DevEp[16];
static ULONG ToggleBad;
static ULONG Babbles;           /* IN packets longer than the buffer left (DataOverrun) */
static UCHAR SetupPkt[8];
static ULONG Setups;
static UCHAR DevConfig;
static const UCHAR SDevDesc[18] = {
    18, 1, 0x10, 0x01, 0, 0, 0, 8, 0x34, 0x12, 0x78, 0x56, 0x00, 0x01, 1, 2, 3, 1
};
static ULONG PerFrame = 16;     /* control and bulk packets one ED may move in a frame */
static ULONG PeriodicVisits[16];    /* periodic EDs serviced, by endpoint */

#define NAK     (-1L)
#define STALL   (-2L)

static void DevSetup(const UCHAR *Pkt, ULONG Dt)
{
    DEVEP *e = &DevEp[0];
    ULONG wlen = Pkt[6] | ((ULONG)Pkt[7] << 8);

    if (Dt != 0) {
        ToggleBad++;
    }
    memcpy(SetupPkt, Pkt, 8);
    Setups++;
    e->Tog = 1;
    e->SrcPos = 0;
    e->SrcLen = 0;
    e->Stall = 0;
    if (Pkt[0] == 0x80 && Pkt[1] == 6 && Pkt[3] == 1) {
        e->SrcLen = (wlen < sizeof(SDevDesc)) ? wlen : sizeof(SDevDesc);
        memcpy(e->Src, SDevDesc, sizeof(SDevDesc));
    } else if (Pkt[0] == 0x00 && Pkt[1] == 9) {
        DevConfig = Pkt[2];
    } else {
        e->Stall = 1;
    }
}

static long DevIn(ULONG Ep, UCHAR *Dst, ULONG Mps, ULONG Dt)
{
    DEVEP *e = &DevEp[Ep];
    ULONG n;

    if (e->Stall) {
        return STALL;
    }
    if (e->NakLeft != 0) {
        e->NakLeft--;
        return NAK;
    }
    n = e->SrcLen - e->SrcPos;
    if (n == 0 && e->NakWhenEmpty) {
        return NAK;
    }
    if (n > Mps) {
        n = Mps;
    }
    if (Ep == 0 && !(SetupPkt[0] & 0x80)) {
        e->Tog = 1;                     /* the status stage of an OUT or no-data request: DATA1 (USB 2.0, section 8.5.3) */
    }
    if (Dt != e->Tog) {
        ToggleBad++;
    }
    memcpy(Dst, e->Src + e->SrcPos, n);
    e->SrcPos += n;
    e->Tog ^= 1;
    e->Packets++;
    return (long)n;
}

static long DevOut(ULONG Ep, const UCHAR *Src, ULONG Len, ULONG Dt)
{
    DEVEP *e = &DevEp[Ep];

    if (e->Stall) {
        return STALL;
    }
    if (Ep == 0 && (SetupPkt[0] & 0x80)) {
        e->Tog = 1;                     /* the status stage of an IN request: DATA1 */
    }
    if (Dt != e->Tog) {
        ToggleBad++;
        e->Packets++;
        return (long)Len;
    }
    if (e->SinkLen + Len <= sizeof(e->Sink)) {
        memcpy(e->Sink + e->SinkLen, Src, Len);
        e->SinkLen += Len;
    }
    e->Tog ^= 1;
    e->Packets++;
    return (long)Len;
}

/* ---- The controller ---------------------------------------------------- */

/* a TD retired (section 6.4.4.3): its condition code written, the ED's
   HeadP moved to its NextTD with toggleCarry and, on an error, Halted
   (section 4.2.1), and the TD put at the head of the done queue through
   its NextTD (section 4.4.2.3), the counter lowered to its DelayInterrupt
   (section 6.4.4.5) */
static void Retire(ULONG *Ed, ULONG *T, ULONG Phys, ULONG Cc, ULONG Carry)
{
    ULONG next = T[2] & ~0xFUL;
    ULONG di = (T[0] >> 21) & 7;

    T[0] = (T[0] & 0x0FFFFFFFUL) | (Cc << 28);
    Ed[2] = next | (Carry << 1) | ((Cc != CC_NOERROR) ? ED_HALTED : 0);
    T[2] = S.DoneHead;
    S.DoneHead = Phys;
    if (di < S.Dqic) {
        S.Dqic = di;
    }
}

/*
 * One general TD (section 4.3.1): the direction from the ED's D (dword 0,
 * bits 12:11) or, when that is 00b or 11b, the TD's DirectionPID (bits
 * 20:19); each packet at most the ED's MaximumPacketSize (bits 26:16); the
 * toggle from the TD's T (bits 25:24) when its MSB is set, else the ED's
 * toggleCarry (dword 2, bit 1), and after each good packet the TD's
 * ConditionCode written NoError and ErrorCount 0 (sections 4.3.1.3.3 and
 * 6.4.4.5.1) and T written 1x with the next toggle (section 4.3.1.2); a
 * NAK leaves every field as it was; CurrentBufferPointer advanced and 0
 * once the buffer is done. A short IN packet ends the TD: no error with
 * bufferRounding (bit 18), else DataUnderrun and the ED halted (section
 * 4.3.1.3.5). An IN packet longer than the buffer has left is DataOverrun
 * (condition code 8, Table 4-7): the TD retired with the ED halted, what
 * fits written; the controller sends no handshake, so the device keeps its
 * toggle and its data for a retry. Answers the packets moved, 0 for a NAK.
 */
static UCHAR InPkt[2048];

static ULONG GtdRun(ULONG *Ed, ULONG *T, ULONG Phys, ULONG Budget)
{
    ULONG ep = (Ed[0] >> 7) & 0xF;
    ULONG mps = (Ed[0] >> 16) & 0x7FF;
    ULONG d = (Ed[0] >> 11) & 3;
    ULONG used = 0;

    if (d == 0 || d == 3) {
        d = (T[0] >> 19) & 3;           /* 00 SETUP, 01 OUT, 10 IN */
    }
    while (used < Budget) {
        ULONG dt = (T[0] & 0x02000000UL) ? ((T[0] >> 24) & 1) : ((Ed[2] >> 1) & 1);
        ULONG left = T[1] ? T[3] - T[1] + 1 : 0;
        ULONG len = (left < mps) ? left : mps;
        UCHAR *buf = (T[1] != 0) ? (UCHAR *)Map(T[1]) : NULL;
        long got;

        if (T[1] != 0 && buf == NULL) {
            /* a buffer of nobody's: the controller's UnrecoverableError */
            S.IntSts |= INT_UE;
            return used;
        }
        if (d == 0) {
            DevSetup(buf, dt);
            got = (long)len;
        } else if (d == 1) {
            got = DevOut(ep, buf, len, dt);
        } else {
            got = DevIn(ep, InPkt, mps, dt);
            if (got > 0) {
                memcpy(buf, InPkt, ((ULONG)got < left) ? (ULONG)got : left);
            }
        }
        if (got == NAK) {
            return used;
        }
        used++;
        if (got == STALL) {
            Retire(Ed, T, Phys, CC_STALL, (Ed[2] >> 1) & 1);
            return used;
        }
        if (d == 2 && (ULONG)got > left) {
            DevEp[ep].Tog ^= 1;
            DevEp[ep].SrcPos -= (ULONG)got;
            DevEp[ep].Packets--;
            Babbles++;
            Retire(Ed, T, Phys, CC_DATAOVERRUN, (Ed[2] >> 1) & 1);
            return used;
        }
        /* a good packet: ConditionCode NoError and ErrorCount 0 written at
           once, before the TD is retired, T written 1x with the next
           toggle */
        T[0] = (T[0] & ~0xFF000000UL) | (CC_NOERROR << 28) | 0x02000000UL | ((dt ^ 1) << 24);
        T[1] = ((ULONG)got == left) ? 0 : T[1] + (ULONG)got;
        if (d == 2 && (ULONG)got < len) {
            Retire(Ed, T, Phys, (T[0] & TD_ROUNDING) ? CC_NOERROR : CC_DATAUNDERRUN, dt ^ 1);
            return used;
        }
        if (T[1] == 0) {
            Retire(Ed, T, Phys, CC_NOERROR, dt ^ 1);
            return used;
        }
    }
    return used;
}

/*
 * One isochronous TD in this frame (section 4.3.2): the relative frame
 * number R, HcFmNumber less StartingFrame (dword 0, bits 15:0) as a signed
 * 16-bit value; before the TD nothing, past its FrameCount (bits 26:24)
 * the TD retired DataOverrun with its packets untouched; otherwise packet
 * R moved, from its PSW's offset (bit 12 the page: BufferPage0's or
 * BufferEnd's) to the next packet's offset less one, or to BufferEnd for
 * the last, its PSW written with its condition code and, for an IN, the
 * bytes received, DataUnderrun for a short one (section 4.3.2.3), and the
 * TD retired after its last packet. Answers TRUE when a TD was retired
 * with nothing moved, so that the next is tried in the same frame.
 */
static USHORT *Psw(ULONG *T, ULONG R0)
{
    return (USHORT *)&T[4 + R0 / 2] + (R0 & 1);
}

static ULONG IsoAddr(ULONG *T, ULONG Off)
{
    return ((Off & 0x1000) ? (T[3] & ~0xFFFUL) : (T[1] & ~0xFFFUL)) + (Off & 0xFFF);
}

static int ItdRun(ULONG *Ed, ULONG *T, ULONG Phys)
{
    ULONG ep = (Ed[0] >> 7) & 0xF;
    int in = ((Ed[0] >> 11) & 3) == 2;
    ULONG fc = (T[0] >> 24) & 7;
    short r = (short)(USHORT)((S.FrameNo & 0xFFFF) - (T[0] & 0xFFFF));
    ULONG a, b, size;
    UCHAR *buf;
    DEVEP *e = &DevEp[ep];

    if (r < 0) {
        return 0;
    }
    if ((ULONG)r > fc) {
        Retire(Ed, T, Phys, CC_DATAOVERRUN, (Ed[2] >> 1) & 1);
        Ed[2] &= ~(ULONG)ED_HALTED;     /* an isochronous TD's error does not halt its ED */
        return 1;
    }
    a = IsoAddr(T, *Psw(T, r) & 0x1FFF);
    b = ((ULONG)r < fc) ? IsoAddr(T, *Psw(T, r + 1) & 0x1FFF) - 1 : T[3];
    size = b - a + 1;
    buf = (UCHAR *)Map(a);
    if (buf == NULL) {
        S.IntSts |= INT_UE;
        return 0;
    }
    if (in) {
        ULONG n = (e->IsoInNext < 8) ? e->IsoIn[e->IsoInNext++] : 0;
        if (n > size) {
            memcpy(buf, e->Src + e->SrcPos, size);
            e->SrcPos += n;
            *Psw(T, r) = (USHORT)((CC_DATAOVERRUN << 12) | size);
        } else {
            memcpy(buf, e->Src + e->SrcPos, n);
            e->SrcPos += n;
            *Psw(T, r) = (USHORT)((((n < size) ? CC_DATAUNDERRUN : CC_NOERROR) << 12) | n);
        }
    } else {
        if (e->IsoOutCount < 8) {
            e->IsoOut[e->IsoOutCount++] = size;
        }
        if (e->SinkLen + size <= sizeof(e->Sink)) {
            memcpy(e->Sink + e->SinkLen, buf, size);
            e->SinkLen += size;
        }
        *Psw(T, r) = (USHORT)(CC_NOERROR << 12);
    }
    if (e->Packets < 8) {
        e->IsoAt[e->Packets] = S.FrameNo;
    }
    e->Packets++;
    if ((ULONG)r == fc) {
        Retire(Ed, T, Phys, CC_NOERROR, (Ed[2] >> 1) & 1);
    }
    return 0;
}

/* an ED's TDs in this frame (section 6.4.4): none when sKip is set, the ED
   halted or HeadP equal to TailP; answers TRUE when a TD was there */
static int EdRun(ULONG *Ed, ULONG Budget)
{
    int work = 0;
    ULONG used = 0;

    if (Ed[0] & ED_SKIP) {
        return 0;
    }
    while (used < Budget && !(Ed[2] & ED_HALTED) && (Ed[2] & ~0xFUL) != (Ed[1] & ~0xFUL)) {
        ULONG phys = Ed[2] & ~0xFUL;
        ULONG *t = W(phys);
        ULONG n;

        if (t == NULL) {
            S.IntSts |= INT_UE;
            break;
        }
        work = 1;
        if (Ed[0] & ED_ISO) {
            if (!ItdRun(Ed, t, phys)) {
                break;
            }
            continue;
        }
        n = GtdRun(Ed, t, phys, Budget - used);
        if (n == 0) {
            break;
        }
        used += n;
    }
    return work;
}

/* a control or bulk list from its head register: its filled bit cleared
   when a pass finds no TD on it (section 6.4.2) */
static void ListRun(ULONG Head, ULONG Bit)
{
    ULONG p = Head;
    int work = 0;
    int steps = 0;

    while (p != 0 && steps++ < MAX_STEPS) {
        ULONG *ed = W(p);

        if (ed == NULL) {
            break;
        }
        if (EdRun(ed, PerFrame)) {
            work = 1;
        }
        p = ed[3] & ~0xFUL;
    }
    if (!work) {
        S.Filled &= ~Bit;
    }
}

/*
 * One frame, in USBOPERATIONAL only (section 6.4): the periodic list from
 * HccaInterruptTable entry (frame mod 32), one packet per interrupt ED,
 * isochronous EDs only with IsochronousEnable (HcControl bit 3); then the
 * control and bulk lists, each with its enable and its filled bit; at the
 * frame's end HccaFrameNumber written, and the done queue written to
 * HccaDoneHead when the counter has reached 0 and WritebackDoneHead is
 * clear, which then sets it (sections 4.4.2.3, 6.4.4.5).
 */
static void Frame(void)
{
    OHC *o = OHCP(Hc);
    ULONG ctl = S.Ctl;

    if (o == NULL || (ctl & CTL_HCFS_MASK) != CTL_HCFS_OPER) {
        return;
    }
    if (ctl & CTL_PLE) {
        ULONG p = o->Hcca[S.FrameNo & 31] & ~0xFUL;
        int steps = 0;

        while (p != 0 && steps++ < MAX_STEPS) {
            ULONG *ed = W(p);

            if (ed == NULL) {
                break;
            }
            if (!(ed[0] & ED_ISO) || (ctl & CTL_IE)) {
                if (!(ed[0] & ED_SKIP)) {
                    PeriodicVisits[(ed[0] >> 7) & 0xF]++;
                }
                EdRun(ed, 1);
            }
            p = ed[3] & ~0xFUL;
        }
    }
    if ((ctl & CTL_CLE) && (S.Filled & CS_CLF)) {
        ListRun(S.Reg[OR_CTRLHEAD / 4], CS_CLF);
    }
    if ((ctl & CTL_BLE) && (S.Filled & CS_BLF)) {
        ListRun(S.Reg[OR_BULKHEAD / 4], CS_BLF);
    }
    o->Hcca[32] = (S.FrameNo + 1) & 0xFFFF;
    if (S.DoneHead != 0 && S.Dqic == 0 && !(S.IntSts & INT_WDH)) {
        o->Hcca[33] = S.DoneHead;
        S.DoneHead = 0;
        S.IntSts |= INT_WDH;
        S.Dqic = 7;
    } else if (S.Dqic != 7 && S.Dqic != 0) {
        S.Dqic--;
    }
    S.FrameNo++;
}

/* the runner: a frame at each millisecond of a wait of the core's */
static void SchedHook(RDCU_HOST *h, void *c)
{
    (void)h;
    (void)c;
    Frame();
}

static ULONG Completed;

static void SDone(USB_XFER *X)
{
    (void)X;
    Completed++;
}

/* frames, each a millisecond followed by the deferred run, as the
   host's tick */
static void Frames(ULONG N)
{
    while (N-- > 0) {
        Frame();
        FhSetClock(RdcuSvcClockMs() + 1);
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        FhSetContext(FH_CTX_WORK);
    }
}

/* one that did not end is cancelled and its callback run, so that its
   checks fail and the case goes on to use the request again */
static void RunUntil(USB_XFER *X, ULONG Max)
{
    while (X->Busy && Max-- > 0) {
        Frames(1);
    }
    if (X->Busy) {
        UsbCancelPipe(X->Pipe);
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        FhSetContext(FH_CTX_WORK);
    }
}

/* ---- Devices and pipes ------------------------------------------------- */

static USB_DEV *D;

/* a fresh controller started on the model, its device on root port 1 in
   the shared layer's first slot; work context */
static void Machine(const char *Name)
{
    Fresh(Name);
    memset(&S, 0, sizeof(S));
    S.Reg[OR_FMINTERVAL / 4] = 0x27782EDFUL;   /* HcFmInterval as after reset */
    S.Dqic = 7;
    FhRegRead = SRead;
    FhRegWrite = SWrite;
    Host.WaitHook = SchedHook;
    UsbLogTap = Tap;
    NLines = 0;
    memset(DevEp, 0, sizeof(DevEp));
    memset(PeriodicVisits, 0, sizeof(PeriodicVisits));
    memset(Mem, 0, sizeof(Mem));
    ToggleBad = 0;
    Babbles = 0;
    Setups = 0;
    DevConfig = 0;
    PerFrame = 16;
    Completed = 0;
    CHECK(DoStart() == RDCU_OK && Hc->Running, "the start succeeds");
    D = HsDev(Hc, 0);
    D->Hc = Hc;
    D->InUse = 1;
    D->Address = 1;
    D->Ep0.Dev = D;
    D->Speed = USB_SPEED_FULL;
}

static void Unmachine(void)
{
    Host.WaitHook = NULL;
    UsbLogTap = NULL;
    CHECK(DoStop() == RDCU_TRUE, "stopped, proven");
    CloseRelease();
    CHECK(FhDmaLive == 0, "released, every page back");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* an endpoint opened on the core alone, as the old suite did (its
   bInterval and speed as given, not as an endpoint descriptor clamps
   them) */
static int RawOpen(USB_PIPE *P, UCHAR Type, UCHAR Ep, UCHAR In, UCHAR Interval, USHORT Mps, UCHAR Speed)
{
    int r;

    memset(P, 0, sizeof(*P));
    P->Dev = D;
    P->Type = Type;
    P->Endpoint = Ep;
    P->DirIn = In;
    P->Interval = Interval;
    P->MaxPacket = Mps;
    P->Mult = 1;
    D->Speed = Speed;
    FhSetContext(FH_CTX_WORK);
    r = Hc->Ops->PipeOpen(P);
    if (r == USB_OK) {
        P->Opened = 1;
    }
    return r;
}

static void Open(USB_PIPE *P, UCHAR Ep, UCHAR Interval, UCHAR Speed)
{
    CHECK(RawOpen(P, USB_EP_INTERRUPT, Ep, 1, Interval, 8, Speed) == USB_OK && P->HcPriv != NULL,
          "an interrupt endpoint opened");
}

static void RawClose(USB_PIPE *P)
{
    FhSetContext(FH_CTX_WORK);
    Hc->Ops->PipeClose(P);
    P->Opened = 0;
}

static ULONG PhysOf(USB_PIPE *P)
{
    return ((OED *)P->HcPriv)->EdPhys;
}

/* an endpoint opened through the shared layer from its descriptor */
static void PipeOf(USB_PIPE *P, UCHAR Type, UCHAR Ep, UCHAR In, USHORT Mps, UCHAR Interval)
{
    UCHAR ep[7];

    ep[0] = 7;
    ep[1] = 5;
    ep[2] = (UCHAR)(Ep | (In ? 0x80 : 0));
    ep[3] = Type == USB_EP_CONTROL ? 0 : Type == USB_EP_ISOCH ? 1 : Type == USB_EP_BULK ? 2 : 3;
    ep[4] = (UCHAR)(Mps & 0xFF);
    ep[5] = (UCHAR)(Mps >> 8);
    ep[6] = Interval;
    memset(P, 0, sizeof(*P));
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbOpenPipe(D, P, ep) == USB_OK && P->HcPriv != NULL, "opened");
}

static void ClosePipe(USB_PIPE *P)
{
    FhSetContext(FH_CTX_WORK);
    UsbClosePipe(P);
}

static int SubmitOn(USB_XFER *X, USB_PIPE *P, ULONG Off, ULONG Len, UCHAR In)
{
    memset(X, 0, sizeof(*X));
    X->Pipe = P;
    X->Phys = BUF_PHYS + Off;
    X->Buf = Mem + Off;
    X->Length = Len;
    X->DirIn = In;
    X->Complete = SDone;
    FhSetContext(FH_CTX_WORK);
    return UsbSubmit(X);
}

#define SETUP_OFF   0xF000UL

static int ControlOn(USB_XFER *X, USB_PIPE *P, const UCHAR *Req, ULONG Off, UCHAR In)
{
    memcpy(Mem + SETUP_OFF, Req, 8);
    memset(X, 0, sizeof(*X));
    X->Pipe = P;
    X->Phys = BUF_PHYS + Off;
    X->Buf = Mem + Off;
    X->Length = Req[6] | ((ULONG)Req[7] << 8);
    X->SetupPhys = BUF_PHYS + SETUP_OFF;
    X->Setup = Mem + SETUP_OFF;
    X->DirIn = In;
    X->Complete = SDone;
    FhSetContext(FH_CTX_WORK);
    return UsbSubmit(X);
}

/* ---- The tree (record 0021) -------------------------------------------- */

static const UCHAR In[] =      { 1, 2, 3, 4, 7, 8, 10, 16, 31, 32, 33, 255, 0 };
static const ULONG Periods[] = { 1, 2, 2, 4, 4, 8,  8, 16, 16, 32, 32,  32, 1 };
#define NIN     (sizeof(In) / sizeof(In[0]))

static void Intervals(void)
{
    static USB_PIPE p[NIN];
    static USB_PIPE iso;
    ULONG i;
    char what[80];

    Machine("intervals, full and low speed");
    CheckWhole(0);
    for (i = 0; i < NIN; i++) {
        Open(&p[i], (UCHAR)(i + 1), In[i], (UCHAR)((i & 1) ? USB_SPEED_LOW : USB_SPEED_FULL));
    }
    CHECK(RawOpen(&iso, USB_EP_ISOCH, 14, 1, 1, 192, USB_SPEED_FULL) == USB_OK, "an isochronous endpoint opened");
    CheckWhole(1);
    for (i = 0; i < NIN; i++) {
        sprintf(what, "bInterval %u", In[i]);
        CheckPeriod(what, PhysOf(&p[i]), Periods[i]);
    }

    Case = "closes, a cancel and a reset";
    FhSetContext(FH_CTX_WORK);
    Hc->Ops->Cancel(&p[5]);
    CheckWhole(1);
    CheckPeriod("after a cancel", PhysOf(&p[5]), Periods[5]);
    CHECK(Hc->Ops->PipeReset(&p[9]) == USB_OK, "reset");
    CheckWhole(1);
    CheckPeriod("after a reset", PhysOf(&p[9]), Periods[9]);
    for (i = 0; i < NIN; i += 2) {
        ULONG phys = PhysOf(&p[i]);
        ULONG f;
        int gone = 1;
        ULONG j;

        RawClose(&p[i]);
        CheckWhole(1);
        for (f = 0; f < 32; f++) {
            if (Reached(f, phys)) {
                gone = 0;
            }
        }
        CHECK(gone && p[i].HcPriv == NULL, "a closed endpoint reached in no entry");
        for (j = 1; j < NIN; j += 2) {
            sprintf(what, "bInterval %u, after a close", In[j]);
            CheckPeriod(what, PhysOf(&p[j]), Periods[j]);
        }
    }
    for (i = NIN - 2; i < NIN; i -= 2) {
        RawClose(&p[i]);
        CheckWhole(1);
    }
    RawClose(&iso);
    CheckWhole(0);
    {
        OHC *o = OHCP(Hc);
        ULONG s, sum = 0;

        for (s = 0; s < USB_SCHED_FRAMES; s++) {
            sum += o->Load[s];
        }
        CHECK(sum == 0, "the load table empty after the last close");
    }
    Unmachine();
}

static void Spread(void)
{
    static USB_PIPE p[8];
    int phase[8];
    ULONG i, j;
    int distinct = 1;

    Machine("eight endpoints of 8 ms");
    for (i = 0; i < 8; i++) {
        Open(&p[i], (UCHAR)(i + 1), 10, USB_SPEED_FULL);
    }
    for (i = 0; i < 8; i++) {
        phase[i] = CheckPeriod("bInterval 10", PhysOf(&p[i]), 8);
        for (j = 0; j < i; j++) {
            if (phase[i] < 0 || phase[i] == phase[j]) {
                distinct = 0;
            }
        }
    }
    CHECK(distinct, "eight different phases");
    for (i = 0; i < 8; i++) {
        RawClose(&p[i]);
    }
    CheckWhole(0);
    Unmachine();
}

/* ---- The periodic budget (record 0022) --------------------------------- */

static ULONG LoadSum(void)
{
    ULONG s, sum = 0;

    for (s = 0; s < USB_SCHED_FRAMES; s++) {
        sum += OHCP(Hc)->Load[s];
    }
    return sum;
}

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

    Machine("the frame's budget");
    for (i = 0; i < 14; i++) {
        r = RawOpen(&p[i], USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 1, 64, USB_SPEED_FULL);
        CHECK(r == USB_OK, "a 64-byte interrupt endpoint of 1 ms admitted");
        node[i] = (UCHAR)((r == USB_OK) ? ((OED *)p[i].HcPriv)->Node : 0xFF);
    }
    CHECK(OHCP(Hc)->Load[0] == 14 * 60231UL && OHCP(Hc)->Load[31] == 14 * 60231UL,
          "every frame slot charged 14 * 60,231 ns");
    memcpy(copy, OHCP(Hc)->Load, sizeof(copy));
    NLines = 0;
    r = RawOpen(&p[14], USB_EP_INTERRUPT, 15, 1, 1, 64, USB_SPEED_FULL);
    CHECK(r == USB_ERR_NOBW && p[14].HcPriv == NULL, "the fifteenth refused, USB_ERR_NOBW, no head");
    CHECK(Logged("OHCI: device 0 endpoint 8f: no periodic bandwidth; refused") == 1, "one line logged");
    CHECK(memcmp(copy, OHCP(Hc)->Load, sizeof(copy)) == 0, "nothing charged");
    for (i = 0; i < 14; i++) {
        CHECK(p[i].HcPriv != NULL && ((OED *)p[i].HcPriv)->Node == node[i], "nothing moved");
    }
    CheckWhole(0);
    /* a 64-byte endpoint of 32 ms is refused as well: every frame is full */
    CHECK(RawOpen(&p[14], USB_EP_INTERRUPT, 15, 1, 32, 64, USB_SPEED_FULL) == USB_ERR_NOBW, "at 32 ms too");
    /* a smaller one still fits: 56,766 ns left, an 8-byte one takes 16,540 */
    CHECK(RawOpen(&p[14], USB_EP_INTERRUPT, 15, 1, 1, 8, USB_SPEED_FULL) == USB_OK, "an 8-byte endpoint fits in what is left");
    RawClose(&p[14]);

    Case = "a hub's status endpoint";
    D->IsHub = 1;
    NLines = 0;
    r = RawOpen(&p[15], USB_EP_INTERRUPT, 1, 1, 1, 64, USB_SPEED_FULL);
    CHECK(r == USB_OK && p[15].HcPriv != NULL, "placed over the budget");
    CHECK(Logged("a hub's status endpoint, placed over the budget") == 1, "with one line logged");
    CHECK(OHCP(Hc)->Load[0] == 15 * 60231UL, "and charged");
    if (p[15].HcPriv != NULL) {
        CheckPeriod("the hub's status endpoint", ((OED *)p[15].HcPriv)->EdPhys, 1);
    }
    D->IsHub = 0;
    CHECK(RawOpen(&p[14], USB_EP_INTERRUPT, 15, 1, 1, 8, USB_SPEED_FULL) == USB_ERR_NOBW,
          "the 8-byte endpoint that fitted before now refused: the overcommit goes no further");
    RawClose(&p[15]);

    Case = "a close gives the time back";
    RawClose(&p[3]);
    r = RawOpen(&p[14], USB_EP_INTERRUPT, 15, 1, 1, 64, USB_SPEED_FULL);
    CHECK(r == USB_OK, "the refused endpoint admitted after a close");
    for (i = 0; i < 15; i++) {
        if (i != 3) {
            RawClose(&p[i]);
        }
    }
    CHECK(LoadSum() == 0, "the load table empty after the last close");
    CheckWhole(0);

    Case = "isochronous endpoints charged in every frame";
    r = RawOpen(&iso[0], USB_EP_ISOCH, 1, 1, 1, 1023, USB_SPEED_FULL);
    CHECK(r == USB_OK, "a 1,023-byte isochronous IN admitted");
    CHECK(OHCP(Hc)->Load[0] == 806159UL && OHCP(Hc)->Load[17] == 806159UL, "805,159 + 1,000 ns in every slot");
    NLines = 0;
    r = RawOpen(&iso[1], USB_EP_ISOCH, 2, 0, 1, 1023, USB_SPEED_FULL);
    CHECK(r == USB_ERR_NOBW && iso[1].HcPriv == NULL, "a second refused");
    CHECK(Logged("endpoint 02: no periodic bandwidth; refused") == 1, "one line logged");
    CHECK(RawOpen(&p[0], USB_EP_INTERRUPT, 3, 1, 1, 64, USB_SPEED_FULL) == USB_OK,
          "a 64-byte interrupt endpoint beside it: 866,390 ns");
    CHECK(RawOpen(&p[1], USB_EP_INTERRUPT, 4, 1, 1, 64, USB_SPEED_FULL) == USB_ERR_NOBW, "a second refused: 926,621 ns");
    RawClose(&p[0]);
    RawClose(&iso[0]);
    CHECK(LoadSum() == 0, "the isochronous charge given back");
    r = RawOpen(&iso[1], USB_EP_ISOCH, 2, 0, 1, 1023, USB_SPEED_FULL);
    CHECK(r == USB_OK, "the refused one admitted after the close");
    RawClose(&iso[1]);
    CHECK(LoadSum() == 0, "the load table empty");
    Unmachine();
}

/* ---- The controller's execution of the schedule (task 3.3) ------------- */

/* the start: operational, the lists enabled and their heads in place, and
   frames run with nothing retired on an empty schedule */
static void StartCase(void)
{
    OHC *o;

    Machine("the start");
    o = OHCP(Hc);
    CHECK((S.Ctl & CTL_HCFS_MASK) == CTL_HCFS_OPER, "USBOPERATIONAL");
    CHECK((S.Ctl & (CTL_PLE | CTL_IE | CTL_CLE | CTL_BLE)) == (CTL_PLE | CTL_IE | CTL_CLE | CTL_BLE),
          "the periodic, isochronous, control and bulk lists enabled");
    CHECK(S.Reg[OR_HCCA / 4] == o->HccaPhys && (o->HccaPhys & 0xFF) == 0, "HcHCCA, 256-byte aligned (section 7.2.1)");
    CHECK(S.Reg[OR_CTRLHEAD / 4] == o->Head[1].EdPhys && S.Reg[OR_BULKHEAD / 4] == o->Head[2].EdPhys,
          "the control and bulk heads");
    S.FrameNo = 0;
    Frames(40);
    CHECK(S.FrameNo == 40 && o->Hcca[32] == 40, "frames run, HccaFrameNumber written");
    CHECK(S.DoneHead == 0 && !(S.IntSts & INT_WDH), "an empty schedule retires nothing");
    CHECK(!Hc->Failed, "nothing failed");
    Unmachine();
}

/* control transfers on a control endpoint of max packet 8 (USB 2.0,
   section 8.5.3) */
static void Control(void)
{
    static USB_PIPE ep0;
    static USB_XFER x;
    static const UCHAR getdev[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    static const UCHAR getlong[8] = { 0x80, 6, 0, 1, 0, 0, 64, 0 };
    static const UCHAR setcfg[8] = { 0x00, 9, 1, 0, 0, 0, 0, 0 };
    static const UCHAR unknown[8] = { 0xC0, 0xFF, 0, 0, 0, 0, 8, 0 };
    UCHAR *data = Mem + 0x1000;

    Machine("a control IN with a data stage");
    PipeOf(&ep0, USB_EP_CONTROL, 0, 0, 8, 0);
    memset(data, 0xEE, 64);
    CHECK(ControlOn(&x, &ep0, getdev, 0x1000, 1) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 18 && Completed == 1, "USB_OK, 18 bytes, its callback once");
    CHECK(memcmp(data, SDevDesc, 18) == 0 && data[18] == 0xEE, "the descriptor, nothing past it");
    CHECK(Setups == 1 && memcmp(SetupPkt, getdev, 8) == 0, "one SETUP, the request's 8 bytes");
    CHECK(DevEp[0].Packets == 4, "three data packets of 8, 8 and 2, then the status stage");
    CHECK(ToggleBad == 0, "SETUP DATA0, the data from DATA1, the status DATA1");
    Frames(4);
    CHECK(Completed == 1, "completed once");

    Case = "a control IN answered short";
    memset(data, 0xEE, 64);
    CHECK(ControlOn(&x, &ep0, getlong, 0x1000, 1) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 18 && Completed == 2,
          "a short data stage ends it with no error, 18 bytes (bufferRounding)");
    CHECK(memcmp(data, SDevDesc, 18) == 0 && data[18] == 0xEE, "the descriptor");
    CHECK(ToggleBad == 0, "the status stage after the short packet, DATA1");

    Case = "a control OUT with no data stage";
    CHECK(ControlOn(&x, &ep0, setcfg, 0, 0) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 0 && Completed == 3, "USB_OK, no data, its callback once");
    CHECK(DevConfig == 1 && memcmp(SetupPkt, setcfg, 8) == 0, "the device configured");
    CHECK(ToggleBad == 0, "the status stage an IN of DATA1");

    Case = "a control request the device does not support";
    CHECK(ControlOn(&x, &ep0, unknown, 0x1000, 1) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_ERR_STALL && Completed == 4, "USB_ERR_STALL, the device's protocol stall");
    CHECK(DevEp[0].Stall, "the device still stalls endpoint 0 until a SETUP");
    memset(data, 0xEE, 64);
    CHECK(ControlOn(&x, &ep0, getdev, 0x1000, 1) == USB_OK, "the next transfer submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 18 && Completed == 5,
          "the next transfer completes: its SETUP clears the stall, the halted ED's head moved past");
    CHECK(memcmp(data, SDevDesc, 18) == 0 && ToggleBad == 0, "the descriptor, the toggles right");
    ClosePipe(&ep0);
    Unmachine();
}

/* bulk IN and OUT, max packet 64, the data toggle carried from one
   transfer to the next in the ED's toggleCarry (section 4.2.1) */
static void Bulk(void)
{
    static USB_PIPE in, out;
    static USB_XFER x;
    ULONG i;
    UCHAR *ibuf = Mem + 0x2000;
    UCHAR *obuf = Mem + 0x3000;
    OED *q;

    Machine("a bulk IN ending in a short packet");
    PipeOf(&in, USB_EP_BULK, 1, 1, 64, 0);
    PipeOf(&out, USB_EP_BULK, 2, 0, 64, 0);
    for (i = 0; i < sizeof(DevEp[1].Src); i++) {
        DevEp[1].Src[i] = (UCHAR)(i * 7 + 1);
    }
    DevEp[1].SrcLen = 150;
    memset(ibuf, 0xEE, 512);
    CHECK(SubmitOn(&x, &in, 0x2000, 512, 1) == USB_OK, "submitted, 512 bytes of room");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 150 && Completed == 1,
          "64, 64 and 22: USB_OK, 150 bytes, its callback once");
    CHECK(memcmp(ibuf, DevEp[1].Src, 150) == 0 && ibuf[150] == 0xEE, "the bytes, nothing past them");
    q = (OED *)in.HcPriv;
    CHECK(((q->Ed[2] >> 1) & 1) == 1, "toggleCarry DATA1 after three packets");

    Case = "a second bulk IN, its toggle from the carry";
    DevEp[1].SrcLen = 150 + 128;
    CHECK(SubmitOn(&x, &in, 0x2000, 128, 1) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 128 && Completed == 2, "two full packets");
    CHECK(memcmp(ibuf, DevEp[1].Src + 150, 128) == 0, "the bytes");
    CHECK(ToggleBad == 0, "DATA1, DATA0 after the first transfer's DATA0, DATA1, DATA0");

    Case = "bulk OUT";
    for (i = 0; i < 512; i++) {
        obuf[i] = (UCHAR)(i * 3 + 5);
    }
    CHECK(SubmitOn(&x, &out, 0x3000, 200, 0) == USB_OK, "submitted, 200 bytes");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 200 && Completed == 3, "USB_OK, 200 bytes");
    CHECK(DevEp[2].SinkLen == 200 && memcmp(DevEp[2].Sink, obuf, 200) == 0 && DevEp[2].Packets == 4,
          "64, 64, 64 and 8 bytes received");
    CHECK(SubmitOn(&x, &out, 0x3000 + 200, 64, 0) == USB_OK, "a second submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 64 && Completed == 4, "USB_OK, 64 bytes");
    CHECK(DevEp[2].SinkLen == 264 && memcmp(DevEp[2].Sink, obuf, 264) == 0, "every byte in order");
    CHECK(ToggleBad == 0, "its packet DATA0 after the first transfer's four");

    Case = "a bulk IN given a packet longer than its buffer left";
    DevEp[1].SrcLen = 150 + 128 + 128;
    memset(ibuf, 0xEE, 512);
    Babbles = 0;
    CHECK(SubmitOn(&x, &in, 0x2000, 100, 1) == USB_OK, "submitted, 100 bytes of room");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_ERR_BABBLE && Completed == 5,
          "64 bytes, then 64 into the 36 left: DataOverrun, USB_ERR_BABBLE, its callback once");
    CHECK(Babbles == 1 && memcmp(ibuf, DevEp[1].Src + 278, 100) == 0 && ibuf[100] == 0xEE,
          "the device's whole packet, what fits written, nothing past the buffer");

    Case = "a bulk IN stalled";
    FhSetContext(FH_CTX_WORK);
    CHECK(Hc->Ops->PipeReset(&in) == USB_OK, "the pipe reset after the babble");
    in.Halted = 0;
    DevEp[1].Stall = 1;
    CHECK(SubmitOn(&x, &in, 0x2000, 64, 1) == USB_OK, "submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_ERR_STALL && in.Halted && Completed == 6, "USB_ERR_STALL, the pipe halted");
    ClosePipe(&in);
    ClosePipe(&out);
    Unmachine();
}

/* an interrupt IN polled again and again: one transaction each frame its
   ED is reached (section 6.4.4), the device NAKing until it has data, each
   report in its own transfer with the toggle carried */
static void Interrupt(void)
{
    static USB_PIPE p;
    static USB_XFER x;
    ULONG i, k;
    UCHAR *buf = Mem + 0x4000;

    Machine("an interrupt IN polled");
    PipeOf(&p, USB_EP_INTERRUPT, 3, 1, 8, 4);
    for (i = 0; i < 24; i++) {
        DevEp[3].Src[i] = (UCHAR)(0xA0 + i);
    }
    DevEp[3].NakWhenEmpty = 1;
    DevEp[3].NakLeft = 6;
    CHECK(SubmitOn(&x, &p, 0x4000, 8, 1) == USB_OK, "submitted");
    memset(PeriodicVisits, 0, sizeof(PeriodicVisits));
    Frames(32);
    CHECK(PeriodicVisits[3] == 8, "reached in 8 of 32 frames: bInterval 4");
    CHECK(x.Busy && Completed == 0, "NAKed: still outstanding");
    for (k = 0; k < 3; k++) {
        if (!x.Busy) {
            CHECK(SubmitOn(&x, &p, 0x4000, 8, 1) == USB_OK, "submitted again");
        }
        DevEp[3].SrcLen = 8 * (k + 1);
        RunUntil(&x, 8);
        CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 8 && Completed == k + 1, "a report of 8 bytes");
        CHECK(memcmp(buf, DevEp[3].Src + 8 * k, 8) == 0, "its bytes");
    }
    CHECK(ToggleBad == 0, "DATA0, DATA1, DATA0");
    ClosePipe(&p);
    Unmachine();
}

/* isochronous IN and OUT (section 4.3.2): packets in consecutive frames
   from the transfer's frame, each packet's length and condition from its
   PSW */
static void Isochronous(void)
{
    static USB_PIPE in, out;
    static USB_XFER x;
    static USB_ISO_PACKET pk[4];
    static const ULONG got[4] = { 192, 100, 192, 0 };
    ULONG i, off;
    UCHAR *buf = Mem + 0x5000;

    Machine("an isochronous IN");
    PipeOf(&in, USB_EP_ISOCH, 4, 1, 192, 1);
    PipeOf(&out, USB_EP_ISOCH, 5, 0, 192, 1);
    for (i = 0; i < 1024; i++) {
        DevEp[4].Src[i] = (UCHAR)(i ^ 0x5A);
    }
    for (i = 0; i < 4; i++) {
        DevEp[4].IsoIn[i] = got[i];
        pk[i].Offset = i * 192;
        pk[i].Length = 192;
    }
    memset(buf, 0xEE, 1024);
    memset(&x, 0, sizeof(x));
    x.Pipe = &in;
    x.Phys = BUF_PHYS + 0x5000;
    x.Buf = buf;
    x.Length = 4 * 192;
    x.DirIn = 1;
    x.Iso = pk;
    x.IsoCount = 4;
    x.Complete = SDone;
    Frames(3);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted, four packets");
    RunUntil(&x, 40);
    CHECK(!x.Busy && x.Status == USB_OK && Completed == 1, "completed, its callback once");
    CHECK(DevEp[4].Packets == 4, "four packets");
    CHECK(DevEp[4].IsoAt[0] == x.IsoFrame && DevEp[4].IsoAt[1] == x.IsoFrame + 1 &&
          DevEp[4].IsoAt[2] == x.IsoFrame + 2 && DevEp[4].IsoAt[3] == x.IsoFrame + 3,
          "one a frame, in consecutive frames from the transfer's frame");
    CHECK(x.Actual == 484, "484 bytes in all");
    off = 0;
    for (i = 0; i < 4; i++) {
        CHECK(pk[i].Status == USB_OK && pk[i].Actual == got[i], "each packet's length from its PSW, short ones no error");
        CHECK(memcmp(buf + i * 192, DevEp[4].Src + off, got[i]) == 0, "each packet's bytes at its offset");
        off += got[i];
    }
    CHECK(buf[192 + 100] == 0xEE, "nothing past a short packet");

    Case = "an isochronous OUT";
    for (i = 0; i < 1024; i++) {
        buf[i] = (UCHAR)(i * 11);
    }
    pk[0].Offset = 0;   pk[0].Length = 100;
    pk[1].Offset = 100; pk[1].Length = 50;
    pk[2].Offset = 150; pk[2].Length = 192;
    memset(&x, 0, sizeof(x));
    x.Pipe = &out;
    x.Phys = BUF_PHYS + 0x5000;
    x.Buf = buf;
    x.Length = 342;
    x.Iso = pk;
    x.IsoCount = 3;
    x.Complete = SDone;
    CHECK(UsbSubmit(&x) == USB_OK, "submitted, three packets");
    RunUntil(&x, 40);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 342 && Completed == 2, "completed, 342 bytes");
    CHECK(DevEp[5].IsoOutCount == 3 && DevEp[5].IsoOut[0] == 100 && DevEp[5].IsoOut[1] == 50 &&
          DevEp[5].IsoOut[2] == 192, "packets of 100, 50 and 192 bytes, each from its offset");
    CHECK(DevEp[5].SinkLen == 342 && memcmp(DevEp[5].Sink, buf, 342) == 0, "the bytes");
    for (i = 0; i < 3; i++) {
        CHECK(pk[i].Status == USB_OK && pk[i].Actual == pk[i].Length, "each packet sent whole");
    }
    ClosePipe(&in);
    ClosePipe(&out);
    Unmachine();
}

/* one isochronous IN pipe at a full-speed bInterval of 1, its device
   answering whole 192-byte packets, three frames run, and the frame now */
static ULONG IsoIn(const char *Name, USB_PIPE *in)
{
    ULONG now, uf, i;

    Machine(Name);
    PipeOf(in, USB_EP_ISOCH, 4, 1, 192, 1);
    for (i = 0; i < 1024; i++) {
        DevEp[4].Src[i] = (UCHAR)(i * 3 + 1);
    }
    for (i = 0; i < 4; i++) {
        DevEp[4].IsoIn[i] = 192;
    }
    Frames(3);
    CHECK(UsbFrame(Hc, &now, &uf) == USB_OK && uf == USB_NO_UFRAME, "the frame now read");
    return now;
}

static void IsoXfer(USB_XFER *x, USB_PIPE *in, USB_ISO_PACKET *pk, ULONG Start)
{
    ULONG i;

    for (i = 0; i < 4; i++) {
        pk[i].Offset = i * 192;
        pk[i].Length = 192;
    }
    memset(Mem + 0x6000, 0xEE, 1024);
    memset(x, 0, sizeof(*x));
    x->Pipe = in;
    x->Phys = BUF_PHYS + 0x6000;
    x->Buf = Mem + 0x6000;
    x->Length = 4 * 192;
    x->DirIn = 1;
    x->Iso = pk;
    x->IsoCount = 4;
    x->IsoPolicy = USB_ISO_AT_FRAME;
    x->IsoStart = Start;
    x->Complete = SDone;
}

/* the isochronous slice's placement (design record 0063, section 4.4,
   step 3o): an explicit start placed in its frame with StartFrame written
   back, its leading late packets not linked and answered USB_ERR_FRAME, a
   start outside the window refused with IsoFrame not written */
static void IsoSlice(void)
{
    static USB_PIPE in;
    static USB_XFER x;
    static USB_ISO_PACKET pk[4];
    ULONG now, i;

    now = IsoIn("an explicit start, its frame and StartFrame", &in);
    IsoXfer(&x, &in, pk, now + 5);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted at the frame asked");
    CHECK(x.Hc[0] == now + 5 && x.IsoFrame == now + 5, "packet 0 in the frame asked, StartFrame written");
    RunUntil(&x, 40);
    CHECK(!x.Busy && x.Status == USB_OK && x.IsoFrame == now + 5, "completed, StartFrame kept");
    CHECK(DevEp[4].Packets == 4, "four packets");
    for (i = 0; i < 4; i++) {
        CHECK(DevEp[4].IsoAt[i] == now + 5 + i, "packet i moved in frame now + 5 + i");
        CHECK(pk[i].Status == USB_OK && pk[i].Actual == 192, "each packet in its frame");
    }
    ClosePipe(&in);
    Unmachine();

    now = IsoIn("late packets not linked", &in);
    IsoXfer(&x, &in, pk, now + 1);          /* packet 0 before now + Lead: late */
    CHECK(UsbSubmit(&x) == USB_OK, "submitted with a late first packet");
    CHECK(x.Hc[3] == 1, "the late packet not linked: one ITD for three packets");
    RunUntil(&x, 40);
    CHECK(!x.Busy && x.Status == USB_OK, "completed");
    CHECK(pk[0].Status == USB_ERR_FRAME && pk[0].Actual == 0, "the late packet USB_ERR_FRAME, nothing moved");
    CHECK(DevEp[4].Packets == 3 && x.Actual == 576, "three packets, 576 bytes");
    CHECK(DevEp[4].IsoAt[0] == now + 2 && DevEp[4].IsoAt[2] == now + 4,
          "packets 1 to 3 in their frames, one a frame");
    for (i = 1; i < 4; i++) {
        CHECK(pk[i].Status == USB_OK && pk[i].Actual == 192, "the rest in their frames");
    }
    ClosePipe(&in);
    Unmachine();

    now = IsoIn("a start outside the window", &in);
    IsoXfer(&x, &in, pk, now + 1000);
    x.IsoFrame = 0x5A5A5A5AUL;
    CHECK(UsbSubmit(&x) == USB_ERR_FRAME, "past Ahead: USB_ERR_FRAME");
    CHECK(x.IsoFrame == 0x5A5A5A5AUL, "IsoFrame not written");
    x.IsoStart = now - 2000;
    CHECK(UsbSubmit(&x) == USB_ERR_FRAME, "before Behind: USB_ERR_FRAME");
    ClosePipe(&in);
    Unmachine();
}

/* a cancel of a bulk OUT part-way: the ED skipped, nothing more sent, the
   transfer ended as aborted, and the pipe's next transfer completing with
   the toggle the cancelled TD left (design record 0029) */
static void Cancel(void)
{
    static USB_PIPE out;
    static USB_XFER x;
    ULONG i, sent, owned;
    UCHAR *buf = Mem + 0x8000;
    OED *q;

    Machine("a bulk OUT cancelled part-way");
    PipeOf(&out, USB_EP_BULK, 2, 0, 64, 0);
    for (i = 0; i < 2048; i++) {
        buf[i] = (UCHAR)(i + 9);
    }
    PerFrame = 1;
    CHECK(SubmitOn(&x, &out, 0x8000, 1024, 0) == USB_OK, "submitted, 16 packets");
    Frames(3);
    CHECK(x.Busy && DevEp[2].SinkLen == 192, "three packets sent, one a frame");
    CHECK(ToggleBad == 0, "DATA0, DATA1, DATA0");
    q = (OED *)out.HcPriv;
    CHECK(q != NULL && (q->Td[q->Chain[0]][0] >> 28) == CC_NOERROR && q->Td[q->Chain[0]][TD_OWN] != 0,
          "the part-done TD still the controller's, its condition code NoError after its good packets");
    FhSetContext(FH_CTX_WORK);
    UsbCancelPipe(&out);
    Frames(1);
    CHECK(!x.Busy && x.Status == USB_ERR_ABORTED && Completed == 1, "ended as aborted, its callback once");
    owned = 0;
    for (i = 0; q != NULL && i < q->NTd; i++) {
        if (q->Td[i][TD_OWN] != 0) {
            owned++;
        }
    }
    CHECK(owned == 0, "every TD software's again after the cancel: the part-done one taken back by its place on the queue");
    sent = DevEp[2].SinkLen;
    CHECK(sent == 192, "nothing sent in the frames of the cancel's waits: the ED skipped first");
    Frames(20);
    CHECK(DevEp[2].SinkLen == sent && Completed == 1, "nothing more sent after the cancel");
    PerFrame = 16;
    CHECK(SubmitOn(&x, &out, 0x8000 + 1024, 64, 0) == USB_OK, "a new transfer submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 64 && Completed == 2, "and completed");
    /* the cancelled TD moved the toggle three times; its T, not the ED's
       toggleCarry, holds DATA1 for the next packet (section 4.3.1.3.4;
       design record 0029). Sent as DATA0 the device would take it for a
       repeat and drop its bytes (USB 2.0, section 8.6.4) */
    CHECK(ToggleBad == 0, "its packet DATA1, the toggle the cancelled TD left");
    CHECK(DevEp[2].SinkLen == sent + 64 && memcmp(DevEp[2].Sink + sent, buf + 1024, 64) == 0,
          "its bytes taken by the device");
    CHECK(SubmitOn(&x, &out, 0x8000 + 1088, 64, 0) == USB_OK, "another transfer submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && ToggleBad == 0 && DevEp[2].SinkLen == sent + 128 &&
          memcmp(DevEp[2].Sink + sent + 64, buf + 1088, 64) == 0, "and its bytes, DATA0");
    /* a cancel before any packet of the TD moved: its T's MSB still clear,
       the carry (DATA1 now) kept, not taken from the T's LSb */
    Case = "a bulk OUT cancelled before it moved a packet";
    CHECK(SubmitOn(&x, &out, 0x8000 + 1152, 128, 0) == USB_OK, "a transfer submitted");
    FhSetContext(FH_CTX_WORK);
    UsbCancelPipe(&out);
    Frames(1);
    CHECK(!x.Busy && x.Status == USB_ERR_ABORTED && DevEp[2].SinkLen == sent + 128,
          "cancelled before it moved a packet");
    CHECK(SubmitOn(&x, &out, 0x8000 + 1280, 64, 0) == USB_OK, "the next submitted");
    RunUntil(&x, 20);
    CHECK(!x.Busy && x.Status == USB_OK && ToggleBad == 0 && DevEp[2].SinkLen == sent + 192 &&
          memcmp(DevEp[2].Sink + sent + 128, buf + 1280, 64) == 0, "DATA1 from the carry kept, its bytes");
    ClosePipe(&out);
    Unmachine();
}

/* the figures of roadmap task 6.3: what the create, the start and each
   kind of pipe take, from the core's own allocations */
static void Sizes(void)
{
    static USB_PIPE p;
    static const UCHAR type[4] = { USB_EP_CONTROL, USB_EP_BULK, USB_EP_INTERRUPT, USB_EP_ISOCH };
    static const char *name[4] = { "control", "bulk", "interrupt", "isoch" };
    int i;

    MemBytes = DmaBytes = 0;
    Machine("sizes");
    printf("size ohci state %lu\n", (unsigned long)sizeof(OHC));
    printf("size ohci mem-start %lu\n", (unsigned long)MemBytes);
    printf("size ohci dma-start %lu\n", (unsigned long)DmaBytes);
    CHECK(MemBytes == sizeof(OHC), "the create's state alone in plain memory: the start asks none");
    CHECK(DmaBytes == OHCI_HCCA_SIZE + (OHCI_HEAD_EDS + USB_SCHED_NODES) * OHCI_ED_SIZE,
          "the start's HCCA, head EDs and tree in DMA memory");
    for (i = 0; i < 4; i++) {
        MemBytes = DmaBytes = 0;
        PipeOf(&p, type[i], 1, 1, (USHORT)((type[i] == USB_EP_ISOCH) ? 1023 : 64), 1);
        printf("size ohci mem-pipe-%s %lu\n", name[i], (unsigned long)MemBytes);
        printf("size ohci dma-pipe-%s %lu\n", name[i], (unsigned long)DmaBytes);
        CHECK(MemBytes > 0 && DmaBytes > 0, "a pipe takes both");
        ClosePipe(&p);
    }
    Unmachine();
}

int main(void)
{
    Intervals();
    Spread();
    Budget();
    StartCase();
    Control();
    Bulk();
    Interrupt();
    Isochronous();
    IsoSlice();
    Cancel();
    Sizes();
    if (Fails == 0) {
        printf("test_ohci_ctsched: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ohci_ctsched: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
