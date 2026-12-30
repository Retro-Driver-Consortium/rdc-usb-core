/*
 * test_ehci_ctsched.c - the EHCI core's schedules and its zero-length
 * packet on the fake host of the contract (src/ehci/hcehci.c built with
 * RDCU_ON_CONTRACT, through its table RdcuCoreEhci and the front). These
 * are the cases of the interim seam's suites test_sched_ehci.c and
 * test_zlp_ehci.c that test_ehci_ct.c does not cover (design record 0056,
 * section 13.4; release 2's task 2.3-2), each written against the
 * contract's entries; docs/testing/seam-cases-ehcib.md lists the old cases
 * and where each is now.
 *
 * As test_x98_ehci.c does, it includes test_ehci_ct.c for its register
 * model (EHCI 1.0, sections 2.2 and 2.3, the doorbell answered at once),
 * its fake host and its helpers (Fresh, StartIt, StopIt, MkDev), and runs
 * only the cases below. What it adds:
 *
 * - The walker, written from EHCI 1.0: frame list entry (frame mod 1024)
 *   followed through each element's link, dword 0, bits 31:5 the address,
 *   Typ (bits 2:1) 00b iTD, 01b QH, 10b siTD, 11b FSTN, T (bit 0) the end
 *   (sections 3.1, 3.3.1, 3.4.1 and 3.6.1); a queue head is polled in
 *   microframe u of a frame it is reached in when bit u of its S-mask
 *   (dword 2, bits 7:0) is set (section 3.6.2). It reads only what the
 *   controller reads.
 * - Memory by its device address: every DMA block the core takes is noted
 *   at its request with both its addresses, and the client's buffers are
 *   an array of the test's at BUF_PHYS, so that what the core gave the
 *   controller is what is followed. An address of nothing is counted.
 * - The controller's execution of the schedules: in each microframe it is
 *   run, the periodic list of the frame FRINDEX selects (a queue head in
 *   the microframes of its S-mask, an iTD's record of the microframe, an
 *   siTD passed over; sections 4.10.7 and 3.3) and then each queue head of
 *   the asynchronous ring once (section 4.8): the queue advanced through
 *   the overlay's Alternate Next pointer after a short packet and its Next
 *   pointer otherwise (section 4.10.2), the data toggle kept in the overlay
 *   unless Data Toggle Control gives it to the qTD (section 3.6.2), one
 *   transaction of up to Maximum Packet Length a visit with Total Bytes,
 *   Current Offset and C_Page moved on (sections 3.5 and 4.10.3), the token
 *   written back when the qTD is retired (section 4.10.5). A microframe is
 *   125 us of the fake's clock; the deferred run follows the microframes a
 *   case asks for, and the wait hook moves FRINDEX with the clock of the
 *   core's waits.
 * - Behind it a high-speed device that holds every toggle against its own
 *   and sizes every IN packet from the endpoint's maximum packet size and
 *   what it has, never from the host's buffer: a packet larger than the
 *   room left is babble (sections 3.5.3, 4.10.3 and 3.3.2).
 *
 * Cases of the schedule (design records 0021, 0022 and 0046): high-speed
 * endpoints of bInterval 0 to 17, each polled in 8,192 / P of the 8,192
 * microframes of the frame list, P apart, P = 2^(bInterval-1) microframes
 * at most 256; full- and low-speed endpoints behind a transaction
 * translator, of bInterval 1 to 255 and 0, polled in their frames, a
 * start-split in one of microframes 0 to 3 and the C-mask 1Ch shifted with
 * it; the multiplier; the phases; the tree whole after every open, cancel,
 * reset and close; an iTD in front of a leaf; the microframe's budget and
 * the translators', one for a hub or one a port; a split isochronous
 * stream's charge and its complete-splits.
 *
 * Cases of the execution: the start handing over both schedules; control,
 * bulk, interrupt and isochronous transfers, a short packet, babble, a
 * stream across the microframe count's lap and the frame axis's wrap, a
 * cancel part-way with the toggle carried on; a pipe's open out of DMA
 * memory at each of its requests.
 *
 * Cases of the zero-length packet (design record 0045, section 2.4): the
 * qTD of no data after an OUT of whole packets whose transfer asks for it,
 * read in the queue and then executed against the device; none where the
 * rule has no case; its room among an interrupt pipe's qTDs; a stall on
 * it.
 *
 * The figures, one "size ehci KEY VALUE" line each (scripts/sizes.py):
 * state, sizeof(EHC); mem-start, the bytes of plain memory the core asks
 * of the host (RdcuSvcMemAlloc) at the create and the start; dma-start,
 * the DMA memory the start asks of the pool, each request at its pool
 * class (src/common/dmapool.c: 32 bytes doubled until it fits);
 * mem-pipe-T and dma-pipe-T the same for opening a control, bulk,
 * interrupt or isochronous pipe (T control, bulk, interrupt, isoch; max
 * packet 64, 512, 64 and 1,024). The counts are the core's own calls,
 * which this suite counts; the shared layer's are not counted.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#if !defined(_WIN32)
#define _XOPEN_SOURCE 600
#endif
#include "fakehost.h"

/* the core's plain memory counted, in this unit alone; and each DMA block
   it takes noted where test_ehci_ct.c's CountDmaAlloc records it, the one
   use of FhRecordStartWork in that file, its block p at device address
   *phys */
#define RdcuSvcMemAlloc SchedMemAlloc
#define FhRecordStartWork(bytes, ops) SchedDmaTaken(p, *phys, (bytes), (ops))
void *SchedMemAlloc(RDCU_SIZE size);
static void SchedDmaTaken(void *Cpu, RDCU_U32 Phys, RDCU_U32 Bytes, RDCU_U32 Ops);

#undef main
#define main ehci_ctsched_unused_main
#include "test_ehci_ct.c"
#undef main
#undef FhRecordStartWork
#undef RdcuSvcMemAlloc
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

void *RdcuSvcMemAlloc(RDCU_SIZE size);

extern void (*UsbLogTap)(const char *Line);

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-ehcib-seam-mutations.py);
   test_ehci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- What the core takes, and memory by its device address -------------- */

static ULONG MemBytes, DmaBytes;
static LONG DmaTaken;           /* DMA blocks the core has been given */

#define PG_MAX      1024
static struct {
    ULONG   Phys;
    UCHAR  *Cpu;
} Pg[PG_MAX];                   /* the pool pages its blocks are in, by bits 21:12 */

/* the client's buffers: page-aligned to the controller, contiguous */
#define BUF_PHYS    0x40000000UL
static UCHAR Mem[65536];
#define MEM_INTR    0xD000      /* an interrupt transfer's buffer */
#define MEM_CTL     0xE000      /* a control transfer's */
#define MEM_SETUP   0xF000      /* its setup packet */

static ULONG Strange;           /* what no correct schedule makes the model do */

/* Any context the service allows */
void *SchedMemAlloc(RDCU_SIZE size)
{
    MemBytes += (ULONG)size;
    return RdcuSvcMemAlloc(size);
}

/* Any context the pool allows; a request counted at its class. A block
   lies in one page of the pool (dmapool.c) */
static void SchedDmaTaken(void *Cpu, RDCU_U32 Phys, RDCU_U32 Bytes, RDCU_U32 Ops)
{
    ULONG c = 32;
    ULONG at = (Phys >> 12) & (PG_MAX - 1);

    while (c < Bytes) {
        c <<= 1;
    }
    DmaBytes += c;
    DmaTaken++;
    if (Pg[at].Cpu != NULL && Pg[at].Phys != (Phys & ~0xFFFUL)) {
        Strange++;
    }
    Pg[at].Phys = Phys & ~0xFFFUL;
    Pg[at].Cpu = (UCHAR *)Cpu - (Phys & 0xFFF);
    FhRecordStartWork(Bytes, Ops);
}

/* the core's blocks out of the pool: taken less given back; a failed
   queue head's absent block, given back as NULL, frees nothing */
static LONG NullFrees;

static LONG DmaHeld(void)
{
    return DmaTaken - ((LONG)DmaFrees - NullFrees);
}

/* the processor's address of a device address, NULL for one of nothing */
static UCHAR *Map(ULONG Phys)
{
    ULONG at = (Phys >> 12) & (PG_MAX - 1);

    if (Phys >= BUF_PHYS && Phys < BUF_PHYS + sizeof(Mem)) {
        return Mem + (Phys - BUF_PHYS);
    }
    if (Pg[at].Cpu != NULL && Pg[at].Phys == (Phys & ~0xFFFUL)) {
        return Pg[at].Cpu + (Phys & 0xFFF);
    }
    return NULL;
}

/* a schedule element at a link's address */
static ULONG *W(ULONG Link)
{
    return (ULONG *)Map(Link & ~0x1FUL);
}

/* the controller's access to byte Phys, an address of nothing counted */
static UCHAR *HostAt(ULONG Phys)
{
    static UCHAR spill;
    UCHAR *p = Map(Phys);

    if (p == NULL) {
        Strange++;
        return &spill;
    }
    return p;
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

/* ---- The walker -------------------------------------------------------- */

#define MAX_STEPS   200

/* the queue heads reached in frame F, in order; -1 for a loop or an
   address of nothing */
static int Walk(ULONG F, ULONG *Qh, int Max)
{
    ULONG link = E->Frames[F & 1023];
    int n = 0;
    int steps = 0;

    while (!(link & 1)) {
        ULONG *p = W(link);
        if (++steps > MAX_STEPS || p == NULL) {
            return -1;
        }
        if (((link >> 1) & 3) == 1) {
            if (n < Max) {
                Qh[n] = link & ~0x1FUL;
            }
            n++;
        }
        link = p[0];
    }
    return n;
}

/* each microframe 0 to 8191 the queue head at Phys is polled in, as a
   count, and the first of them */
static ULONG Polled(ULONG Phys, ULONG *First, ULONG P, BOOLEAN *Bad)
{
    ULONG qh[MAX_STEPS];
    ULONG f;
    ULONG n = 0;

    *Bad = FALSE;
    for (f = 0; f < 1024; f++) {
        int k = Walk(f, qh, MAX_STEPS);
        int i;
        for (i = 0; i < k; i++) {
            if (qh[i] == Phys) {
                ULONG smask = (W(Phys))[2] & 0xFF;
                ULONG u;
                for (u = 0; u < 8; u++) {
                    if (smask & (1UL << u)) {
                        ULONG m = f * 8 + u;
                        if (n == 0) {
                            *First = m;
                        } else if ((m - *First) % P != 0) {
                            *Bad = TRUE;
                        }
                        n++;
                    }
                }
            }
        }
    }
    return n;
}

static int CheckPeriod(const char *What, ULONG Phys, ULONG P)
{
    ULONG first = 0;
    BOOLEAN bad;
    ULONG n = Polled(Phys, &first, P, &bad);
    char what[120];

    sprintf(what, "%s: polled in %lu of 8192 microframes, %lu apart (got %lu)", What,
            (unsigned long)(8192 / P), (unsigned long)P, (unsigned long)n);
    CHECK(!bad && n == 8192 / P, what);
    return (!bad && n == 8192 / P) ? (int)first : -1;
}

static ULONG EndpointQh[64];
static ULONG NEndpoint;

/* every frame ends with T; every queue head reached has a nonzero S-mask,
   and one that is no endpoint's is halted with S-mask 01h */
static void CheckWhole(void)
{
    ULONG qh[MAX_STEPS];
    ULONG f;
    BOOLEAN ends = TRUE, nonzero = TRUE, dummies = TRUE;

    for (f = 0; f < 1024; f++) {
        int n = Walk(f, qh, MAX_STEPS);
        int i;
        if (n < 1) {
            ends = FALSE;
            continue;
        }
        for (i = 0; i < n; i++) {
            ULONG *q = W(qh[i]);
            ULONG j;
            BOOLEAN ep = FALSE;
            if ((q[2] & 0xFF) == 0) {
                nonzero = FALSE;
            }
            for (j = 0; j < NEndpoint; j++) {
                if (EndpointQh[j] == qh[i]) {
                    ep = TRUE;
                }
            }
            if (!ep && ((q[2] & 0xFF) != 0x01 || !(q[6] & 0x40) || (q[6] & 0x80))) {
                dummies = FALSE;
            }
        }
    }
    CHECK(ends, "every frame's periodic list ends, with no loop");
    CHECK(nonzero, "no queue head in the periodic schedule with a zero S-mask (EHCI 1.0, 3.6.2)");
    CHECK(dummies, "the tree's queue heads halted, not active, S-mask 01h");
}

/* ---- Devices and pipes ------------------------------------------------- */

static USB_DEV *Dev;
static USB_DEV *Hub;
static USB_DEV *Low;
static ULONG StartMem, StartDma;

/* Run at each virtual millisecond of the core's waits: FRINDEX with it */
static void SchedWait(RDCU_HOST *h, void *context)
{
    (void)h;
    (void)context;
    if ((Cmd & CMD_RS) && !(Sts & STS_HALTED)) {
        Frx = (Frx + 8) & 0x3FFF;
    }
}

/* A fresh controller created and started, a high-speed device at address
   1 (slot 0), a high-speed hub at address 5 (slot 1) and a full-speed
   device at address 2 behind its port 3 (slot 2); work context */
static void Up(const char *Name)
{
    ULONG m = MemBytes, d = DmaBytes;

    memset(Pg, 0, sizeof(Pg));
    Fresh(Name, 0x8086, 0x293A);
    Host.WaitHook = SchedWait;
    FrameFreeze = 1;
    Strange = 0;
    NLines = 0;
    UsbLogTap = Tap;
    CHECK(StartIt() == RDCU_OK && Hc->Running, "the start succeeds");
    StartMem = MemBytes - m;
    StartDma = DmaBytes - d;
    DmaTaken = 0;
    DmaFrees = 0;
    NullFrees = 0;
    IaadWrites = 0;
    NEndpoint = 0;
    Dev = MkDev(0, USB_SPEED_HIGH, 1, NULL, 0);
    Hub = MkDev(1, USB_SPEED_HIGH, 5, NULL, 0);
    Hub->IsHub = 1;
    Low = MkDev(2, USB_SPEED_FULL, 2, Hub, 3);
}

/* the pipes closed by the case; the controller stopped, released and
   destroyed, everything back */
static void Down(void)
{
    int i;

    FhSetContext(FH_CTX_WORK);
    for (i = 0; i < 8; i++) {
        HsDev(Hc, i)->InUse = 0;
    }
    CHECK(DmaHeld() == 0, "every block of a pipe back");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && (Sts & STS_HALTED), "stopped, its halt seen");
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(!E->Started && !Hc->DmaKept, "released");
    RdcuCoreEhci.CtlDestroy(Ctl);
    Ctl = RDCU_NULL;
    Hc = NULL;
    E = NULL;
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block and page back");
    NoViolation();
    UsbLogTap = NULL;
}

static void SOpen(USB_PIPE *P, USB_DEV *D, UCHAR Ep, UCHAR Interval, UCHAR Mult)
{
    memset(P, 0, sizeof(*P));
    P->Dev = D;
    P->Head.Ctl = D->Head.Ctl;
    P->Type = USB_EP_INTERRUPT;
    P->Endpoint = Ep;
    P->DirIn = 1;
    P->Interval = Interval;
    P->MaxPacket = (USHORT)((D->Speed == USB_SPEED_HIGH) ? 512 : 8);
    P->Mult = Mult;
    CHECK(EhciPipeOpen(P) == USB_OK && P->HcPriv != NULL, "an interrupt endpoint opened");
    P->Opened = 1;
    EndpointQh[NEndpoint++] = ((EQH *)P->HcPriv)->QhPhys;
}

static ULONG PhysOf(USB_PIPE *P)
{
    return ((EQH *)P->HcPriv)->QhPhys;
}

static ULONG Caps(USB_PIPE *P)
{
    return ((EQH *)P->HcPriv)->Qh[2];
}

static const UCHAR HsIn[] =      { 0, 1, 2, 3, 4,  5,  6,  7,   8,   9,  10,  11,  12,  13,  14,  15,  16,  17 };
static const ULONG HsUframes[] = { 1, 1, 2, 4, 8, 16, 32, 64, 128, 256, 256, 256, 256, 256, 256, 256, 256, 256 };
#define NHS     (sizeof(HsIn) / sizeof(HsIn[0]))
static const UCHAR FsIn[] =      { 1, 2, 3, 4, 7, 8, 10, 16, 31, 32, 33, 255, 0 };
static const ULONG FsFrames[] =  { 1, 2, 2, 4, 4, 8,  8, 16, 16, 32, 32,  32, 1 };
#define NFS     (sizeof(FsIn) / sizeof(FsIn[0]))

static void Intervals(void)
{
    static USB_PIPE hs[NHS];
    static USB_PIPE fs[NFS];
    ULONG i;
    char what[80];

    Up("intervals, high speed and behind a transaction translator");
    CheckWhole();
    for (i = 0; i < NHS; i++) {
        SOpen(&hs[i], Dev, (UCHAR)(i % 15 + 1), HsIn[i], 1);
    }
    for (i = 0; i < NFS; i++) {
        Low->Speed = (UCHAR)((i & 1) ? USB_SPEED_LOW : USB_SPEED_FULL);
        SOpen(&fs[i], Low, (UCHAR)(i + 1), FsIn[i], 1);
    }
    CheckWhole();
    for (i = 0; i < NHS; i++) {
        sprintf(what, "high speed, bInterval %u", HsIn[i]);
        CheckPeriod(what, PhysOf(&hs[i]), HsUframes[i]);
        CHECK((Caps(&hs[i]) & 0xFF00UL) == 0, "high speed: no C-mask");
        CHECK((Caps(&hs[i]) >> 30) == 1, "one transaction a microframe");
    }
    for (i = 0; i < NFS; i++) {
        ULONG c = Caps(&fs[i]);
        sprintf(what, "split, bInterval %u", FsIn[i]);
        CheckPeriod(what, PhysOf(&fs[i]), FsFrames[i] * 8);
        CHECK(((c & 0xFF) == 0x01 || (c & 0xFF) == 0x02 || (c & 0xFF) == 0x04 || (c & 0xFF) == 0x08) &&
              ((c >> 8) & 0xFF) == (c & 0xFF) * 0x1CUL,
              "split: start in a microframe of 0 to 3, complete-splits in the three after the next (record 0022)");
        CHECK(((c >> 16) & 0x7F) == 5 && ((c >> 23) & 0x7F) == 3, "split: the hub's address and port");
    }

    Case = "a cancel, a reset and closes";
    {
        UCHAR node = ((EQH *)hs[6].HcPriv)->Node;
        EhciCancel(&hs[6]);
        CHECK(((EQH *)hs[6].HcPriv)->Node == node, "the cancel keeps its node");
    }
    CheckWhole();
    CheckPeriod("after a cancel", PhysOf(&hs[6]), HsUframes[6]);
    EhciPipeReset(&fs[7]);
    CheckWhole();
    CheckPeriod("after a reset", PhysOf(&fs[7]), FsFrames[7] * 8);
    for (i = 0; i < NHS; i += 3) {
        ULONG phys = PhysOf(&hs[i]);
        ULONG first;
        BOOLEAN bad;
        EhciPipeClose(&hs[i]);
        CheckWhole();
        CHECK(Polled(phys, &first, 1, &bad) == 0 && hs[i].HcPriv == NULL, "a closed endpoint reached in no frame");
    }
    for (i = 0; i < NHS; i++) {
        if (hs[i].HcPriv != NULL) {
            sprintf(what, "high speed, bInterval %u, after the closes", HsIn[i]);
            CheckPeriod(what, PhysOf(&hs[i]), HsUframes[i]);
        }
    }
    for (i = 0; i < NFS; i++) {
        EhciPipeClose(&fs[NFS - 1 - i]);
        CheckWhole();
    }
    for (i = 0; i < NHS; i++) {
        if (hs[i].HcPriv != NULL) {
            EhciPipeClose(&hs[i]);
        }
    }
    CheckWhole();
    {
        EHC *e = E;
        ULONG s, sum = 0;
        for (s = 0; s < USB_SCHED_FRAMES * 8; s++) {
            sum += e->Load[s];
        }
        CHECK(sum == 0, "the load table empty after the last close");
    }
    Down();
}

static void HighBandwidth(void)
{
    static USB_PIPE p[4];
    ULONG i;

    Up("high-bandwidth endpoints");
    for (i = 0; i < 3; i++) {
        SOpen(&p[i], Dev, (UCHAR)(i + 1), 1, (UCHAR)(i + 1));
        CHECK((Caps(&p[i]) >> 30) == i + 1, "Mult as wMaxPacketSize bits 12:11 give it");
        CHECK((Caps(&p[i]) & 0xFF) == 0xFF, "every microframe");
    }
    SOpen(&p[3], Low, 4, 1, 1);
    CHECK((Caps(&p[3]) >> 30) == 1, "a split endpoint: one transaction");
    CheckWhole();
    for (i = 0; i < 4; i++) {
        EhciPipeClose(&p[i]);
    }
    Down();
}

static void Spread(void)
{
    static USB_PIPE p[12];
    ULONG masks = 0;
    ULONG i;
    ULONG seen4 = 0;

    Up("eight endpoints of 8 microframes, four of 4");
    for (i = 0; i < 8; i++) {
        SOpen(&p[i], Dev, (UCHAR)(i + 1), 4, 1);
        CheckPeriod("bInterval 4", PhysOf(&p[i]), 8);
        masks |= Caps(&p[i]) & 0xFF;
    }
    CHECK(masks == 0xFF, "eight different microframes");
    for (i = 8; i < 12; i++) {
        ULONG m;
        SOpen(&p[i], Dev, (UCHAR)(i + 1), 3, 1);
        CheckPeriod("bInterval 3", PhysOf(&p[i]), 4);
        m = Caps(&p[i]) & 0xFF;
        CHECK(m == 0x11 || m == 0x22 || m == 0x44 || m == 0x88, "S-mask 11h shifted by its phase");
        seen4 |= m;
    }
    CHECK(seen4 == 0xFF, "the four phases");
    for (i = 0; i < 12; i++) {
        EhciPipeClose(&p[i]);
    }
    CheckWhole();
    Down();
}

static void SIso(void)
{
    static USB_PIPE p;
    /* a ring of one descriptor, its two tables after it (EISO) */
    static struct {
        EISO    Iso;
        ULONG  *Td[1];
        ULONG   Phys[1];
    } one;
    EISO *iso = &one.Iso;
    OS_IRQL irql;
    EHC *e;
    ULONG qh[MAX_STEPS];
    int n;

    Up("an iTD in front of a leaf");
    e = E;
    SOpen(&p, Dev, 1, 6, 1);
    n = Walk(9, qh, MAX_STEPS);
    memset(&one, 0, sizeof(one));
    iso->Count = 1;
    IsoTd(iso)[0] = (ULONG *)CountDmaAlloc(Hc, ISO_DESC_SIZE, &IsoPhys(iso)[0]);
    CHECK(IsoTd(iso)[0] != NULL, "an iTD");
    irql = HsLock(Hc);
    IsoLink(e, iso, 0, 9);
    HsUnlock(Hc, irql);
    CHECK(e->Frames[9] == IsoPhys(iso)[0], "the frame list entry points at the iTD");
    CHECK(Walk(9, qh, MAX_STEPS) == n, "the same queue heads reached behind it");
    CheckWhole();
    CheckPeriod("bInterval 6 behind the iTD", PhysOf(&p), 32);
    irql = HsLock(Hc);
    IsoUnlink(e, IsoTd(iso)[0]);
    HsUnlock(Hc, irql);
    CHECK(e->Frames[9] != IsoPhys(iso)[0], "unlinked");
    CHECK(Walk(9, qh, MAX_STEPS) == n, "the leaf in its place again");
    CheckWhole();
    CountDmaFree(Hc, IsoTd(iso)[0], ISO_DESC_SIZE);
    EhciPipeClose(&p);
    Down();
}

/* ---- The periodic budget and the translators (record 0022) ------------- */

static int TryOpen(USB_PIPE *P, USB_DEV *D, UCHAR Type, UCHAR Ep, UCHAR In, UCHAR Interval, USHORT Mps,
                   UCHAR Mult)
{
    int r;

    memset(P, 0, sizeof(*P));
    P->Dev = D;
    P->Head.Ctl = D->Head.Ctl;
    P->Type = Type;
    P->Endpoint = Ep;
    P->DirIn = In;
    P->Interval = Interval;
    P->MaxPacket = Mps;
    P->Mult = Mult;
    if (Type == USB_EP_ISOCH) {
        P->IsoSlots = UsbIsoSlotUframes(P);
    }
    r = EhciPipeOpen(P);
    if (r == USB_OK) {
        P->Opened = 1;
        if (Type == USB_EP_INTERRUPT) {
            EndpointQh[NEndpoint++] = ((EQH *)P->HcPriv)->QhPhys;
        }
    }
    return r;
}

static ULONG LoadSum(void)
{
    EHC *e = E;
    ULONG s, sum = 0;

    for (s = 0; s < USB_SCHED_FRAMES * 8; s++) {
        sum += e->Load[s];
    }
    return sum;
}

static ULONG Tts(void)
{
    ETT *t;
    ULONG n = 0;

    for (t = E->Tts; t != NULL; t = t->Next) {
        n++;
    }
    return n;
}

/*
 * High speed: an interrupt endpoint of 1,024 bytes and three transactions
 * a microframe, 3 * (20,830 + 67) = 62,691 ns by USB 2.0, section 5.11.3,
 * with the core's host delay; one fits in 80% of every microframe, a
 * second is refused, a hub's status endpoint placed over the budget; and
 * the same as an isochronous endpoint of one microframe.
 */
static void BudgetHigh(void)
{
    static USB_PIPE p[3];
    ULONG copy[USB_SCHED_FRAMES * 8];
    int r;

    Up("the microframe's budget");
    r = TryOpen(&p[0], Dev, USB_EP_INTERRUPT, 1, 1, 1, 1024, 3);
    CHECK(r == USB_OK && (Caps(&p[0]) & 0xFF) == 0xFF, "a 1,024-byte endpoint of three transactions, every microframe");
    CHECK(E->Load[0] == 62691UL && E->Load[255] == 62691UL, "62,691 ns in each microframe slot");
    memcpy(copy, E->Load, sizeof(copy));
    NLines = 0;
    r = TryOpen(&p[1], Dev, USB_EP_INTERRUPT, 2, 1, 1, 1024, 3);
    CHECK(r == USB_ERR_NOBW && p[1].HcPriv == NULL, "a second refused, USB_ERR_NOBW");
    CHECK(Logged("EHCI: device 0 endpoint 82: no periodic bandwidth; refused") == 1, "one line logged");
    CHECK(memcmp(copy, E->Load, sizeof(copy)) == 0, "nothing charged");
    r = TryOpen(&p[1], Hub, USB_EP_INTERRUPT, 1, 1, 1, 1024, 3);
    CHECK(r == USB_OK, "a hub's status endpoint placed over the budget");
    CHECK(Logged("a hub's status endpoint, placed over the budget") == 1, "with one line logged");
    CHECK(TryOpen(&p[2], Dev, USB_EP_INTERRUPT, 3, 1, 4, 8, 1) == USB_ERR_NOBW,
          "a small endpoint after it refused: the overcommit goes no further");
    CheckWhole();
    EhciPipeClose(&p[1]);
    EhciPipeClose(&p[0]);
    CHECK(LoadSum() == 0, "given back at the close");

    Case = "high-speed isochronous";
    r = TryOpen(&p[0], Dev, USB_EP_ISOCH, 1, 1, 1, 1024, 3);
    CHECK(r == USB_OK, "an isochronous endpoint of 1,024 bytes, three a microframe, every microframe");
    CHECK(E->Load[0] == 3 * 20547UL + 3 * 67UL && E->Load[7] == E->Load[0],
          "3 * (20,547 + 67) ns in every microframe");
    r = TryOpen(&p[1], Dev, USB_EP_ISOCH, 2, 0, 1, 1024, 3);
    CHECK(r == USB_ERR_NOBW && p[1].HcPriv == NULL, "a second refused");
    r = TryOpen(&p[2], Dev, USB_EP_ISOCH, 3, 0, 4, 1024, 1);
    CHECK(r == USB_OK, "one of one transaction every 8 microframes fits");
    CHECK(E->Load[0] == 3 * 20614UL + 20614UL && E->Load[1] == 3 * 20614UL,
          "charged in microframe 0 of every frame, where IsoSubmit puts it");
    EhciPipeClose(&p[2]);
    EhciPipeClose(&p[0]);
    CHECK(LoadSum() == 0, "given back");
    r = TryOpen(&p[1], Dev, USB_EP_ISOCH, 2, 0, 1, 1024, 3);
    CHECK(r == USB_OK, "the refused one admitted after the close");
    EhciPipeClose(&p[1]);
    CHECK(LoadSum() == 0, "the load table empty");
    Down();
}

/*
 * Behind transaction translators: low-speed interrupt endpoints of 8 bytes
 * polled every frame take 167 of a microframe's 188 best-case bytes
 * (110,736 ns with the hub's think time, without bit stuffing; USB 2.0,
 * section 11.18.1), so four fit on a translator, their start-splits in
 * microframes 0 to 3 and their complete-splits in the three after the
 * next, and a fifth is refused; a second hub's translator has its own
 * budget; a hub's device freed with a pipe still open behind it; a split
 * isochronous stream charged where its siTDs go.
 */
static void BudgetSplit(void)
{
    static USB_PIPE p[12];
    static USB_PIPE iso;
    USB_DEV *hub2, *low2;
    ULONG i;
    UCHAR seen = 0;
    int r;

    Up("a translator's budget");
    Low->Speed = USB_SPEED_LOW;
    for (i = 0; i < 4; i++) {
        ULONG c;
        r = TryOpen(&p[i], Low, USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 1, 8, 1);
        CHECK(r == USB_OK, "a low-speed endpoint of 1 ms admitted");
        if (r != USB_OK) {
            continue;
        }
        c = Caps(&p[i]);
        CHECK((c & 0xFF) == (1UL << i) && ((c >> 8) & 0xFF) == (0x1CUL << i),
              "start-split in microframe i, complete-splits in i + 2 to i + 4, none past microframe 7");
        CHECK(((c >> 16) & 0x7F) == 5 && ((c >> 23) & 0x7F) == 3, "the hub's address and port");
        CheckPeriod("a split endpoint of 1 ms", PhysOf(&p[i]), 8);
        seen |= (UCHAR)(c & 0xFF);
    }
    CHECK(seen == 0x0F, "start-splits spread over microframes 0 to 3");
    CHECK(Tts() == 1 && E->Tts->Pipes == 4 && E->Tts->Hub == Hub, "one translator, four pipes");
    CHECK(Tts() == 1 && E->Tts->Bytes[0] == 167 && E->Tts->Bytes[3] == 167 &&
          E->Tts->Bytes[4] == 0,
          "167 bytes in each of bus microframes 0 to 3");
    NLines = 0;
    r = TryOpen(&p[4], Low, USB_EP_INTERRUPT, 5, 1, 1, 8, 1);
    CHECK(r == USB_ERR_NOBW && p[4].HcPriv == NULL, "a fifth refused, USB_ERR_NOBW");
    CHECK(Logged("endpoint 85: no periodic bandwidth; refused") == 1, "one line logged");
    CheckWhole();

    Case = "a second translator";
    hub2 = MkDev(3, USB_SPEED_HIGH, 6, NULL, 0);
    hub2->IsHub = 1;
    low2 = MkDev(4, USB_SPEED_LOW, 7, hub2, 1);
    for (i = 5; i < 9; i++) {
        r = TryOpen(&p[i], low2, USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 1, 8, 1);
        CHECK(r == USB_OK && ((Caps(&p[i]) >> 16) & 0x7F) == 6, "four more behind the second hub");
    }
    CHECK(Tts() == 2, "two translators");
    CheckWhole();

    Case = "a close gives the translator's time back";
    EhciPipeClose(&p[2]);
    r = TryOpen(&p[4], Low, USB_EP_INTERRUPT, 5, 1, 1, 8, 1);
    CHECK(r == USB_OK && (Caps(&p[4]) & 0xFF) == 0x04, "the refused one admitted, in the microframe freed");
    CHECK(p[0].HcPriv && p[1].HcPriv && p[3].HcPriv && (Caps(&p[0]) & 0xFF) == 0x01 &&
          (Caps(&p[1]) & 0xFF) == 0x02 && (Caps(&p[3]) & 0xFF) == 0x08,
          "the others not moved");

    Case = "a hub's device freed";
    EhciDevFree(hub2);
    CHECK(Tts() == 2, "its translator kept while a pipe is charged to it");
    r = TryOpen(&p[9], low2, USB_EP_INTERRUPT, 10, 1, 1, 8, 1);
    CHECK(r == USB_OK && Tts() == 3 && (Caps(&p[9]) & 0xFF) == 0x01,
          "a device later behind a hub in its slot: a translator of its own");
    for (i = 5; i < 10; i++) {
        EhciPipeClose(&p[i]);
    }
    CHECK(Tts() == 1, "both freed at their last pipe's close");

    Case = "a split isochronous stream";
    EhciPipeClose(&p[0]);
    EhciPipeClose(&p[1]);
    EhciPipeClose(&p[3]);
    EhciPipeClose(&p[4]);
    CHECK(Tts() == 0 && LoadSum() == 0, "all given back, the translator freed");
    Low->Speed = USB_SPEED_FULL;
    r = TryOpen(&iso, Low, USB_EP_ISOCH, 1, 0, 1, 1023, 1);
    CHECK(r == USB_OK, "a full-speed isochronous OUT of 1,023 bytes");
    CHECK(iso.HcPriv != NULL && ((EISO *)iso.HcPriv)->Sp.Smask == 0x3F && ((EISO *)iso.HcPriv)->Sp.FsBytes == 1037,
          "start-splits in microframes 0 to 5 as its siTDs give them, 1,037 bytes");
    CHECK(Tts() == 1 && E->Tts->Bytes[4] == 188 && E->Tts->Bytes[5] == 97,
          "188 in bus microframes 0 to 4, 97 in 5");
    r = TryOpen(&p[0], Low, USB_EP_INTERRUPT, 2, 1, 1, 8, 1);
    CHECK(r == USB_ERR_NOBW, "an interrupt endpoint after it refused: microframes 0 to 3 full");
    EhciPipeClose(&iso);
    CHECK(Tts() == 0, "the translator freed with the stream");
    r = TryOpen(&p[0], Low, USB_EP_INTERRUPT, 2, 1, 1, 8, 1);
    CHECK(r == USB_OK, "admitted after the stream's close");
    EhciPipeClose(&p[0]);
    CHECK(Tts() == 0 && LoadSum() == 0, "the tables empty after the last close");
    Down();
}

/*
 * A split isochronous IN's complete-splits (USB 2.0, section 11.18.4, rule
 * 3c): one in each bus microframe after each one its transaction is
 * budgeted in, then two more, the budget counted in best-case bytes with
 * the overhead, not in its payload. A 188-byte IN is 201 bytes, budgeted
 * in bus microframes 0 and 1: complete-splits in bus microframes 1 to 4,
 * microframes 2 to 5 of the schedule's frame, C-mask 3Ch (not 1Ch, which
 * its payload alone would give). Read from the pipe's charge and from the
 * siTD IsoSubmit writes. 175 bytes is the largest in one microframe (188
 * best-case bytes), 176 the smallest in two.
 */
/* P's state, or an empty one for a pipe that did not open: the checks then
   fail and the program goes on */
static const EISO *IsoOf(const USB_PIPE *P)
{
    static const EISO none;

    return P->HcPriv != NULL ? (const EISO *)P->HcPriv : &none;
}

/* the first translator's budget, or an empty one */
static const ETT *TtOf(void)
{
    static const ETT none;

    return E->Tts != NULL ? E->Tts : &none;
}

static ULONG SitdLen(USB_PIPE *P, ULONG Dw, ULONG Len)
{
    static USB_XFER x;
    static USB_ISO_PACKET pk;
    EISO *iso = (EISO *)P->HcPriv;
    OS_IRQL irql;
    int r;

    if (iso == NULL) {
        CHECK(0, "a pipe to submit to");
        return 0;
    }
    memset(&x, 0, sizeof(x));
    memset(&pk, 0, sizeof(pk));
    pk.Length = (USHORT)Len;
    x.Pipe = P;
    x.Phys = 0x100000;
    x.Iso = &pk;
    x.IsoCount = 1;
    irql = HsLock(Hc);
    r = IsoSubmit(E, &x);
    HsUnlock(Hc, irql);
    CHECK(r == USB_OK, "a packet submitted");
    if (r != USB_OK) {
        return 0;
    }
    /* the descriptor this submission took */
    return IsoTd(iso)[(iso->Head + iso->Count - 1) % iso->Count][Dw];
}

static ULONG SitdWord(USB_PIPE *P, ULONG Dw)
{
    return SitdLen(P, Dw, P->MaxPacket);
}

static UCHAR SitdCmask(USB_PIPE *P)
{
    return (UCHAR)((SitdWord(P, 2) >> 8) & 0xFF);
}

static void IsoInCmasks(void)
{
    static USB_PIPE p;
    static const USHORT mps[] = { 8, 175, 176, 188, 375, 600 };
    static const UCHAR cm[] = { 0x1C, 0x1C, 0x3C, 0x3C, 0x7C, 0xFC };
    ULONG i;
    char what[100];
    int r;

    Up("a split isochronous IN's complete-splits");
    Low->Speed = USB_SPEED_FULL;
    for (i = 0; i < sizeof(mps) / sizeof(mps[0]); i++) {
        r = TryOpen(&p, Low, USB_EP_ISOCH, 1, 1, 1, mps[i], 1);
        sprintf(what, "%u bytes: C-mask %02Xh, from its budget of %lu bytes", mps[i], cm[i],
                r == USB_OK ? (unsigned long)((EISO *)p.HcPriv)->Sp.FsBytes : 0UL);
        CHECK(r == USB_OK && ((EISO *)p.HcPriv)->Sp.Cmask == cm[i], what);
        if (r == USB_OK) {
            CHECK(SitdCmask(&p) == cm[i], "the siTD's C-mask the same, from the same rule");
            EhciPipeClose(&p);
        }
    }
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");
    Down();
}

/*
 * Isochronous split pipes side by side on one translator (design record
 * 0126): each takes the first microframe from which its start-splits, its
 * complete-splits and its bytes fit, and its siTDs carry those masks. The
 * bus's own rules are read from the masks: no start-split in bus microframe
 * Y6, microframe 7 of the schedule's frame (USB 2.0, section 11.18.4, rule
 * 1), the complete-splits of an IN from two microframes after its
 * start-split (rule 3), and none past the frame.
 */
static ULONG IsoMasks(USB_PIPE *P)
{
    return P->HcPriv != NULL ? ((EISO *)P->HcPriv)->Sp.Smask | ((ULONG)((EISO *)P->HcPriv)->Sp.Cmask << 8) : 0;
}

static void CloseIf(USB_PIPE *P)
{
    if (P->HcPriv != NULL) {
        EhciPipeClose(P);
    }
}

/* the pipes' descriptors linked into one frame in the order given: the
   frame's siTDs stand in the order of their first start-splits, and the
   controller's links end where the frame's did */
static void LinkOrder(USB_PIPE *A, USB_PIPE *B, USB_PIPE *C)
{
    static const ULONG frame = 700;
    USB_PIPE *in[3];
    ULONG *t, *last[3];
    ULONG first = E->Frames[frame];
    ULONG at = 0, i, link;
    OS_IRQL irql;

    in[0] = A;
    in[1] = B;
    in[2] = C;
    irql = HsLock(Hc);
    for (i = 0; i < 3; i++) {
        EISO *iso = (EISO *)in[i]->HcPriv;
        last[i] = IsoTd(iso)[iso->Count - 1];
        SW_SLOT(last[i]) = IsoSlot(iso);
        IsoLink(E, iso, iso->Count - 1, frame);
    }
    link = E->Frames[frame];
    for (i = 0, t = E->IsoFirst[frame]; t != NULL && i < 3; t = SW_NEXT(t), i++) {
        CHECK(SW_SLOT(t) >= at, "in the order of their first start-splits");
        CHECK((link & 0x1F) == LINK_SITD, "a siTD's link");
        at = SW_SLOT(t);
        link = t[0];
    }
    CHECK(i == 3 && t == NULL && link == first, "all three, then what the frame held");
    for (i = 0; i < 3; i++) {
        IsoUnlink(E, last[i]);
    }
    CHECK(E->Frames[frame] == first && E->IsoFirst[frame] == NULL, "unlinked");
    HsUnlock(Hc, irql);
}

static void IsoBeside(void)
{
    static USB_PIPE out, fb, mic, key[2], big;
    USB_DEV *kbd;
    int r, i;

    Up("split isochronous pipes side by side: a stream and its feedback");
    Low->Speed = USB_SPEED_FULL;
    r = TryOpen(&out, Low, USB_EP_ISOCH, 1, 0, 1, 392, 1);
    CHECK(r == USB_OK && IsoMasks(&out) == 0x0038,
          "an OUT of 392 bytes alone: start-splits in microframes 3 to 5, its bytes to the end of Y5");
    r = TryOpen(&fb, Low, USB_EP_ISOCH, 1, 1, 1, 3, 1);
    CHECK(r == USB_OK, "its feedback endpoint of 3 bytes admitted beside it");
    CHECK(IsoMasks(&fb) == 0x1C01, "in microframe 0, the first with room: complete-splits in 2 to 4");
    if (r == USB_OK) {
        CHECK((SitdWord(&fb, 2) & 0xFFFF) == 0x1C01, "its siTDs carry the same masks");
    }
    CHECK((SitdWord(&out, 2) & 0xFFFF) == 0x0038, "the OUT's siTDs as placed");
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 392, 1);
    CHECK(r == USB_OK && IsoMasks(&mic) == 0x7C01 && IsoOf(&mic)->Sp.First == 172,
          "an IN of 392 bytes after the feedback endpoint, both in 0: 172 bytes there, 188, and the rest");
    CHECK(TtOf()->Bytes[0] == 188 && TtOf()->Bytes[1] == 188 && TtOf()->Bytes[2] == IsoOf(&mic)->Sp.FsBytes - 360,
          "charged so");
    CHECK(IsoOf(&mic)->Rank > IsoOf(&fb)->Rank, "sent after it");
    CloseIf(&mic);
    CHECK(TtOf()->Bytes[0] == 16 && TtOf()->Bytes[1] == 0 && TtOf()->Bytes[2] == 0, "given back so");
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 355, 1);
    CHECK(r == USB_OK && IsoOf(&mic)->Sp.FsBytes <= 376 && IsoMasks(&mic) == 0x7C01,
          "355 bytes, two microframes when alone, are three here: one complete-split more");
    CloseIf(&mic);
    CloseIf(&fb);
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 392, 1);
    CHECK(r == USB_OK && IsoMasks(&mic) == 0x7C01, "without it, 392 bytes each way");
    r = TryOpen(&fb, Low, USB_EP_ISOCH, 1, 1, 1, 3, 1);
    CHECK(r == USB_OK && IsoMasks(&fb) == 0x7004, "and then the feedback endpoint in 2, where the IN ends");
    CloseIf(&mic);
    CHECK(Tts() == 1 && TtOf()->Pipes == 2, "one translator, two pipes");
    CloseIf(&fb);
    CloseIf(&out);
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");

    Case = "split isochronous pipes side by side: a headset beside keyboards";
    kbd = MkDev(3, USB_SPEED_FULL, 8, Hub, 4);
    for (i = 0; i < 2; i++) {
        r = TryOpen(&key[i], kbd, USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 1, 8, 1);
        CHECK(r == USB_OK && (Caps(&key[i]) & 0xFF) == (1UL << i), "an interrupt endpoint in microframes 0 and 1");
    }
    r = TryOpen(&out, Low, USB_EP_ISOCH, 1, 0, 1, 200, 1);
    CHECK(r == USB_OK && IsoMasks(&out) == 0x0030, "an OUT of 200 bytes: start-splits in microframes 4 and 5");
    if (r == USB_OK) {
        CHECK((SitdWord(&out, 2) & 0xFFFF) == 0x0030, "its siTDs too");
        CHECK((SitdWord(&out, 5) & 0x1F) == 0x0A, "TP begin, T-count 2, as in microframe 0 (EHCI 1.0, section 3.4.4)");
    }
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 100, 1);
    CHECK(r == USB_OK && IsoMasks(&mic) == 0x1C01, "a microphone of 100 bytes in microframe 0, beside the interrupt");
    r = TryOpen(&fb, Low, USB_EP_ISOCH, 3, 1, 1, 3, 1);
    CHECK(r == USB_OK, "and a feedback endpoint");
    CheckWhole();
    CloseIf(&fb);
    CloseIf(&mic);
    CloseIf(&out);
    CloseIf(&key[0]);
    CloseIf(&key[1]);
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");

    Case = "split isochronous pipes side by side: a short packet of a moved OUT";
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 176, 1);
    CHECK(r == USB_OK && IsoMasks(&mic) == 0x3C01, "an IN of two microframes in 0");
    r = TryOpen(&out, Low, USB_EP_ISOCH, 1, 0, 1, 200, 1);
    CHECK(r == USB_OK && IsoMasks(&out) == 0x0030, "the OUT after it, in 4 and 5");
    if (r == USB_OK) {
        CHECK((SitdLen(&out, 2, 100) & 0xFFFF) == 0x0010, "a packet of 100 bytes: one start-split, in microframe 4");
    }
    CloseIf(&out);
    CloseIf(&mic);

    Case = "split isochronous pipes side by side: the order in a frame";
    r = TryOpen(&out, Low, USB_EP_ISOCH, 1, 0, 1, 392, 1);
    CHECK(r == USB_OK && IsoMasks(&out) == 0x0038, "an OUT of 392 bytes in microframes 3 to 5");
    r = TryOpen(&big, Low, USB_EP_ISOCH, 3, 0, 1, 100, 1);
    CHECK(r == USB_OK && IsoMasks(&big) == 0x0020, "an OUT of 100 bytes in microframe 5, where the first one ends");
    r = TryOpen(&fb, Low, USB_EP_ISOCH, 4, 0, 1, 100, 1);
    CHECK(r == USB_OK && IsoMasks(&fb) == 0x0004, "a third in microframe 2");
    LinkOrder(&out, &big, &fb);
    LinkOrder(&fb, &big, &out);
    LinkOrder(&big, &out, &fb);
    CloseIf(&fb);
    CloseIf(&big);
    CloseIf(&out);
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");

    /* a translator gets the complete-splits of a microframe in the order of
       their start-splits (USB 2.0, section 11.18.8); a frame's siTDs run
       before its queue heads */
    Case = "split isochronous pipes side by side: the order of complete-splits";
    r = TryOpen(&key[0], kbd, USB_EP_INTERRUPT, 1, 1, 1, 64, 1);
    CHECK(r == USB_OK && (Caps(&key[0]) & 0xFF) == 0x01, "an interrupt endpoint of 64 bytes in microframe 0");
    r = TryOpen(&out, Low, USB_EP_ISOCH, 1, 0, 1, 130, 1);
    CHECK(r == USB_OK && IsoMasks(&out) == 0x0020, "an OUT of 130 bytes in 5");
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 176, 1);
    CHECK(r == USB_OK && IsoMasks(&mic) == 0x7802 && IsoOf(&mic)->Sp.Timed,
          "an IN of 176 bytes in 1, the interrupt endpoint having surely ended (record 0129)");
    CloseIf(&mic);
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 100, 1);
    CHECK(r == USB_OK && !IsoOf(&mic)->Sp.Timed && IsoMasks(&mic) == 0xE008, "an IN of 100 bytes in 3, its complete-splits after all of them");
    CloseIf(&key[0]);
    CloseIf(&mic);
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 175, 1);
    CHECK(r == USB_OK && IsoMasks(&mic) == 0x1C01, "with the interrupt endpoint closed, 175 bytes in 0, all of it");
    r = TryOpen(&fb, Low, USB_EP_ISOCH, 3, 1, 1, 176, 1);
    CHECK(r == USB_OK && IsoMasks(&fb) == 0x7802, "and 176 bytes in 1");
    r = TryOpen(&key[0], kbd, USB_EP_INTERRUPT, 1, 1, 1, 8, 1);
    CHECK(r == USB_OK && (Caps(&key[0]) & 0xFF) == 0x08, "an interrupt endpoint after it: in 3, not in 0");
    r = TryOpen(&key[1], kbd, USB_EP_INTERRUPT, 2, 1, 1, 64, 1);
    CHECK(r == USB_OK && (Caps(&key[1]) & 0xFF) != 0x01, "nor the next one");
    CheckWhole();
    CloseIf(&key[1]);
    CloseIf(&key[0]);
    CloseIf(&fb);
    CloseIf(&mic);
    CloseIf(&out);
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");

    Case = "split isochronous pipes side by side: a hub's status endpoint";
    r = TryOpen(&out, Low, USB_EP_ISOCH, 1, 1, 1, 175, 1);
    CHECK(r == USB_OK && IsoMasks(&out) == 0x1C01, "an IN of 175 bytes in microframe 0");
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 550, 1);
    CHECK(r == USB_OK && IsoMasks(&mic) == 0xF802, "an IN of 550 bytes from 1, its complete-splits in 3 to 7");
    kbd->IsHub = 1;
    r = TryOpen(&key[0], kbd, USB_EP_INTERRUPT, 1, 1, 1, 1, 1);
    kbd->IsHub = 0;
    CHECK(r == USB_OK && (Caps(&key[0]) & 0x0E) != 0,
          "a full-speed hub's status endpoint over the budget with the IN or after it, not in 0 before it");
    CloseIf(&key[0]);
    CloseIf(&mic);
    CloseIf(&out);
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");

    Case = "split isochronous pipes side by side: what does not fit";
    r = TryOpen(&big, Low, USB_EP_ISOCH, 1, 1, 1, 700, 1);
    CHECK(r == USB_OK && IsoMasks(&big) == 0xFC01, "an IN of 700 bytes in microframes 0 to 3");
    r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 100, 1);
    CHECK(r == USB_ERR_NOBW, "an IN of 100 bytes refused: its complete-splits would cross the frame after 3");
    r = TryOpen(&out, Low, USB_EP_ISOCH, 3, 0, 1, 200, 1);
    CHECK(r == USB_OK && IsoMasks(&out) == 0x0030, "an OUT of 200 bytes admitted in 4 and 5");
    r = TryOpen(&fb, Low, USB_EP_ISOCH, 4, 0, 1, 200, 1);
    CHECK(r == USB_ERR_NOBW, "another refused");
    CheckWhole();
    CloseIf(&out);
    CloseIf(&big);
    CHECK(Tts() == 0 && LoadSum() == 0, "the tables empty after the last close");
    Down();
}

/*
 * A translator's periodic side in one frame slot, written from USB 2.0,
 * sections 11.18.2 to 11.18.8, for record 0129 and not from the core's own
 * check. The start-splits of the open pipes arrive in the controller's
 * order; each transaction runs on the bus behind the one before, not before
 * the microframe after its start-split's, as long as its worst case or
 * shorter, and with Bulk a low-speed control transaction may begin whenever
 * the bus is free but in the frame's first microframe. An entry with what
 * a transaction gave in a microframe, one also where a translator would
 * still answer NYET, which is the stricter, is kept for the next one, in the order
 * they came. The complete-splits of that microframe look for theirs in the
 * controller's order and free the ones before it. Counts the results
 * freed so, the pipes whose last complete-split came too soon and the
 * parts of an isochronous IN not fetched.
 * Seed varies the lengths; 0: all as long as they can be. Order gives the
 * queue heads of one node and one microframe in either order.
 */
typedef struct _SIMT {
    const USB_SPLIT *S;
    BOOLEAN Iso, In;
    ULONG   Rank, Period;
    ULONG   From, To;           /* its time on the bus, ns */
    ULONG   Got;                /* microframes of its data fetched */
    BOOLEAN Done;
} SIMT;

static ULONG SimRand(ULONG *Seed)
{
    *Seed = *Seed * 1103515245UL + 12345UL;
    return (*Seed >> 16) & 0x7FFF;
}

static BOOLEAN SimBefore(const SIMT *A, const SIMT *B, BOOLEAN Order)
{
    if (A->Iso != B->Iso) {
        return A->Iso;
    }
    if (A->Iso) {
        return (BOOLEAN)(A->S->Start != B->S->Start ? A->S->Start < B->S->Start : A->Rank < B->Rank);
    }
    if (A->Period != B->Period) {
        return (BOOLEAN)(A->Period > B->Period);
    }
    if (A->S->Start != B->S->Start) {
        return (BOOLEAN)(A->S->Start < B->S->Start);
    }
    return (BOOLEAN)(Order ? A->Rank > B->Rank : A->Rank < B->Rank);
}

static ULONG SimSlot(USB_PIPE *P, ULONG Pipes, ULONG Slot, BOOLEAN Bulk, BOOLEAN Order, ULONG Seed)
{
    static SIMT t[16];
    ULONG n = 0, i, j, u, now = 4000, bad = 0;
    ULONG control = UsbSchedBusTime(USB_SPEED_LOW, FALSE, TRUE, 8, 4 * 669, TRUE);

    for (i = 0; i < Pipes; i++) {
        SIMT x;
        if (P[i].HcPriv == NULL) {
            continue;
        }
        memset(&x, 0, sizeof(x));
        x.Iso = (BOOLEAN)(P[i].Type == USB_EP_ISOCH);
        x.In = (BOOLEAN)(P[i].DirIn != 0);
        x.S = x.Iso ? &((EISO *)P[i].HcPriv)->Sp : &((EQH *)P[i].HcPriv)->Split;
        x.Rank = x.Iso ? ((EISO *)P[i].HcPriv)->Rank : i;
        for (x.Period = 1; !x.Iso && x.Period * 2 <= (ULONG)x.S->Node + 1; x.Period *= 2) {
        }
        if (!x.Iso && Slot % x.Period != x.S->Node + 1 - x.Period) {
            continue;
        }
        for (j = n++; j > 0 && SimBefore(&x, &t[j - 1], Order); j--) {
            t[j] = t[j - 1];
        }
        t[j] = x;
    }
    /* the start-splits: microframe by microframe, the controller's order in each */
    for (u = 0; u < 8; u++) {
        for (i = 0; i < n; i++) {
            ULONG len = t[i].S->FsTime;
            if (t[i].S->Start != u) {
                continue;
            }
            if (now < u * 125000UL) {
                now = u * 125000UL + ((Bulk && (Seed == 0 || (SimRand(&Seed) & 1))) ? control - 1 : 0);
            }
            if (Seed != 0 && (SimRand(&Seed) & 1)) {
                len = 6000 + SimRand(&Seed) % (len - 5999);
            }
            t[i].From = now;
            now += len;
            t[i].To = now;
        }
    }
    /* the complete-splits in microframe u of the schedule's frame look at
       what stands since bus microframe u - 2 */
    for (u = 2; u < 8; u++) {
        ULONG from = (u - 2) * 125000UL, to = from + 125000UL, gone = 0;
        for (i = 0; i < n; i++) {
            if (t[i].Done || !(t[i].S->Cmask & (1U << u))) {
                continue;
            }
            /* its entry, if there is one: a part, or the end */
            if (t[i].From < to && t[i].To > from) {
                BOOLEAN end = (BOOLEAN)(t[i].To <= to);
                if (t[i].From < gone) {
                    bad++;                  /* freed by a later one */
                    t[i].Done = TRUE;
                    continue;
                }
                gone = t[i].From;
                t[i].Got++;
                t[i].Done = end;
            }
        }
    }
    for (i = 0; i < n; i++) {
        if (!t[i].Done && (!t[i].Iso || (t[i].In && t[i].S->Timed))) {
            bad++;
        }
        /* every part of an IN, one for each microframe it ran in */
        if (t[i].Done && t[i].Iso && t[i].In) {
            bad += t[i].Got != (t[i].To - 1) / 125000UL - t[i].From / 125000UL + 1;
        }
    }
    return bad;
}

/* every slot, long and in Tries random lengths, bulk or not, both orders */
static ULONG SimAll(USB_PIPE *P, ULONG Pipes, ULONG Tries, ULONG Seed)
{
    ULONG s, i, bad = 0;

    for (s = 0; s < USB_SCHED_FRAMES; s++) {
        for (i = 0; i < 4 * (Tries + 1); i++) {
            bad += SimSlot(P, Pipes, s, (BOOLEAN)(i & 1), (BOOLEAN)((i >> 1) & 1), i < 4 ? 0 : Seed + s * 977 + i * 31 + 1);
        }
    }
    return bad;
}

/*
 * Split pipes opened and closed in many orders on one translator: after
 * each step the translator's bytes are those of its open pipes and within
 * its budget, no complete-split passes the frame, no isochronous IN starts
 * one or two microframes after an interrupt pipe, and a long isochronous
 * pipe that shares its first microframe is sent after all that start there.
 */
#define MIX 10
#ifndef MIX_SEED
#define MIX_SEED 12345
#endif
static void IsoMixed(void)
{
    static USB_PIPE p[MIX];
    static const UCHAR every[] = { 1, 1, 2, 4, 8, 8, 10, 32 };
    USB_DEV *slow, *hub;
    ULONG timed = 0, steps = 0, lost = 0, refused = 0;
    static const USHORT sizes[] = { 3, 40, 100, 175, 200, 392, 588, 900 };
    static const USHORT cap[8] = { 188, 188, 188, 188, 188, 188, 29, 0 };
    ULONG seed = MIX_SEED, step, i, j, u, bad = 0, opened = 0, shared = 0;

    Up("split pipes opened and closed in many orders");
    Low->Speed = USB_SPEED_FULL;
    slow = MkDev(3, USB_SPEED_LOW, 8, Hub, 4);
    hub = MkDev(4, USB_SPEED_FULL, 8, Hub, 5);
    hub->IsHub = 1;
    for (step = 0; step < 4000 && bad == 0; step++) {
        static ULONG all[USB_SCHED_FRAMES * 8];
        ULONG kind;
        NEndpoint = 0;      /* CheckWhole's list, not used here */
        seed = seed * 1103515245UL + 12345UL;
        i = (seed >> 16) % MIX;
        kind = (seed >> 24) & 3;
        if (p[i].HcPriv != NULL) {
            EhciPipeClose(&p[i]);
            p[i].HcPriv = NULL;
        } else if (kind == 0) {
            BOOLEAN marked = (BOOLEAN)(E->Tts != NULL && TtOf()->Timed != 0);
            int r = i == 0 ? TryOpen(&p[i], hub, USB_EP_INTERRUPT, 1, 1, 255, 1, 1) :
                    TryOpen(&p[i], (i & 1) ? slow : Low, USB_EP_INTERRUPT, (UCHAR)(i + 1), 1,
                            every[(seed >> 20) & 7], 8, 1);
            opened += r == USB_OK;
            refused += marked && r != USB_OK;
        } else {
            opened += TryOpen(&p[i], Low, USB_EP_ISOCH, (UCHAR)(i + 1), (UCHAR)(kind == 1), 1,
                              sizes[(seed >> 20) & 7], 1) == USB_OK;
        }
        memset(all, 0, sizeof(all));
        for (i = 0; i < MIX; i++) {
            BOOLEAN iso = (BOOLEAN)(p[i].Type == USB_EP_ISOCH);
            const USB_SPLIT *s;
            ULONG rem, per, slot;
            if (p[i].HcPriv == NULL) {
                continue;
            }
            s = iso ? &((EISO *)p[i].HcPriv)->Sp : &((EQH *)p[i].HcPriv)->Split;
            for (per = 1; !iso && per * 2 <= (ULONG)s->Node + 1; per *= 2) {
            }
            for (u = s->Start, rem = s->FsBytes; rem != 0 && u < 8; u++) {
                ULONG c = (u == s->Start && s->First != 0) ? s->First : 188;
                c = rem < c ? rem : c;
                for (slot = iso ? 0 : s->Node + 1 - per; slot < USB_SCHED_FRAMES; slot += per) {
                    all[slot * 8 + u] += c;
                }
                rem -= c;
            }
            bad += rem != 0;
            timed += s->Timed;
            if (iso && p[i].DirIn && s->Cmask != 0xFC) {
                /* complete-splits to two microframes after the last byte's first one */
                bad += (s->Cmask >> (u + 4)) != 0 || (s->Cmask & (1U << (u + 3))) == 0;
            }
            bad += iso && !p[i].DirIn && (s->Smask & 0x80) != 0;
            shared += s->First != 0;
            for (j = 0; j < MIX; j++) {
                const USB_SPLIT *o;
                BOOLEAN oiso = (BOOLEAN)(p[j].Type == USB_EP_ISOCH);
                if (j == i || p[j].HcPriv == NULL) {
                    continue;
                }
                o = oiso ? &((EISO *)p[j].HcPriv)->Sp : &((EQH *)p[j].HcPriv)->Split;
                if (!iso && oiso && p[j].DirIn && TtOf()->Timed == 0) {
                    bad += o->Start == s->Start + 1 || o->Start == s->Start + 2;
                }
                /* but a hub's status pipe forced over the budget */
                if (iso && s->First != 0 && o->Start == s->Start && j != 0) {
                    bad += oiso ? ((EISO *)p[j].HcPriv)->Rank >= ((EISO *)p[i].HcPriv)->Rank : !s->Timed;
                }
            }
        }
        for (u = 0; u < USB_SCHED_FRAMES * 8; u++) {
            bad += E->Tts != NULL ? TtOf()->Bytes[u] != all[u] : all[u] != 0;
            bad += all[u] > cap[u & 7] && p[0].HcPriv == NULL;
        }
        if (E->Tts != NULL && TtOf()->Timed != 0) {
            steps++;
            lost += SimAll(p, MIX, 3, seed);
        }
    }
    CHECK(bad == 0, "every step within the budget and in order");
    CHECK(timed > 50 && steps > 50, "many ordered by their times");
    CHECK(lost == 0, "and no result lost by the model of a translator");
    printf("ordered by times: %lu steps, %lu interrupt pipes refused then\n", (unsigned long)steps,
           (unsigned long)refused);
    CHECK(opened > 500 && shared > 50, "many opened, some sharing their first microframe");
    for (i = 0; i < MIX; i++) {
        CloseIf(&p[i]);
    }
    CHECK(Tts() == 0 && LoadSum() == 0, "all given back");
    Down();
}

/*
 * Record 0128: a microphone beside interrupt pipes behind one hub. Each row
 * is a set of interrupt pipes, opened first as Windows does, and what a
 * stereo microphone at 48 kHz gets.
 */
typedef struct _KEYROW {
    const char *Name;
    UCHAR   Slow[4], Every[4], Size[4];     /* Size 0: no such pipe; 1: a hub's status pipe */
    ULONG   Masks;                          /* the microphone's with playback of 192 bytes, 0: refused */
    ULONG   Fed;                            /* the same with a feedback endpoint open before it */
    ULONG   Short;                          /* the orders of opening in which not all three open, a bit each */
} KEYROW;

static const KEYROW KeyRows[] = {
    { "a full-speed keyboard, 1 ms", { 0 }, { 1 }, { 8 }, 0x7802, 0x7802, 0 },
    { "a full-speed keyboard, 2 ms", { 0 }, { 2 }, { 8 }, 0x7802, 0x7802, 0 },
    { "a full-speed keyboard, 8 ms", { 0 }, { 10 }, { 8 }, 0x7802, 0x7802, 0 },
    { "a full-speed keyboard, 32 ms", { 0 }, { 32 }, { 64 }, 0x7802, 0x7802, 0 },
    { "a low-speed keyboard, 8 ms", { 1 }, { 10 }, { 8 }, 0x7802, 0xF004, 0 },
    { "a low-speed keyboard and mouse, 8 ms", { 1, 1 }, { 10, 10 }, { 8, 4 }, 0x7802, 0, 0xFE },
    { "a full-speed keyboard and mouse, 8 ms", { 0, 0 }, { 10, 10 }, { 8, 4 }, 0x3C01, 0x3C01, 0 },
    { "a keyboard of 8 ms, a mouse of 1", { 0, 0 }, { 10, 1 }, { 8, 8 }, 0x3C01, 0x3C01, 0 },
    { "a mouse of 1 ms, a keyboard of 8", { 0, 0 }, { 1, 10 }, { 8, 8 }, 0x7802, 0x7802, 0 },
    { "two pipes of 1 ms", { 0, 0 }, { 1, 1 }, { 8, 8 }, 0x3C01, 0x3C01, 0 },
    { "a receiver of 8, 2 and 2 ms", { 0, 0, 0 }, { 8, 2, 2 }, { 8, 8, 32 }, 0x3C01, 0x3C01, 0xC8 },
    { "a hub, a keyboard and a mouse", { 0, 0, 0 }, { 255, 10, 10 }, { 1, 8, 4 }, 0x3C01, 0x3C01, 0xC8 },
    { "a hub, low-speed keyboard and mouse, a pad", { 0, 1, 1, 0 }, { 255, 10, 10, 8 }, { 1, 8, 4, 16 }, 0, 0, 0xFE },
    { "three pipes of 1 ms", { 0, 0, 0 }, { 1, 1, 1 }, { 8, 8, 8 }, 0x3C01, 0x3C01, 0xC8 }
};

static int KeyOpen(USB_PIPE *K, const KEYROW *R, ULONG I, USB_DEV **Dev)
{
    USB_DEV *d = R->Size[I] == 1 ? Dev[2] : Dev[R->Slow[I]];

    return TryOpen(K, d, USB_EP_INTERRUPT, (UCHAR)(I + 1), 1, R->Every[I], R->Size[I], 1);
}

static void IsoAfterKeys(void)
{
    static USB_PIPE k[4], s[3], all[7];
    static const UCHAR order[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
    USB_DEV *dev[3];
    ULONG row, o, i, n, got = 0, tried = 0;
    char what[160];

    Up("a microphone beside interrupt pipes behind one hub");
    Low->Speed = USB_SPEED_FULL;
    dev[0] = Low;
    dev[1] = MkDev(3, USB_SPEED_LOW, 8, Hub, 4);
    dev[2] = MkDev(4, USB_SPEED_FULL, 8, Hub, 5);
    dev[2]->IsHub = 1;
    for (row = 0; row < sizeof(KeyRows) / sizeof(KeyRows[0]); row++) {
        const KEYROW *w = &KeyRows[row];
        for (o = 0; o < 14; o++) {
            /* 0 and 1: playback, and with 1 its feedback, then the
               microphone; 2 to 7: the three in each order; 8 to 13: the same
               and the interrupt pipes after them */
            BOOLEAN first = (BOOLEAN)(o < 8);
            ULONG capt[4], next[4], node[4];
            int r = USB_OK;

            memset(k, 0, sizeof(k));
            memset(s, 0, sizeof(s));
            for (n = 0; first && n < 4 && w->Size[n] != 0; n++) {
                CHECK(KeyOpen(&k[n], w, n, dev) == USB_OK, w->Name);
                capt[n] = Caps(&k[n]);
            }
            for (i = 0; i < n; i++) {
                next[i] = ((EQH *)k[i].HcPriv)->Qh[0];
                node[i] = ((EQH *)k[i].HcPriv)->Node;
            }
            for (i = 0; i < 3; i++) {
                ULONG x = o < 2 ? i : order[(o - 2) % 6][i];
                if (x == 1 && o == 0) {
                    continue;
                }
                r = x == 0 ? TryOpen(&s[0], Low, USB_EP_ISOCH, 1, 0, 1, 192, 1) :
                    x == 1 ? TryOpen(&s[1], Low, USB_EP_ISOCH, 1, 1, 1, 3, 1) :
                             TryOpen(&s[2], Low, USB_EP_ISOCH, 2, 1, 1, 192, 1);
                if (x == 2 && o < 2) {
                    ULONG want = o == 0 ? w->Masks : w->Fed;
                    sprintf(what, "%s%s: masks %04lX", w->Name, o ? ", with feedback" : "", (unsigned long)IsoMasks(&s[2]));
                    CHECK(want == 0 ? r == USB_ERR_NOBW : r == USB_OK && IsoMasks(&s[2]) == want, what);
                    if (r == USB_OK) {
                        CHECK((SitdWord(&s[2], 2) & 0xFFFF) == want, "its siTDs too");
                        CHECK(TtOf()->Timed != 0, "marked");
                    }
                }
            }
            for (i = 0; i < n; i++) {
                CHECK(Caps(&k[i]) == capt[i] && ((EQH *)k[i].HcPriv)->Qh[0] == next[i] &&
                      ((EQH *)k[i].HcPriv)->Node == node[i], "an interrupt pipe untouched");
            }
            for (n = 0; !first && n < 4 && w->Size[n] != 0; n++) {
                r = KeyOpen(&k[n], w, n, dev);
                sprintf(what, "%s after the streams, order %lu, pipe %lu", w->Name, (unsigned long)o, (unsigned long)n);
                CHECK(r == USB_OK, what);
            }
            tried++;
            i = s[0].HcPriv != NULL && s[1].HcPriv != NULL && s[2].HcPriv != NULL;
            got += i;
            sprintf(what, "%s, order %lu: %s", w->Name, (unsigned long)o, i ? "all open" : "not all open");
            CHECK(o == 0 || (i != 0) == (((w->Short >> o) & 1) == 0), what);
            if (E->Tts != NULL && TtOf()->Timed != 0) {
                memcpy(all, k, sizeof(k));
                memcpy(all + 4, s, sizeof(s));
                sprintf(what, "%s, order %lu: no result lost", w->Name, (unsigned long)o);
                CHECK(SimAll(all, 7, 20, row * 100 + o) == 0, what);
            }
            NEndpoint = 0;
            for (i = 0; i < 3; i++) {
                CloseIf(&s[(i + o) % 3]);
            }
            for (i = 0; i < 4; i++) {
                CloseIf(&k[(i + o) % 4]);
            }
            CHECK(Tts() == 0 && LoadSum() == 0, "given back");
        }
    }
    printf("streams beside interrupt pipes: all three open in %lu of %lu\n", (unsigned long)got, (unsigned long)tried);
    Down();
}

/* RdcUsbIsoBeforeInterrupt 0: a microphone starts after interrupt pipes and
   before none; at 1 the driver's log says when it does, and at its close how
   many interrupt transactions failed meanwhile */
static void BeforeSwitch(void)
{
    static USB_PIPE k[4], out, mic;
    static USB_XFER x[4];
    static BOOLEAN was[sizeof(KeyRows) / sizeof(KeyRows[0])];
    USB_DEV *dev[3];
    ULONG row, n, pass, on, slot;
    OS_IRQL irql;
    int r;
    char what[160];

    for (pass = 0; pass < 2; pass++) {
        on = !pass;
        Up(on ? "a microphone before an interrupt pipe, on" : "a microphone before an interrupt pipe, off");
        Hc->Set[RDCU_SET_ISO_BEFORE_INTERRUPT] = on;
        Low->Speed = USB_SPEED_FULL;
        dev[0] = Low;
        dev[1] = MkDev(3, USB_SPEED_LOW, 8, Hub, 4);
        dev[2] = MkDev(4, USB_SPEED_FULL, 8, Hub, 5);
        dev[2]->IsHub = 1;
        for (row = 0; row < sizeof(KeyRows) / sizeof(KeyRows[0]); row++) {
            const KEYROW *w = &KeyRows[row];
            BOOLEAN before;
            memset(k, 0, sizeof(k));
            for (n = 0; n < 4 && w->Size[n] != 0; n++) {
                CHECK(KeyOpen(&k[n], w, n, dev) == USB_OK, w->Name);
            }
            CHECK(TryOpen(&out, Low, USB_EP_ISOCH, 1, 0, 1, 192, 1) == USB_OK, "playback");
            NLines = 0;
            r = TryOpen(&mic, Low, USB_EP_ISOCH, 2, 1, 1, 192, 1);
            before = (BOOLEAN)(r == USB_OK && ((EISO *)mic.HcPriv)->Sp.Before);
            if (on) {
                was[row] = before;
            }
            CHECK(!before || on, "never before one when off");
            before = was[row];
            sprintf(what, "%s: %s", w->Name, r == USB_OK ? "open" : "refused");
            CHECK((r == USB_OK) == (w->Masks != 0 && (on || !before)), what);
            CHECK(Logged("sent before an interrupt endpoint") == (r == USB_OK && before), "the log says so when it is");
            if (r == USB_OK && before && row == 6) {
                /* a report that came after a failed try, one at the first,
                   one that never came */
                static const ULONG tok[] = { TOK_XACT | TOK_CERR3, TOK_CERR3, TOK_HALTED | TOK_XACT };
                EQH *q = (EQH *)k[0].HcPriv;
                ULONG i;
                for (i = 0; i < 3; i++) {
                    memset(&x[i], 0, sizeof(x[i]));
                    x[i].Pipe = &k[0];
                    x[i].Buf = Mem;
                    x[i].Phys = 0x100000;
                    x[i].Length = 8;
                    r = UsbSubmit(&x[i]);
                    CHECK(r == USB_OK, "an interrupt transfer");
                    if (r != USB_OK) {
                        break;
                    }
                    irql = HsLock(Hc);
                    slot = x[i].Hc[2];
                    q->Td[slot][2] = tok[i];
                    CheckQueue(q);
                    HsUnlock(Hc, irql);
                }
                CHECK(E->Tts->Errors == 2, "two counted");
                /* and one of a request whose second qTD is still to come */
                q = (EQH *)k[1].HcPriv;
                memset(&x[3], 0, sizeof(x[3]));
                x[3].Pipe = &k[1];
                x[3].Buf = Mem;
                x[3].Phys = 0x100000;
                x[3].Length = 20480 + 8;
                CHECK(UsbSubmit(&x[3]) == USB_OK && x[3].Hc[0] == 2, "a request of two qTDs");
                irql = HsLock(Hc);
                q->Td[x[3].Hc[2]][2] = TOK_XACT | TOK_CERR3;
                CheckQueue(q);
                CheckQueue(q);
                HsUnlock(Hc, irql);
                CHECK(E->Tts->Errors == 2, "not counted before its end");
            }
            NLines = 0;
            CloseIf(&mic);
            CHECK(Logged("closed; ") == (on && before), "and at its close");
            if (on && row == 6) {
                CHECK(Logged("closed; 3 interrupt transaction(s) failed"), "with the count");
            }
            NEndpoint = 0;
            CloseIf(&out);
            for (n = 0; n < 4; n++) {
                CloseIf(&k[n]);
            }
        }
        CHECK(Tts() == 0 && LoadSum() == 0, "given back");
        Down();
    }
}

/* TtClear on both sides of each of its limits: to the nanosecond in time,
   and one later */
static void ClearLimits(void)
{
    static USB_PIPE key[1], out;
    ULONG other = UsbSchedBusTime(USB_SPEED_LOW, FALSE, TRUE, 8, 669, TRUE) + 2000UL;
    ULONG first;
    TT_CHECK c;
    USB_SPLIT s;

    Up("the limits of an order by times");
    Low->Speed = USB_SPEED_FULL;
    CHECK(TryOpen(&key[0], Low, USB_EP_INTERRUPT, 1, 1, 1, 8, 1) == USB_OK, "an interrupt pipe in microframe 0");
    CHECK(TryOpen(&out, Low, USB_EP_ISOCH, 2, 0, 1, 8, 1) == USB_OK, "a stream late in the frame");
    c.Ehci = E;
    c.Tt = E->Tts;
    c.Iso = TRUE;
    c.In = TRUE;
    first = ((EQH *)key[0].HcPriv)->Split.FsTime;

    /* an isochronous IN in microframe 1, its last complete-split in 4: bus
       microframe Y3, which begins at 375 us */
    memset(&s, 0, sizeof(s));
    s.Start = 1;
    s.Cmask = 0x18;
    s.FsTime = 375000UL - 125000UL - other;
    CHECK(TtClear(&s, &c), "an IN that ends as the microframe of its last complete-split begins");
    s.FsTime++;
    CHECK(!TtClear(&s, &c), "and not one later");

    /* the interrupt pipe before an IN in microframe 1: by 125 us */
    s.FsTime = 1000;
    s.Cmask = 0xF8;
    ((EQH *)key[0].HcPriv)->Split.FsTime = 125000UL - 4000UL;
    CHECK(TtClear(&s, &c), "an interrupt pipe that ends as the IN's microframe begins");
    ((EQH *)key[0].HcPriv)->Split.FsTime++;
    CHECK(!TtClear(&s, &c), "and not one later");
    s.Start = 3;
    s.Cmask = 0xE0;
    CHECK(TtClear(&s, &c), "three microframes apart they do not meet");

    /* an interrupt pipe in microframe 0 after an IN there: by 375 us */
    ((EQH *)key[0].HcPriv)->Split.FsTime = first;
    s.Start = 0;
    s.Cmask = 0xFC;
    s.FsTime = 375000UL - 4000UL - first;
    CHECK(TtClear(&s, &c), "an interrupt pipe that ends as the translator gives it up");
    s.FsTime++;
    CHECK(!TtClear(&s, &c), "and not one later");

    /* another in microframe 1 of the same frames: of one period in the
       order of their start-splits; of a longer one first in the list */
    s.FsTime = 1000;
    s.Start = 1;
    s.Cmask = 0x38;
    c.Iso = FALSE;
    ((EQH *)key[0].HcPriv)->Split.FsTime = 125000UL - 4000UL + 1;
    s.Node = 0;
    CHECK(TtClear(&s, &c), "one of the same period");
    s.Node = 1;
    CHECK(!TtClear(&s, &c), "not one of a longer period");
    ((EQH *)key[0].HcPriv)->Split.FsTime--;
    CHECK(TtClear(&s, &c), "but when the first has ended");
    ((EQH *)key[0].HcPriv)->Split.FsTime = first;
    CloseIf(&out);
    CloseIf(&key[0]);
    Down();
}

/* With no isochronous IN on the translator an interrupt pipe takes the
   place the search gives with no order kept and nothing asked: what every
   release before record 0126 gave it. */
static void InterruptsAsBefore(void)
{
    static USB_PIPE p[12];
    static ULONG load[USB_SCHED_FRAMES * 8], time[USB_SCHED_FRAMES];
    static USHORT bytes[USB_SCHED_FRAMES * 8];
    static USB_SPLIT was[12];
    static const UCHAR every[] = { 1, 1, 1, 2, 4, 10, 32, 255 };
    static const UCHAR sizes[] = { 4, 8, 16, 64 };
    USB_DEV *dev[3];
    ULONG seed = 777, step, i, n, bad = 0, opened = 0, forced = 0;
    ULONG age[12];

    Up("interrupt pipes with no isochronous IN placed as before");
    memset(load, 0, sizeof(load));
    memset(time, 0, sizeof(time));
    memset(bytes, 0, sizeof(bytes));
    Low->Speed = USB_SPEED_FULL;
    dev[0] = Low;
    dev[1] = MkDev(3, USB_SPEED_LOW, 8, Hub, 4);
    dev[2] = MkDev(4, USB_SPEED_FULL, 8, Hub, 5);
    dev[2]->IsHub = 1;
    for (step = 0; step < 8000 && bad == 0; step++) {
        i = SimRand(&seed) % 12;
        NEndpoint = 0;
        if (p[i].HcPriv != NULL && (SimRand(&seed) & 3) != 0) {
            continue;       /* mostly open, so that the budget runs out */
        } else if (p[i].HcPriv != NULL) {
            EhciPipeClose(&p[i]);
            p[i].HcPriv = NULL;
            UsbSchedFreeSplit(load, time, bytes, &was[i]);
        } else {
            USB_DEV *d = dev[i % 3 == 0 ? 2 : i & 1];
            ULONG x = SimRand(&seed);
            UCHAR iv = d->IsHub ? 1 : every[x & 7];
            int r = TryOpen(&p[i], d, USB_EP_INTERRUPT, (UCHAR)(i + 1), (UCHAR)((x >> 3) & 1), iv,
                            (USHORT)(d == dev[1] ? 8 : sizes[(x >> 4) & 3]), 1);
            int q;
            SplitTimes(&p[i], FALSE, &was[i]);
            q = UsbSchedPlaceSplit(load, time, bytes, UsbSchedPeriod(d->Speed, iv), FALSE, &was[i]);
            if (q == USB_ERR_NOBW && d->IsHub) {
                forced++;
                q = UsbSchedPlaceSplit(load, time, bytes, UsbSchedPeriod(d->Speed, iv), TRUE, &was[i]);
            }
            bad += q != r;
            if (r == USB_OK && q == USB_OK) {
                age[i] = step;
                opened++;
                bad += ((EQH *)p[i].HcPriv)->Split.Node != was[i].Node || (Caps(&p[i]) & 0xFFFF) !=
                       (ULONG)(was[i].Smask | (was[i].Cmask << 8));
            }
        }
        /* the controller's order in each node: that of the start-splits, the
           newest first in one microframe, every link word whole and the
           last one on to the next node */
        for (n = 0; n < USB_SCHED_NODES; n++) {
            const EQH *h = E->TreeFirst[n];
            ULONG word = E->Tree[n][0];
            ULONG on = n == 0 ? LINK_T : E->TreePhys[UsbSchedParent(n)] | LINK_QH;
            for (; h != NULL; h = h->NodeNext) {
                const EQH *next = h->NodeNext;
                bad += word != (h->QhPhys | LINK_QH);
                word = h->Qh[0];
                if (next != NULL) {
                    bad += next->Split.Start < h->Split.Start ||
                           (next->Split.Start == h->Split.Start &&
                            age[next->Pipe - p] > age[h->Pipe - p]);
                }
            }
            bad += (n == 0 && (word & LINK_T)) ? 0 : word != on;
        }
        bad += memcmp(load, E->Load, sizeof(load)) != 0;
        if (E->Tts != NULL) {
            bad += memcmp(time, E->Tts->Time, sizeof(time)) != 0 || memcmp(bytes, E->Tts->Bytes, sizeof(bytes)) != 0;
        }
    }
    CHECK(bad == 0, "every node, mask and charge the same, a node's in the order of their start-splits");
    printf("interrupt pipes as before: %lu opened, %lu hubs over the budget\n", (unsigned long)opened, (unsigned long)forced);
    CHECK(opened > 500 && forced > 10, "many opened, some hubs over the budget");
    for (i = 0; i < 12; i++) {
        CloseIf(&p[i]);
    }
    CHECK(Tts() == 0 && LoadSum() == 0, "all given back");
    Down();
}

/*
 * A hub with a translator per port (design record 0046, sections 4 and
 * 10): with HubMtt set, as the hub class sets it at the hub's attach, a
 * split device's pipes are charged to the translator of its port (TtPort),
 * each with its own budget; with HubMtt clear, to the hub's single one,
 * port 0. A device behind a full-speed hub on a port takes that port's
 * translator, its TtHub and TtPort the high-speed hub's and the port's as
 * usbenum.c's UsbDevAttach gives them. The high-speed microframe table is
 * one for every translator. The queue head's and the siTD's Port Number is
 * the device's port in both organizations (EHCI 1.0, sections 3.6.2 and
 * 3.4.2).
 */
static USB_DEV *MttDev(ULONG Slot, UCHAR Addr, UCHAR Speed, UCHAR TtPort)
{
    return MkDev((int)Slot, Speed, Addr, Hub, TtPort);
}

/* the translator kept for Port, NULL when none */
static ETT *TtOfPort(UCHAR Port)
{
    ETT *t;

    for (t = E->Tts; t != NULL; t = t->Next) {
        if (t->Port == Port) {
            return t;
        }
    }
    return NULL;
}

/* the queue head's Hub Addr (dword 2, bits 22:16) the hub's, 5, and its
   Port Number (bits 29:23) Port (EHCI 1.0, section 3.6.2) */
static int QhTtPort(USB_PIPE *P, UCHAR Port)
{
    ULONG c = Caps(P);

    return ((c >> 16) & 0x7F) == 5 && ((c >> 23) & 0x7F) == Port;
}

/* high-speed isochronous OUT endpoints of one transaction every 8
   microframes, each charged in microframe 0 of every frame (IsoOpen),
   opened largest first until no more fit; answers how many */
static ULONG FillUframe0(USB_PIPE *P, ULONG Max)
{
    static const USHORT mps[] = { 1024, 256, 64, 16, 1 };
    ULONG n = 0;
    ULONG i;

    for (i = 0; i < sizeof(mps) / sizeof(mps[0]); i++) {
        while (n < Max && TryOpen(&P[n], Dev, USB_EP_ISOCH, (UCHAR)(n % 15 + 1), 0, 4, mps[i], 1) == USB_OK) {
            n++;
        }
    }
    return n;
}

static void BudgetMultiTt(void)
{
    static USB_PIPE p[12];
    static USB_PIPE hs[40];
    static USB_PIPE iso;
    USB_DEV *a, *b, *fsHub, *k1, *k2;
    USB_DEV *ports[2];
    USB_SPLIT alone;
    EISO *s;
    ETT *t;
    ETT *t1, *t2, *t3;
    ULONG i, j, nhs, held, dw;
    ULONG ss = UsbSchedSplitTime(FALSE, 0, EHCI_HOST_DELAY_NS);
    BOOLEAN full;
    UCHAR seen;
    int r;
    char what[120];

    Up("a translator per port");
    Hub->HubMtt = 1;
    a = MttDev(3, 8, USB_SPEED_LOW, 1);
    b = MttDev(4, 9, USB_SPEED_LOW, 2);
    seen = 0;
    for (i = 0; i < 4; i++) {
        r = TryOpen(&p[i], a, USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 1, 8, 1);
        CHECK(r == USB_OK && (Caps(&p[i]) & 0xFF) == (1UL << i),
              "port 1: a low-speed endpoint of 1 ms admitted, its start-split in microframe i");
        if (r == USB_OK) {
            seen |= (UCHAR)(Caps(&p[i]) & 0xFF);
        }
    }
    CHECK(seen == 0x0F, "port 1: start-splits in microframes 0 to 3");
    r = TryOpen(&p[4], a, USB_EP_INTERRUPT, 5, 1, 1, 8, 1);
    CHECK(r == USB_ERR_NOBW && p[4].HcPriv == NULL, "port 1: a fifth refused, USB_ERR_NOBW");
    r = TryOpen(&p[4], b, USB_EP_INTERRUPT, 5, 1, 1, 8, 1);
    CHECK(r == USB_OK && (Caps(&p[4]) & 0xFF) == 0x01,
          "port 2: the same endpoint admitted, its start-split in microframe 0: a translator of its own");
    t1 = TtOfPort(1);
    t2 = TtOfPort(2);
    CHECK(Tts() == 2 && t1 != NULL && t2 != NULL && t1->Hub == Hub && t2->Hub == Hub,
          "two translators, the hub's of ports 1 and 2");
    CHECK(t1 != NULL && t2 != NULL && t1->Pipes == 4 && t2->Pipes == 1, "four pipes on port 1's, one on port 2's");
    CHECK(t1 != NULL && t1->Bytes[0] == 167 && t1->Bytes[3] == 167 && t2 != NULL && t2->Bytes[0] == 167 &&
          t2->Bytes[1] == 0,
          "each translator's own bytes");
    for (i = 0; i < 5; i++) {
        CHECK(p[i].HcPriv != NULL && QhTtPort(&p[i], (UCHAR)(i < 4 ? 1 : 2)),
              "HubMtt 1: the queue head's hub address and Port Number the device's TtPort (EHCI 1.0, 3.6.2)");
    }
    CheckWhole();

    Case = "a translator per port: a full-speed hub on port 3";
    fsHub = MttDev(5, 10, USB_SPEED_FULL, 3);
    fsHub->IsHub = 1;
    k1 = MttDev(6, 11, USB_SPEED_FULL, 3);
    k1->Parent = fsHub;
    k2 = MttDev(7, 12, USB_SPEED_LOW, 3);
    k2->Parent = fsHub;
    r = TryOpen(&p[5], k1, USB_EP_INTERRUPT, 1, 1, 1, 8, 1);
    CHECK(r == USB_OK, "a full-speed child's endpoint admitted");
    r = TryOpen(&p[6], k2, USB_EP_INTERRUPT, 1, 1, 1, 8, 1);
    CHECK(r == USB_OK, "a low-speed child's endpoint admitted");
    t3 = TtOfPort(3);
    CHECK(Tts() == 3 && t3 != NULL && t3->Hub == Hub && t3->Pipes == 2,
          "both charged to one translator, the high-speed hub's of port 3");
    CHECK(p[5].HcPriv != NULL && p[6].HcPriv != NULL && QhTtPort(&p[5], 3) && QhTtPort(&p[6], 3),
          "their queue heads: the high-speed hub's address and port 3");
    CheckWhole();

    Case = "a translator per port: a close";
    EhciPipeClose(&p[4]);
    CHECK(Tts() == 2 && TtOfPort(2) == NULL, "port 2's translator freed with its pipe");
    CHECK(t1 != NULL && TtOfPort(1) == t1 && t1->Pipes == 4 && t1->Hub == Hub, "port 1's kept");

    Case = "a translator per port: the hub's device freed";
    r = TryOpen(&p[4], b, USB_EP_INTERRUPT, 5, 1, 1, 8, 1);
    CHECK(r == USB_OK && Tts() == 3, "port 2 again: its translator taken again");
    EhciDevFree(Hub);
    held = 0;
    for (t = E->Tts; t != NULL; t = t->Next) {
        if (t->Hub != NULL) {
            held++;
        }
    }
    CHECK(Tts() == 3 && held == 0 && TtOfPort(1) != NULL && TtOfPort(2) != NULL && TtOfPort(3) != NULL,
          "Hub cleared in every translator of the hub, ports 1, 2 and 3, the pipes still open");
    for (i = 0; i < 7; i++) {
        EhciPipeClose(&p[i]);
    }
    CHECK(Tts() == 0 && LoadSum() == 0, "all freed at their pipes' closes");

    Case = "one translator for the hub (HubMtt 0)";
    Hub->HubMtt = 0;
    for (i = 0; i < 4; i++) {
        r = TryOpen(&p[i], a, USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 1, 8, 1);
        CHECK(r == USB_OK && (Caps(&p[i]) & 0xFF) == (1UL << i),
              "port 1: a low-speed endpoint of 1 ms admitted, its start-split in microframe i");
    }
    r = TryOpen(&p[4], a, USB_EP_INTERRUPT, 5, 1, 1, 8, 1);
    CHECK(r == USB_ERR_NOBW, "port 1: a fifth refused");
    r = TryOpen(&p[4], b, USB_EP_INTERRUPT, 5, 1, 1, 8, 1);
    CHECK(r == USB_ERR_NOBW && p[4].HcPriv == NULL, "port 2: the fifth refused as well");
    t = E->Tts;
    CHECK(Tts() == 1 && t->Port == 0 && t->Hub == Hub && t->Pipes == 4, "one translator, port 0, four pipes");
    EhciPipeClose(&p[3]);
    r = TryOpen(&p[4], b, USB_EP_INTERRUPT, 5, 1, 1, 8, 1);
    CHECK(r == USB_OK && (Caps(&p[4]) & 0xFF) == 0x08, "port 2 admitted after a close, in the microframe freed");
    t = E->Tts;
    CHECK(Tts() == 1 && t->Port == 0 && t->Pipes == 4, "on the same translator");
    for (i = 0; i < 5; i++) {
        if (i != 3) {
            CHECK(p[i].HcPriv != NULL && QhTtPort(&p[i], (UCHAR)(i < 4 ? 1 : 2)),
                  "HubMtt 0: the queue head's hub address and Port Number the device's TtPort (EHCI 1.0, 3.6.2)");
            EhciPipeClose(&p[i]);
        }
    }
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");

    Case = "a translator per port: the microframe table shared";
    Hub->HubMtt = 1;
    ports[0] = a;
    ports[1] = b;
    for (j = 0; j < 2; j++) {
        char port = (char)('1' + j);
        nhs = FillUframe0(hs, sizeof(hs) / sizeof(hs[0]));
        full = TRUE;
        for (i = 0; i < USB_SCHED_FRAMES; i++) {
            if (E->Load[i * 8] + ss <= USB_SCHED_HS_LIMIT) {
                full = FALSE;
            }
        }
        sprintf(what, "high-speed endpoints (%lu) leave less than a start-split's %lu ns in microframe 0",
                (unsigned long)nhs, (unsigned long)ss);
        CHECK(nhs < sizeof(hs) / sizeof(hs[0]) && full, what);
        seen = 0;
        for (i = 0; i < 3; i++) {
            r = TryOpen(&p[i], ports[j], USB_EP_INTERRUPT, (UCHAR)(i + 1), 1, 1, 8, 1);
            sprintf(what, "port %c: admitted, its start-split not in microframe 0", port);
            CHECK(r == USB_OK && (Caps(&p[i]) & 0x01) == 0, what);
            if (r == USB_OK) {
                seen |= (UCHAR)(Caps(&p[i]) & 0xFF);
            }
        }
        sprintf(what, "port %c: start-splits in microframes 1 to 3", port);
        CHECK(seen == 0x0E, what);
        r = TryOpen(&p[3], ports[j], USB_EP_INTERRUPT, 4, 1, 1, 8, 1);
        sprintf(what, "port %c: a fourth refused, its translator's room only in microframe 0", port);
        CHECK(r == USB_ERR_NOBW && p[3].HcPriv == NULL, what);
        for (i = 0; i < nhs; i++) {
            EhciPipeClose(&hs[i]);
        }
        r = TryOpen(&p[3], ports[j], USB_EP_INTERRUPT, 4, 1, 1, 8, 1);
        sprintf(what, "port %c: the fourth admitted in microframe 0 once the high-speed endpoints close", port);
        CHECK(r == USB_OK && (Caps(&p[3]) & 0xFF) == 0x01, what);
        for (i = 0; i < 4; i++) {
            if (p[i].HcPriv != NULL) {
                EhciPipeClose(&p[i]);
            }
        }
        CHECK(Tts() == 0 && LoadSum() == 0, "given back");
    }

    Case = "a translator per port: a split isochronous stream";
    a->Speed = USB_SPEED_FULL;
    r = TryOpen(&iso, a, USB_EP_ISOCH, 1, 0, 1, 1023, 1);
    s = (EISO *)iso.HcPriv;
    CHECK(r == USB_OK && s != NULL && s->Sp.Smask == 0x3F && s->Sp.FsBytes == 1037,
          "port 1 alone: a full-speed isochronous OUT of 1,023 bytes, start-splits in microframes 0 to 5");
    memset(&alone, 0, sizeof(alone));
    if (s != NULL) {
        alone = s->Sp;
        CHECK(s->Tt != NULL && s->Tt->Port == 1 && s->Tt->Hub == Hub, "charged to port 1's translator");
    }
    EhciPipeClose(&iso);
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");
    r = TryOpen(&p[0], b, USB_EP_INTERRUPT, 1, 1, 1, 8, 1);
    CHECK(r == USB_OK && (Caps(&p[0]) & 0xFF) == 0x01, "port 2: a low-speed endpoint in microframe 0 first");
    r = TryOpen(&iso, a, USB_EP_ISOCH, 1, 0, 1, 1023, 1);
    s = (EISO *)iso.HcPriv;
    CHECK(r == USB_OK && s != NULL, "port 1: the stream admitted beside it, not avoided");
    if (s != NULL) {
        CHECK(s->Sp.Smask == alone.Smask && s->Sp.Cmask == alone.Cmask && s->Sp.Start == alone.Start &&
              s->Sp.Node == alone.Node && s->Sp.FsBytes == alone.FsBytes,
              "placed as with no endpoint on port 2");
        t1 = s->Tt;
        CHECK(t1 != NULL && t1->Port == 1 && t1->Hub == Hub && t1->Pipes == 1 && t1->Bytes[4] == 188 &&
              t1->Bytes[5] == 97,
              "its translator port 1's: 188 bytes in bus microframes 0 to 4, 97 in 5");
        CHECK(Tts() == 2 && TtOfPort(2) != NULL && TtOfPort(2)->Bytes[0] == 167,
              "port 2's translator its own: 167 bytes in bus microframe 0");
        dw = SitdWord(&iso, 1);
        CHECK(((dw >> 16) & 0x7F) == 5 && ((dw >> 24) & 0x7F) == 1,
              "HubMtt 1: the siTD's Hub Addr and Port Number the device's TtPort (EHCI 1.0, 3.4.2)");
    }
    EhciPipeClose(&iso);
    EhciPipeClose(&p[0]);
    CHECK(Tts() == 0 && LoadSum() == 0, "given back");
    Hub->HubMtt = 0;
    b->Speed = USB_SPEED_FULL;
    r = TryOpen(&iso, b, USB_EP_ISOCH, 1, 0, 1, 1023, 1);
    s = (EISO *)iso.HcPriv;
    CHECK(r == USB_OK && s != NULL && s->Tt != NULL && s->Tt->Port == 0,
          "HubMtt 0: a stream on port 2 charged to the hub's single translator");
    if (s != NULL) {
        dw = SitdWord(&iso, 1);
        CHECK(((dw >> 16) & 0x7F) == 5 && ((dw >> 24) & 0x7F) == 2,
              "HubMtt 0: the siTD's Hub Addr and Port Number the device's TtPort (EHCI 1.0, 3.4.2)");
    }
    EhciPipeClose(&iso);
    CHECK(Tts() == 0 && LoadSum() == 0, "the tables empty after the last close");
    Down();
}

/* ---- The controller running the schedule ------------------------------- */

/*
 * The device behind the root port, address 1, high speed: endpoint 0
 * answering GET_DESCRIPTOR with an 18-byte device descriptor and
 * SET_CONFIGURATION; a bulk IN (1) that sends its messages in packets, a
 * short packet ending each; a bulk OUT (2) that keeps what it is sent; an
 * interrupt IN (3) that NAKs until a report is ready; an isochronous IN (4)
 * and OUT (5). Each data toggle the host sends or expects is held against
 * the device's own (USB 2.0, section 8.6), so that a toggle the queue head
 * loses shows as an error.
 */
#define DEV_NAK     (-1)
#define DEV_STALL   (-2)
#define PID_OUT     0
#define PID_IN      1
#define PID_SETUP   2

static const UCHAR Desc[18] = {
    18, 1, 0x00, 0x02, 0, 0, 0, 64, 0x34, 0x12, 0x78, 0x56, 0x00, 0x01, 1, 2, 3, 1
};
static UCHAR SetupSeen[8];
static ULONG CtlOff, CtlTog, CtlStatus, ConfigSet;
static UCHAR InData[24000];
static ULONG InEnd[4], InMsgs, InMsg, InPos, InTog;
static UCHAR OutData[60000];
static ULONG OutLen, OutTog, OutPackets;
static ULONG OutZeros;          /* its packets of no data */
static int OutLastZero;         /* the last packet was one */
static int StallZero;           /* a packet of no data answered with a STALL */
static ULONG IntrReady, IntrTog, IntrSeq, IntrPolls, IntrUfMask;
static ULONG IsoInPos, IsoInUf[16];
static ULONG IsoOutN, IsoOutLen[8], IsoOutFrame[8], IsoOutUf[8], IsoOutAt;
static ULONG ToggleErrors, Strange;
static ULONG Babbles;            /* packets the controller model caught as babble */

static void DevReset(void)
{
    ULONG i;

    memset(SetupSeen, 0, sizeof(SetupSeen));
    CtlOff = CtlTog = CtlStatus = ConfigSet = 0;
    for (i = 0; i < sizeof(InData); i++) {
        InData[i] = (UCHAR)(i * 7 + 3);
    }
    InMsgs = InMsg = InPos = InTog = 0;
    memset(OutData, 0, sizeof(OutData));
    OutLen = OutTog = OutPackets = OutZeros = 0;
    OutLastZero = StallZero = 0;
    IntrReady = IntrTog = IntrSeq = IntrPolls = IntrUfMask = 0;
    IsoInPos = 0;
    IsoOutN = IsoOutAt = 0;
    ToggleErrors = Strange = 0;
    Babbles = 0;
}

/* Len: for SETUP and OUT the bytes the host sent; for IN the endpoint's
   maximum packet size, the most the device may send in one packet (USB
   2.0, section 5.5.3) -- never the room the host has left, which the
   device cannot know: a packet larger than that room is the controller's
   to catch as babble (ExecQh, ExecItd) */
static int SDevice(ULONG Addr, ULONG Ep, ULONG Pid, ULONG Tog, UCHAR *Buf, ULONG Len)
{
    ULONG n;

    if (Addr != 1) {
        Strange++;
        return DEV_NAK;
    }
    switch (Ep) {
    case 0:
        if (Pid == PID_SETUP) {
            if (Tog != 0 || Len != 8) {
                ToggleErrors++;
            }
            memcpy(SetupSeen, Buf, 8);
            CtlOff = 0;
            CtlTog = 1;
            return 8;
        }
        if ((SetupSeen[0] & 0x80) && Pid == PID_IN) {
            ULONG want = SetupSeen[6] | ((ULONG)SetupSeen[7] << 8);
            if (Tog != CtlTog) {
                ToggleErrors++;
            }
            n = sizeof(Desc) - CtlOff;
            if (n > want - CtlOff) {
                n = want - CtlOff;
            }
            if (n > Len) {
                n = Len;
            }
            memcpy(Buf, Desc + CtlOff, n);
            CtlOff += n;
            CtlTog ^= 1;
            return (int)n;
        }
        /* the status stage: a zero-length packet against the data stage's
           direction, DATA1 (USB 2.0, section 8.5.3) */
        if (Tog != 1) {
            ToggleErrors++;
        }
        if ((Pid == PID_OUT && Len != 0) || ((SetupSeen[0] & 0x80) ? Pid != PID_OUT : Pid != PID_IN)) {
            Strange++;
        }
        if (SetupSeen[0] == 0x00 && SetupSeen[1] == 9) {
            ConfigSet = SetupSeen[2];
        }
        CtlStatus++;
        return 0;
    case 1:
        if (Pid != PID_IN) {
            Strange++;
            return DEV_STALL;
        }
        if (InMsg >= InMsgs) {
            return DEV_NAK;
        }
        if (Tog != InTog) {
            ToggleErrors++;
        }
        n = InEnd[InMsg] - InPos;
        if (n > Len) {
            n = Len;
        }
        memcpy(Buf, InData + InPos, n);
        InPos += n;
        if (InPos == InEnd[InMsg]) {
            InMsg++;
        }
        InTog ^= 1;
        return (int)n;
    case 2:
        if (Pid != PID_OUT || OutLen + Len > sizeof(OutData)) {
            Strange++;
            return DEV_STALL;
        }
        if (Len == 0 && StallZero) {
            return DEV_STALL;
        }
        if (Tog != OutTog) {
            ToggleErrors++;
        }
        memcpy(OutData + OutLen, Buf, Len);
        OutLen += Len;
        OutPackets++;
        OutZeros += (Len == 0);
        OutLastZero = (Len == 0);
        OutTog ^= 1;
        return (int)Len;
    case 3:
        IntrPolls++;
        IntrUfMask |= 1UL << (Frx & 7);
        if (IntrReady == 0) {
            return DEV_NAK;
        }
        if (Tog != IntrTog) {
            ToggleErrors++;
        }
        IntrReady--;
        n = (Len < 8) ? Len : 8;
        memset(Buf, (int)(0x40 + IntrSeq), n);
        IntrSeq++;
        IntrTog ^= 1;
        return (int)n;
    case 4:
        /* packet i of the stream carries 100 * (i + 1) + i bytes */
        n = 100 * (IsoInPos % 8 + 1) + IsoInPos % 8;
        if (n > Len) {
            n = Len;
        }
        memset(Buf, (int)(0x80 + IsoInPos), n);
        if (IsoInPos < 16) {
            IsoInUf[IsoInPos] = Frx;
        }
        IsoInPos++;
        return (int)n;
    case 5:
        if (IsoOutN < 8) {
            IsoOutLen[IsoOutN] = Len;
            IsoOutFrame[IsoOutN] = Frx >> 3;
            IsoOutUf[IsoOutN] = Frx & 7;
        }
        if (IsoOutAt + Len <= sizeof(OutData)) {
            memcpy(OutData + IsoOutAt, Buf, Len);
            IsoOutAt += Len;
        }
        IsoOutN++;
        return (int)Len;
    default:
        Strange++;
        return DEV_STALL;
    }
}

/* byte K of the transaction at the overlay's Current Offset (buffer
   pointer 0, bits 11:0) in the page C_Page selects (token bits 14:12), the
   pages those of buffer pointers 0 to 4 (EHCI 1.0, sections 3.5.3 to
   3.5.5) */
static UCHAR *OverlayByte(ULONG *Q, ULONG K)
{
    static UCHAR spill;
    ULONG off = (Q[7] & 0xFFF) + K;
    ULONG page = ((Q[6] >> 12) & 7) + off / 0x1000;

    if (page > 4) {
        Strange++;
        return &spill;
    }
    return HostAt((Q[7 + page] & ~0xFFFUL) + (off & 0xFFF));
}

/*
 * One transaction of a queue head, as the controller executes it (EHCI
 * 1.0, section 4.10). Its overlay (dwords 4 to 11, a qTD's dwords 0 to 7;
 * section 3.6.3) not active, the queue advances (section 4.10.2): through
 * the Alternate Next qTD Pointer when Total Bytes to Transfer is not zero
 * and that pointer is valid, else through the Next qTD Pointer; an
 * inactive qTD or T ends the visit. The qTD's dwords are copied into the
 * overlay, its data toggle kept from the overlay unless the queue head's
 * Data Toggle Control (dword 1 bit 14) says the qTD carries it (section
 * 3.6.2). A transaction moves up to Maximum Packet Length bytes (dword 1,
 * bits 26:16), eight for a SETUP; the toggle flips and Total Bytes and the
 * Current Offset move on each ACK (section 4.10.3). The qTD is retired,
 * Active cleared and the token written back to it (section 4.10.5), when
 * Total Bytes reaches zero or a packet comes in short; a STALL halts the
 * queue head and retires the qTD with Halted set (section 4.10.4); a NAK
 * changes nothing. One transaction per visit, so that a test can stop a
 * transfer part-way.
 */
static void ExecQh(ULONG *Q)
{
    static UCHAR buf[1024];
    ULONG tok, total, maxp, len, pid, k, off;
    int got;

    if (Q[6] & TOK_HALTED) {
        return;
    }
    if (!(Q[6] & TOK_ACTIVE)) {
        ULONG next = (((Q[6] >> 16) & 0x7FFF) != 0 && !(Q[5] & LINK_T)) ? Q[5] : Q[4];
        ULONG *td;
        if (next & LINK_T) {
            return;
        }
        td = W(next);
        if (td == NULL) {
            Strange++;
            return;
        }
        if (!(td[2] & TOK_ACTIVE)) {
            return;
        }
        tok = td[2];
        if (!(Q[1] & (1UL << 14))) {
            tok = (tok & ~TOK_TOGGLE) | (Q[6] & TOK_TOGGLE);
        }
        Q[3] = next & ~0x1FUL;
        for (k = 0; k < 8; k++) {
            Q[4 + k] = td[k];
        }
        Q[6] = tok;
    }
    tok = Q[6];
    total = (tok >> 16) & 0x7FFF;
    pid = (tok >> 8) & 3;
    maxp = (Q[1] >> 16) & 0x7FF;
    len = (pid == PID_SETUP) ? 8 : ((total < maxp) ? total : maxp);
    if (len > sizeof(buf)) {
        Strange++;
        return;
    }
    if (pid != PID_IN) {
        for (k = 0; k < len; k++) {
            buf[k] = *OverlayByte(Q, k);
        }
    }
    if (pid == PID_IN && maxp > sizeof(buf)) {
        Strange++;
        return;
    }
    got = SDevice(Q[1] & 0x7F, (Q[1] >> 8) & 0xF, pid, tok >> 31, buf, (pid == PID_IN) ? maxp : len);
    if (got == DEV_NAK) {
        return;
    }
    if (got == DEV_STALL) {
        tok = (tok & ~TOK_ACTIVE) | TOK_HALTED;
        Q[6] = tok;
        W(Q[3])[2] = tok;
        Sts |= STS_ERR;
        return;
    }
    if (pid == PID_IN && (ULONG)got > len) {
        /* more than the qTD has room for: babble (EHCI 1.0, sections 3.5.3
           and 4.10.3). Nothing is written past the qTD's buffer; the qTD
           is retired with Babble Detected and Halted, and the queue head
           halts with it */
        tok = (tok & ~TOK_ACTIVE) | TOK_HALTED | TOK_BABBLE;
        Q[6] = tok;
        W(Q[3])[2] = tok;
        Sts |= STS_ERR;
        Babbles++;
        return;
    }
    if (pid == PID_IN) {
        for (k = 0; k < (ULONG)got; k++) {
            *OverlayByte(Q, k) = buf[k];
        }
    }
    off = (Q[7] & 0xFFF) + (ULONG)got;
    tok = (tok & ~(7UL << 12)) | ((((tok >> 12) & 7) + off / 0x1000) << 12);
    Q[7] = (Q[7] & ~0xFFFUL) | (off & 0xFFF);
    total -= (ULONG)got;
    tok = (tok & ~(0x7FFFUL << 16)) | (total << 16);
    tok ^= TOK_TOGGLE;
    if (total == 0 || (ULONG)got < len) {
        tok &= ~TOK_ACTIVE;
        if ((tok & TOK_IOC) || (ULONG)got < len) {
            Sts |= STS_USBINT;
        }
        Q[6] = tok;
        W(Q[3])[2] = tok;
        return;
    }
    Q[6] = tok;
}

/*
 * One transaction of an iTD in the current microframe (EHCI 1.0, section
 * 3.3): the transaction record of the microframe (dwords 1 to 8: Active
 * bit 31, Transaction Length 27:16, IOC 15, PG 14:12, Offset 11:0), the
 * device address and endpoint in buffer pointer 0, direction and Maximum
 * Packet Size in pointer 1, Mult in pointer 2; an IN writes back the bytes
 * received in Transaction Length, an OUT leaves it (section 3.3.2).
 */
static void ExecItd(ULONG *T)
{
    static UCHAR buf[3072];
    ULONG slot = Frx & 7;
    ULONG st = T[1 + slot];
    ULONG len, pg, at, k;
    BOOLEAN in;
    int got;

    if (!(st & ITD_ACTIVE)) {
        return;
    }
    len = (st >> 16) & 0xFFF;
    pg = (st >> 12) & 7;
    at = (T[9 + pg] & ~0xFFFUL) + (st & 0xFFF);
    in = (BOOLEAN)((T[10] & 0x800) != 0);
    if (len > sizeof(buf) || (T[10] & 0x7FF) * (T[11] & 3) > sizeof(buf) ||
        len > (T[10] & 0x7FF) * (T[11] & 3)) {
        Strange++;
        return;
    }
    if (!in) {
        for (k = 0; k < len; k++) {
            buf[k] = *HostAt(at + k);
        }
    }
    /* an IN may bring up to Maximum Packet Size times Mult bytes, whatever
       the record's length (section 3.3.3) */
    got = SDevice(T[9] & 0x7F, (T[9] >> 8) & 0xF, in ? PID_IN : PID_OUT, 0xFF, buf,
                 in ? (T[10] & 0x7FF) * (T[11] & 3) : len);
    if (got < 0) {
        T[1 + slot] = (st & ~ITD_ACTIVE) | ITD_XACT;
        return;
    }
    if (in && (ULONG)got > len) {
        /* more than the record has room for: Babble Detected, the record
           retired, nothing written past its length (section 3.3.2) */
        for (k = 0; k < len; k++) {
            *HostAt(at + k) = buf[k];
        }
        T[1 + slot] = (st & ~ITD_ACTIVE) | ITD_BABBLE;
        Babbles++;
        return;
    }
    if (in) {
        for (k = 0; k < (ULONG)got; k++) {
            *HostAt(at + k) = buf[k];
        }
        st = (st & ~(0xFFFUL << 16)) | ((ULONG)got << 16);
    }
    if (st & ITD_IOC) {
        Sts |= STS_USBINT;
    }
    T[1 + slot] = st & ~ITD_ACTIVE;
}

/*
 * N microframes of a running controller: the periodic schedule from the
 * frame list entry FRINDEX bits 12:3 select, a queue head executed in the
 * microframes of its S-mask (section 4.10.7) and an iTD in its own (an
 * siTD passed over), then each queue head of the asynchronous ring from
 * ASYNCLISTADDR once (section 4.8), with FRINDEX advancing (section 2.3.4).
 */
static void Run(ULONG N)
{
    ULONG i;

    for (i = 0; i < N; i++) {
        if ((Cmd & CMD_RS) && !(Sts & STS_HALTED)) {
            if ((Cmd & CMD_PSE) && PerBase != 0) {
                ULONG *frames = (ULONG *)Map(PerBase);
                ULONG link = frames != NULL ? frames[(Frx >> 3) & 1023] : LINK_T;
                int steps = 0;
                if (frames == NULL) {
                    Strange++;
                }
                while (!(link & LINK_T) && ++steps < MAX_STEPS) {
                    ULONG *p = W(link);
                    ULONG typ = (link >> 1) & 3;
                    if (p == NULL) {
                        Strange++;
                        break;
                    }
                    if (typ == 1 && (p[2] & (1UL << (Frx & 7)))) {
                        ExecQh(p);
                    } else if (typ == 0) {
                        ExecItd(p);
                    }
                    link = p[0];
                }
            }
            if ((Cmd & CMD_ASE) && AsyncBase != 0) {
                ULONG link = AsyncBase | LINK_QH;
                int steps = 0;
                do {
                    ULONG *p = W(link);
                    if (p == NULL) {
                        Strange++;
                        break;
                    }
                    ExecQh(p);
                    link = p[0];
                } while ((link & ~0x1FUL) != AsyncBase && ++steps < MAX_STEPS);
            }
            Frx = (Frx + 1) & 0x3FFF;
        }
        FhAdvanceUs(125);
    }
}

static ULONG Completed;
static void SDone(USB_XFER *X) { (void)X; Completed++; }

/* N microframes, then the host's deferred run, the poll and the
   callbacks */
static void Tick(ULONG N)
{
    int saved = FhContext();

    Run(N);
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCoreEhci.CtlDeferred(Ctl);
    FhSetContext(saved);
}

static BOOLEAN RunUntil(USB_XFER *X)
{
    ULONG i;

    for (i = 0; i < 400 && X->Busy; i++) {
        Tick(8);
    }
    return (BOOLEAN)!X->Busy;
}

static void Xfer(USB_XFER *X, USB_PIPE *P, UCHAR *Buf, ULONG Len, UCHAR In)
{
    memset(X, 0, sizeof(*X));
    X->Pipe = P;
    X->Buf = Buf;
    X->Phys = BUF_PHYS + (ULONG)(Buf - Mem);
    X->Length = Len;
    X->DirIn = In;
    X->Complete = SDone;
}

/* the client's buffer starts a page, so that the qTDs a transfer takes are
   known: 20,480 bytes each from a page boundary (five pages; section 3.5) */
static UCHAR *Big(void)
{
    return Mem;
}

/* a control transfer's setup packet where the controller reads it */
static void SetSetup(USB_XFER *X, const UCHAR *Setup)
{
    memcpy(Mem + MEM_SETUP, Setup, 8);
    X->Setup = Mem + MEM_SETUP;
    X->SetupPhys = BUF_PHYS + MEM_SETUP;
}

/* As Up, the device behind the root port as after its reset */
static void UpRun(const char *Name)
{
    Up(Name);
    DevReset();
    Completed = 0;
}

static void StartRunning(void)
{
    ULONG *h;

    UpRun("the start, the schedules handed to the controller");
    CHECK((Cmd & 0x31) == 0x31 && !(Sts & STS_HALTED), "running, both schedules enabled (EHCI 1.0, 2.3.1)");
    CHECK(PerBase == E->FramesPhys && AsyncBase == E->AsyncHead.QhPhys,
          "PERIODICLISTBASE the frame list, ASYNCLISTADDR the ring's head");
    h = W(AsyncBase);
    CHECK(h[0] == (AsyncBase | LINK_QH) && (h[1] & (1UL << 15)) && (h[6] & TOK_HALTED),
          "the head: linked to itself, Head of Reclamation List set, halted (section 4.8)");
    Tick(64);
    CHECK(Strange == 0 && OutPackets == 0 && IntrPolls == 0, "an empty schedule: no transaction");
    Down();
}

static void SControl(void)
{
    static USB_PIPE ep0;
    static USB_XFER x;
    static const UCHAR getdesc[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    static const UCHAR getlong[8] = { 0x80, 6, 0, 1, 0, 0, 64, 0 };
    static const UCHAR setcfg[8] = { 0x00, 9, 1, 0, 0, 0, 0, 0 };
    UCHAR *buf = Mem + MEM_CTL;

    UpRun("a control transfer IN with a data stage");
    CHECK(TryOpen(&ep0, Dev, USB_EP_CONTROL, 0, 0, 0, 64, 1) == USB_OK, "endpoint 0 opened");
    memset(buf, 0xEE, 64);
    Xfer(&x, &ep0, buf, 18, 1);
    SetSetup(&x, getdesc);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    CHECK(RunUntil(&x), "completed");
    CHECK(x.Status == USB_OK && x.Actual == 18 && Completed == 1, "USB_OK, 18 bytes, the callback once");
    CHECK(memcmp(SetupSeen, getdesc, 8) == 0, "the device got the setup packet");
    CHECK(memcmp(buf, Desc, 18) == 0 && buf[18] == 0xEE, "the descriptor in the buffer, nothing past it");
    CHECK(CtlStatus == 1, "the status stage, an OUT of DATA1");

    Case = "a control transfer IN answered shorter than asked";
    memset(buf, 0xEE, 64);
    Xfer(&x, &ep0, buf, 64, 1);
    SetSetup(&x, getlong);
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "completed");
    CHECK(x.Status == USB_OK && x.Actual == 18 && Completed == 2, "USB_OK, 18 bytes, the callback once");
    CHECK(CtlStatus == 2, "the status stage reached through the data qTD's alternate pointer");

    Case = "a control transfer OUT with no data stage";
    Xfer(&x, &ep0, buf, 0, 0);
    SetSetup(&x, setcfg);
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "completed");
    CHECK(x.Status == USB_OK && x.Actual == 0 && Completed == 3, "USB_OK, no data, the callback once");
    CHECK(ConfigSet == 1 && CtlStatus == 3, "the device configured, its status stage an IN of DATA1");
    CHECK(ToggleErrors == 0 && Strange == 0, "every toggle and stage as USB 2.0 has them");
    Tick(64);
    CHECK(Completed == 3, "nothing more");
    EhciPipeClose(&ep0);
    CHECK(ep0.HcPriv == NULL && IaadWrites == 1 && E->Kept == NULL,
          "closed: the doorbell rung and answered, the queue head freed");
    Down();
}

static ULONG QhToggle(USB_PIPE *P)
{
    return ((EQH *)P->HcPriv)->Qh[6] >> 31;
}

static void SBulk(void)
{
    static USB_PIPE in, out;
    static USB_XFER x;
    UCHAR *b = Big();
    ULONG i;
    BOOLEAN same;

    UpRun("a bulk IN of three packets, the last short");
    CHECK(TryOpen(&in, Dev, USB_EP_BULK, 1, 1, 0, 512, 1) == USB_OK, "a bulk IN opened");
    CHECK(TryOpen(&out, Dev, USB_EP_BULK, 2, 0, 0, 512, 1) == USB_OK, "a bulk OUT opened");
    InEnd[0] = 1300;
    InMsgs = 1;
    memset(b, 0xEE, 49152);
    Xfer(&x, &in, b, 2048, 1);
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "completed");
    CHECK(x.Status == USB_OK && x.Actual == 1300 && Completed == 1, "USB_OK, 1,300 bytes, the callback once");
    CHECK(memcmp(b, InData, 1300) == 0 && b[1300] == 0xEE, "the data, nothing past it");
    CHECK(InTog == 1 && QhToggle(&in) == 1, "three packets: the queue head's toggle with the device's");

    Case = "a bulk IN of three qTDs, short in the second";
    /* 40 packets fill the first qTD, two the second, the last of 8 bytes,
       so that the toggle is left at 1, where a reset would show; the third
       qTD is never reached, and the second message waits */
    InEnd[0] = 1300 + 21000;
    InEnd[1] = 1300 + 21000 + 100;
    InMsgs = 2;
    InMsg = 0;
    memset(b, 0xEE, 49152);
    Xfer(&x, &in, b, 49152, 1);
    CHECK(UsbSubmit(&x) == USB_OK && x.Hc[0] == 3, "submitted in three qTDs");
    CHECK(RunUntil(&x), "completed");
    CHECK(x.Status == USB_OK && x.Actual == 21000 && Completed == 2, "USB_OK, 21,000 bytes, the callback once");
    CHECK(memcmp(b, InData + 1300, 21000) == 0, "the data");
    same = TRUE;
    for (i = 21000; i < 49152; i++) {
        if (b[i] != 0xEE) {
            same = FALSE;
        }
    }
    CHECK(same && InPos == 1300 + 21000, "the short packet ends it: nothing more asked for, nothing written past it");
    CHECK(QhToggle(&in) == InTog && InTog == 1, "45 packets: the toggle kept, 1, with the device's");
    Xfer(&x, &in, b, 512, 1);
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "the next transfer completed");
    CHECK(x.Status == USB_OK && x.Actual == 100 && memcmp(b, InData + 1300 + 21000, 100) == 0,
          "the second message in it, whole");
    CHECK(ToggleErrors == 0, "no toggle lost across the transfers");

    Case = "a bulk OUT";
    for (i = 0; i < 2236; i++) {
        b[i] = (UCHAR)(i * 13 + 1);
    }
    Xfer(&x, &out, b, 1536, 0);
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "completed");
    CHECK(x.Status == USB_OK && x.Actual == 1536 && OutPackets == 3, "USB_OK, 1,536 bytes in three packets");
    Xfer(&x, &out, b + 1536, 700, 0);
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "a second completed");
    CHECK(x.Status == USB_OK && x.Actual == 700 && OutPackets == 5 && OutLen == 2236, "700 bytes in two packets");
    CHECK(memcmp(OutData, b, 2236) == 0, "the device got the bytes in order");
    CHECK(ToggleErrors == 0 && Strange == 0 && QhToggle(&out) == OutTog, "the toggle kept by the queue head");
    EhciPipeClose(&in);
    EhciPipeClose(&out);
    Down();
}

/*
 * A bulk IN asked for 100 bytes on an endpoint of 512 while the device has
 * a whole packet of 512 ready: the device sends its packet, as a device
 * does whatever the host's buffer, and the controller catches it as babble
 * (EHCI 1.0, sections 3.5.3 and 4.10.3): the transfer ends with
 * USB_ERR_BABBLE, its callback once, nothing written past its 100 bytes.
 */
static void SBabble(void)
{
    static USB_PIPE in;
    static USB_XFER x;
    UCHAR *b = Big();
    ULONG i;
    BOOLEAN clean = TRUE;

    UpRun("a bulk IN of 100 bytes, the device sending 512");
    CHECK(TryOpen(&in, Dev, USB_EP_BULK, 1, 1, 0, 512, 1) == USB_OK, "a bulk IN opened");
    InEnd[0] = 512;
    InMsgs = 1;
    memset(b, 0xEE, 4096);
    Xfer(&x, &in, b, 100, 1);
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "ended");
    CHECK(x.Status == USB_ERR_BABBLE && Completed == 1, "USB_ERR_BABBLE, the callback once");
    CHECK(Babbles == 1 && InPos == 512, "the device sent its whole packet, caught as babble");
    for (i = 100; i < 4096; i++) {
        if (b[i] != 0xEE) {
            clean = FALSE;
        }
    }
    CHECK(clean, "nothing written past the transfer's 100 bytes");
    CHECK(Strange == 0, "nothing else strange");
    EhciPipeClose(&in);
    Down();
}

static void SInterrupt(void)
{
    static USB_PIPE ip;
    static USB_XFER x;
    UCHAR *buf = Mem + MEM_INTR;
    ULONG i;
    ULONG smask;

    UpRun("an interrupt IN polled through the periodic schedule");
    CHECK(TryOpen(&ip, Dev, USB_EP_INTERRUPT, 3, 1, 4, 64, 1) == USB_OK, "an interrupt IN of 8 microframes opened");
    smask = Caps(&ip) & 0xFF;
    Xfer(&x, &ip, buf, 64, 1);
    CHECK(UsbSubmit(&x) == USB_OK, "submitted");
    Tick(64);
    CHECK(x.Busy && IntrPolls == 8 && IntrUfMask == smask,
          "NAKed: polled once a frame, in the microframe of its S-mask only");
    for (i = 0; i < 6; i++) {
        IntrReady = 1;
        if (i > 0) {
            Xfer(&x, &ip, buf, 64, 1);
            CHECK(UsbSubmit(&x) == USB_OK, "submitted again");
        }
        memset(buf, 0, 64);
        CHECK(RunUntil(&x), "completed");
        CHECK(x.Status == USB_OK && x.Actual == 8 && buf[0] == (UCHAR)(0x40 + i) && buf[7] == (UCHAR)(0x40 + i) &&
              buf[8] == 0,
              "USB_OK, the report of 8 bytes");
    }
    CHECK(Completed == 6 && IntrSeq == 6 && ToggleErrors == 0 && Strange == 0,
          "six reports, each callback once, the toggle alternating");
    CheckWhole();
    EhciPipeClose(&ip);
    CHECK(LoadSum() == 0, "given back at the close");
    Down();
}

static void SIsoch(void)
{
    static USB_PIPE iin, iout;
    static USB_XFER x;
    static USB_ISO_PACKET pk[8];
    UCHAR *b = Big();
    ULONG i, sum = 0;
    BOOLEAN ok = TRUE;

    UpRun("an isochronous IN, a packet every microframe");
    CHECK(TryOpen(&iin, Dev, USB_EP_ISOCH, 4, 1, 1, 1024, 1) == USB_OK, "opened");
    memset(b, 0xEE, 16384);
    memset(pk, 0, sizeof(pk));
    for (i = 0; i < 8; i++) {
        pk[i].Offset = i * 1024;
        pk[i].Length = 1024;
    }
    Xfer(&x, &iin, b, 8192, 1);
    x.Iso = pk;
    x.IsoCount = 8;
    /* off a frame's start, so that the eight packets span two iTDs */
    Tick(3);
    CHECK(UsbSubmit(&x) == USB_OK && x.Hc[3] == 2, "eight packets submitted, in two iTDs");
    CHECK(RunUntil(&x), "completed");
    CHECK(x.Status == USB_OK && Completed == 1 && IsoInPos == 8, "USB_OK, the callback once, eight transactions");
    for (i = 0; i < 8; i++) {
        ULONG n = 100 * (i + 1) + i;
        if (pk[i].Status != USB_OK || pk[i].Actual != n || b[i * 1024] != (UCHAR)(0x80 + i) ||
            b[i * 1024 + n - 1] != (UCHAR)(0x80 + i) || b[i * 1024 + n] != 0xEE ||
            (i > 0 && IsoInUf[i] != IsoInUf[i - 1] + 1)) {
            ok = FALSE;
        }
        sum += pk[i].Actual;
    }
    CHECK(ok, "each packet's length from its transaction record, its data, one a microframe");
    CHECK(x.Actual == sum, "the transfer's total the packets' sum");

    Case = "an isochronous OUT, a packet every frame";
    CHECK(TryOpen(&iout, Dev, USB_EP_ISOCH, 5, 0, 4, 1024, 1) == USB_OK, "opened");
    for (i = 0; i < 4096; i++) {
        b[i] = (UCHAR)(i * 5 + 2);
    }
    memset(pk, 0, sizeof(pk));
    for (i = 0; i < 4; i++) {
        pk[i].Offset = i * 1024;
        pk[i].Length = (USHORT)(200 * (i + 1));
    }
    Xfer(&x, &iout, b, 4096, 0);
    x.Iso = pk;
    x.IsoCount = 4;
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "completed");
    CHECK(x.Status == USB_OK && Completed == 2 && IsoOutN == 4, "USB_OK, the callback once, four transactions");
    ok = TRUE;
    sum = 0;
    for (i = 0; i < 4; i++) {
        if (pk[i].Status != USB_OK || pk[i].Actual != 200 * (i + 1) || IsoOutLen[i] != 200 * (i + 1) ||
            IsoOutUf[i] != 0 || (i > 0 && IsoOutFrame[i] != IsoOutFrame[i - 1] + 1) ||
            memcmp(OutData + sum, b + i * 1024, 200 * (i + 1)) != 0) {
            ok = FALSE;
        }
        sum += 200 * (i + 1);
    }
    CHECK(ok, "each packet sent whole in microframe 0 of its own frame, its length its Actual");
    CHECK(x.Actual == sum && Strange == 0, "the total");
    EhciPipeClose(&iin);
    EhciPipeClose(&iout);
    CHECK(LoadSum() == 0, "given back");
    Down();
}

static void IsoSend(USB_PIPE *P, USB_XFER *X, USB_ISO_PACKET *Pk, ULONG N, UCHAR *Buf)
{
    ULONG i;

    memset(Pk, 0, N * sizeof(*Pk));
    for (i = 0; i < N; i++) {
        Pk[i].Offset = i * 1024;
        Pk[i].Length = 1024;
    }
    Xfer(X, P, Buf, N * 1024, 1);
    X->Iso = Pk;
    X->IsoCount = N;
}

/*
 * A submit refused for want of descriptors leaves those of the requests
 * before it on the schedule, the oldest on a full ring too.
 */
static void IsoFullRing(void)
{
    static USB_PIPE out;
    static USB_XFER x, y;
    static USB_ISO_PACKET pk[127], pk2[4];
    UCHAR *b = Big();
    ULONG i;

    UpRun("an isochronous submit refused on a full ring");
    CHECK(TryOpen(&out, Dev, USB_EP_ISOCH, 5, 0, 4, 1024, 1) == USB_OK, "opened");
    IsoSend(&out, &x, pk, 127, b);
    x.DirIn = 0;
    CHECK(UsbSubmit(&x) == USB_OK && ((EISO *)out.HcPriv)->Used == 127, "127 packets, one a frame");
    IsoSend(&out, &y, pk2, 4, b);
    y.DirIn = 0;
    CHECK(UsbSubmit(&y) == USB_ERR_BUSY && ((EISO *)out.HcPriv)->Used == 127, "four more refused");
    CHECK(RunUntil(&x), "the first completed");
    for (i = 0; i < 127 && pk[i].Status == USB_OK; i++) {
    }
    CHECK(i == 127 && IsoOutN == 127 && x.Actual == 127 * 1024UL, "every one of its packets sent");
    EhciPipeClose(&out);
    CHECK(LoadSum() == 0, "given back");
    Down();
}

/*
 * A cancel or a close waits for the controller only when it took a
 * descriptor off the schedule (design record 0128): Windows XP's
 * usbaudio.sys resets a pipe after every request. FRINDEX goes with the
 * core's waits.
 */
static void IsoCancelWaits(void)
{
    static USB_PIPE out;
    static USB_XFER x;
    static USB_ISO_PACKET pk[4];
    UCHAR *b = Big();
    ULONG at;

    UpRun("an isochronous pipe closed with nothing on the schedule");
    CHECK(TryOpen(&out, Dev, USB_EP_ISOCH, 5, 0, 4, 1024, 1) == USB_OK, "opened");
    IsoSend(&out, &x, pk, 4, b);
    x.DirIn = 0;
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x) && x.Status == USB_OK, "a request ended");
    at = Frx;
    UsbCancelPipe(&out);
    CHECK(Frx == at, "a cancel with nothing on the schedule waits for nothing");
    EhciPipeClose(&out);
    CHECK(Frx == at, "nor does the close");
    CHECK(LoadSum() == 0, "given back");

    Case = "an isochronous pipe closed with a request on the schedule";
    CHECK(TryOpen(&out, Dev, USB_EP_ISOCH, 5, 0, 4, 1024, 1) == USB_OK, "opened again");
    IsoSend(&out, &x, pk, 4, b);
    x.DirIn = 0;
    CHECK(UsbSubmit(&x) == USB_OK, "a request on the schedule");
    at = Frx;
    UsbCancelPipe(&out);
    CHECK(((Frx - at) & 0x3FFF) >= 16, "the cancel waits two frames at least");
    Tick(0);
    CHECK(!x.Busy && x.Status == USB_ERR_ABORTED, "the request ended as aborted");

    Case = "an isochronous pipe closed after a poll a lap late";
    IsoSend(&out, &x, pk, 4, b);
    x.DirIn = 0;
    CHECK(UsbSubmit(&x) == USB_OK, "a request");
    Run(8 * 1040);
    Tick(0);
    CHECK(!x.Busy && x.Status == USB_OK, "ended by a poll 1,040 frames later");
    at = Frx;
    EhciPipeClose(&out);
    CHECK(((Frx - at) & 0x3FFF) >= 16, "the close waits: the frame list had come round to its descriptors");
    CHECK(LoadSum() == 0, "given back");
    Down();
}

/* the axis to Frame on its next readings: a reading first where its clock
   is not yet kept, then the clock's elapsed time each step (rule 5, below
   its 2^30 ms cap) with the counter's low bits at the step's frame */
static void AxisTo(ULONG Frame)
{
    ULONG f, u;
    int guard = 0;

    if (!Hc->IsoAxis.Running) {
        CHECK(UsbFrame(Hc, &f, &u) == USB_OK, "a first reading");
    }
    while (Hc->IsoAxis.Frame != Frame && guard++ < 8) {
        ULONG left = Frame - Hc->IsoAxis.Frame;
        ULONG step = left > 0x3FFFF800UL ? 0x3FFFF800UL : left;
        ULONG at = Hc->IsoAxis.Frame + step;

        Frx = (at & 0x7FF) << 3;
        FhSetClock(Hc->IsoAxis.Ms + step);
        CHECK(UsbFrame(Hc, &f, &u) == USB_OK, "a reading");
    }
    CHECK(Hc->IsoAxis.Frame == Frame, "the axis at the frame asked");
}

/* an isochronous IN of N packets a frame apart on P, its buffer Buf */
/*
 * A stream queued across the 32-bit microframe count's lap and the frame
 * axis's wrap (design record 0063, section 4.4): the pipe's next position
 * is kept as a frame on the axis, so that a second ASAP submit continues
 * where the first one's packets end rather than restarting over their
 * frames, an explicit start over those frames is refused, and each
 * transfer completes with its packets in the frames they were placed in.
 */
static void IsoBoundary(void)
{
    static USB_PIPE in;
    static USB_XFER x1, x2, x3;
    static USB_ISO_PACKET p1[16], p2[2], p3[2];
    UCHAR *b = Big();
    ULONG i;
    BOOLEAN ok;

    UpRun("an isochronous stream across the microframe count's lap");
    CHECK(TryOpen(&in, Dev, USB_EP_ISOCH, 4, 1, 4, 1024, 1) == USB_OK, "opened");
    AxisTo(0x20000000UL);
    IsoSend(&in, &x1, p1, 16, b);
    CHECK(UsbSubmit(&x1) == USB_OK, "sixteen packets");
    CHECK(x1.IsoFrame == 0x20000008UL, "placed at the restart lead");
    IsoSend(&in, &x2, p2, 2, b + 16384);
    CHECK(UsbSubmit(&x2) == USB_OK, "two more");
    CHECK(x2.IsoFrame == 0x20000018UL, "continued at the first transfer's next position");
    CHECK(in.IsoLate == 0, "no restart marked");
    CHECK(E->Frames[0x20000018UL & 1023] == IsoPhys((EISO *)in.HcPriv)[16],
          "the second transfer's first iTD in its frame's entry");
    IsoSend(&in, &x3, p3, 2, b + 32768);
    x3.IsoPolicy = USB_ISO_AT_FRAME;
    x3.IsoStart = 0x20000010UL;
    CHECK(UsbSubmit(&x3) == USB_ERR_FRAME, "an explicit start over the queued frames refused");
    CHECK(x1.QNext == &x2, "the queued stream unchanged");
    CHECK(RunUntil(&x2), "the two transfers completed");
    CHECK(x1.Status == USB_OK && x2.Status == USB_OK && Completed == 2, "USB_OK, a callback each");
    ok = TRUE;
    for (i = 0; i < 16; i++) {
        ULONG n = 100 * (i % 8 + 1) + i % 8;
        if (p1[i].Status != USB_OK || p1[i].Actual != n) {
            ok = FALSE;
        }
    }
    CHECK(ok, "each of the first transfer's packets its length");
    ok = TRUE;
    for (i = 0; i < 2; i++) {
        ULONG n = 100 * ((16 + i) % 8 + 1) + (16 + i) % 8;
        if (p2[i].Status != USB_OK || p2[i].Actual != n) {
            ok = FALSE;
        }
    }
    CHECK(ok, "each of the second's");
    ok = TRUE;
    for (i = 0; i < 16; i++) {
        if ((IsoInUf[i] >> 3) != (IsoInUf[0] >> 3) + i || (IsoInUf[i] & 7) != 0) {
            ok = FALSE;
        }
    }
    CHECK(ok, "one transaction a frame, in consecutive frames");
    CHECK(IsoInPos == 18 && Strange == 0, "eighteen transactions, none strange");
    EhciPipeClose(&in);
    CHECK(LoadSum() == 0, "given back");
    Down();

    UpRun("an isochronous stream whose frames straddle the microframe count's lap");
    CHECK(TryOpen(&in, Dev, USB_EP_ISOCH, 4, 1, 4, 1024, 1) == USB_OK, "opened");
    AxisTo(0x1FFFFFF5UL);
    IsoSend(&in, &x1, p1, 16, b);
    CHECK(UsbSubmit(&x1) == USB_OK && x1.IsoFrame == 0x1FFFFFFDUL,
          "sixteen packets at the restart lead, the last frames past 0x20000000");
    IsoSend(&in, &x2, p2, 2, b + 16384);
    CHECK(UsbSubmit(&x2) == USB_OK && x2.IsoFrame == 0x2000000DUL,
          "continued past the lap, not restarted");
    CHECK(in.IsoLate == 0, "no restart marked");
    CHECK(RunUntil(&x2), "both completed");
    CHECK(x1.Status == USB_OK && x2.Status == USB_OK && Completed == 2 && IsoInPos == 18 && Strange == 0,
          "USB_OK, a callback each, eighteen transactions");
    EhciPipeClose(&in);
    CHECK(LoadSum() == 0, "given back");
    Down();

    UpRun("an isochronous stream across the frame axis's wrap");
    CHECK(TryOpen(&in, Dev, USB_EP_ISOCH, 4, 1, 4, 1024, 1) == USB_OK, "opened");
    AxisTo(0xFFFFFFF8UL);
    IsoSend(&in, &x1, p1, 16, b);
    CHECK(UsbSubmit(&x1) == USB_OK && x1.IsoFrame == 0, "sixteen packets at the restart lead, at frame 0");
    IsoSend(&in, &x2, p2, 2, b + 16384);
    CHECK(UsbSubmit(&x2) == USB_OK && x2.IsoFrame == 0x10UL, "continued after the wrap");
    CHECK(in.IsoLate == 0, "no restart marked");
    CHECK(RunUntil(&x2), "both completed");
    CHECK(x1.Status == USB_OK && x2.Status == USB_OK && Completed == 2 && IsoInPos == 18 && Strange == 0,
          "USB_OK, a callback each, eighteen transactions");
    EhciPipeClose(&in);
    CHECK(LoadSum() == 0, "given back");
    Down();
}

static void SCancelPart(void)
{
    static USB_PIPE out;
    static USB_XFER x;
    UCHAR *b = Big();
    ULONG i;

    UpRun("a cancel part-way through a bulk OUT of three qTDs");
    CHECK(TryOpen(&out, Dev, USB_EP_BULK, 2, 0, 0, 512, 1) == USB_OK, "opened");
    for (i = 0; i < 49152; i++) {
        b[i] = (UCHAR)(i * 3 + 5);
    }
    Xfer(&x, &out, b, 49152, 0);
    CHECK(UsbSubmit(&x) == USB_OK && x.Hc[0] == 3, "submitted in three qTDs");
    /* the first qTD's 40 packets and 11 of the second: an odd count, so
       that a toggle reset at the cancel shows */
    Tick(51);
    CHECK(x.Busy && OutPackets == 51, "51 packets sent, the transfer outstanding");
    UsbCancelPipe(&out);
    Tick(0);
    CHECK(!x.Busy && x.Status == USB_ERR_ABORTED && Completed == 1, "ended as aborted, the callback once");
    CHECK(IaadWrites == 1 && E->Kept == NULL && out.HcPriv != NULL,
          "unlinked through the doorbell, answered, the queue head back on the ring");
    Tick(400);
    CHECK(OutPackets == 51 && OutLen == 51 * 512, "nothing more sent");
    for (i = 0; i < 1024; i++) {
        b[i] = (UCHAR)(i ^ 0x5A);
    }
    Xfer(&x, &out, b, 1024, 0);
    CHECK(UsbSubmit(&x) == USB_OK && RunUntil(&x), "a new transfer completed");
    CHECK(x.Status == USB_OK && x.Actual == 1024 && OutPackets == 53 && memcmp(OutData + 51 * 512, b, 1024) == 0,
          "USB_OK, its two packets after the 51");
    CHECK(ToggleErrors == 0 && Strange == 0, "the toggle carried across the cancel");
    EhciPipeClose(&out);
    Down();
}

/* ---- Sizes (roadmap task 6.3) ------------------------------------------ */

static void SizeOpen(const char *Name, UCHAR Type, UCHAR Ep, UCHAR Interval, USHORT Mps)
{
    static USB_PIPE p;
    ULONG m = MemBytes, d = DmaBytes;

    CHECK(TryOpen(&p, Dev, Type, Ep, 1, Interval, Mps, 1) == USB_OK, "opened");
    printf("size ehci mem-pipe-%s %lu\n", Name, (unsigned long)(MemBytes - m));
    printf("size ehci dma-pipe-%s %lu\n", Name, (unsigned long)(DmaBytes - d));
    CHECK(MemBytes > m && DmaBytes > d, "a pipe takes both");
    EhciPipeClose(&p);
}

static void Sizes(void)
{
    Up("sizes");
    printf("size ehci state %lu\n", (unsigned long)sizeof(EHC));
    printf("size ehci mem-start %lu\n", (unsigned long)StartMem);
    printf("size ehci dma-start %lu\n", (unsigned long)StartDma);
    CHECK(StartMem >= sizeof(EHC), "the state among the plain memory of the create and the start");
    CHECK(StartDma >= EHCI_FRAME_BYTES + TD_SIZE + (USB_SCHED_NODES + 1) * QH_SIZE,
          "the start's frame list, inactive qTD, ring head and tree in DMA memory");
    SizeOpen("control", USB_EP_CONTROL, 0, 0, 64);
    SizeOpen("bulk", USB_EP_BULK, 1, 0, 512);
    SizeOpen("interrupt", USB_EP_INTERRUPT, 3, 1, 64);
    SizeOpen("isoch", USB_EP_ISOCH, 4, 1, 1024);
    Down();
}

/* a pipe of the device at address 1 of Type, endpoint 1 IN, max packet
   64, polled every microframe if periodic */
static void LeakPipe(USB_PIPE *P, UCHAR Type)
{
    memset(P, 0, sizeof(*P));
    P->Dev = Dev;
    P->Head.Ctl = Dev->Head.Ctl;
    P->Type = Type;
    P->Endpoint = 1;
    P->DirIn = 1;
    P->Interval = 1;
    P->MaxPacket = 64;
    P->Mult = 1;
}

/*
 * A pipe's open that runs out of DMA memory part-way through its queue
 * head's transfer descriptors (QhAlloc; record 0003, EHCI, and roadmap task
 * 3.4): each request of a bulk, control and interrupt open made to fail in
 * turn, the queue head's first, then each qTD's; every open fails with
 * USB_ERR_NOMEM and leaves no head, and every block it took is back in the
 * pool. Before the fix the qTDs taken before the failure were not freed.
 */
static void QhAllocPartial(void)
{
    static USB_PIPE p;
    static const UCHAR type[3] = { USB_EP_BULK, USB_EP_CONTROL, USB_EP_INTERRUPT };
    /* a queue's qTDs and the inactive one (record 0117) */
    static const ULONG reqs[3] = { 1 + EHCI_QUEUE_SLOTS, 1 + EHCI_CTL_TDS, 1 + EHCI_QUEUE_INT + 1 };
    ULONG k;
    int t;
    BOOLEAN failed, empty, kept;
    LONG held;
    char what[100];

    Up("a pipe's open out of DMA memory part-way");
    for (t = 0; t < 3; t++) {
        failed = empty = kept = TRUE;
        for (k = 1; k <= reqs[t]; k++) {
            LeakPipe(&p, type[t]);
            held = DmaHeld();
            DmaBlockFailAt = k;
            if (EhciPipeOpen(&p) != USB_ERR_NOMEM) {
                failed = FALSE;
            }
            DmaBlockFailAt = 0;
            if (k == 1) {
                NullFrees++;            /* the absent queue head's block */
            }
            if (p.HcPriv != NULL) {
                empty = FALSE;
            }
            if (DmaHeld() != held) {
                kept = FALSE;
            }
        }
        sprintf(what, "type %u: every open refused with USB_ERR_NOMEM", type[t]);
        CHECK(failed, what);
        sprintf(what, "type %u: no head left on the pipe", type[t]);
        CHECK(empty, what);
        sprintf(what, "type %u: every block taken given back to the pool", type[t]);
        CHECK(kept, what);
        held = DmaHeld();
        LeakPipe(&p, type[t]);
        CHECK(EhciPipeOpen(&p) == USB_OK && DmaHeld() == held + (LONG)reqs[t], "the open with memory takes them all");
        EhciPipeClose(&p);
        CHECK(DmaHeld() == held, "and its close gives them back");
    }
    Down();
}

/* ---- The zero-length packet (design record 0045, section 2.4) ---------- */

static USB_PIPE ZP;
static USB_XFER ZX;

static EQH *ZQ(void) { return (EQH *)ZP.HcPriv; }

/* the qTD slot of the transfer's Nth qTD, in the queue's order */
static int ZSlot(int N)
{
    int slot = (int)ZX.Hc[2];

    while (N-- > 0) {
        slot = ZQ()->SlotNext[slot];
    }
    return slot;
}

static ULONG *ZTd(int N) { return ZQ()->Td[ZSlot(N)]; }
static ULONG ZBytes(int N) { return (ZTd(N)[2] >> 16) & 0x7FFF; }

static void ZOpen(UCHAR Type, UCHAR DirIn, USHORT Mps)
{
    CHECK(TryOpen(&ZP, Dev, Type, (UCHAR)(DirIn ? 1 : 2), DirIn, 1, Mps, 1) == USB_OK && ZP.HcPriv != NULL,
          "the pipe opened");
}

static int ZSubmit(ULONG Len, UCHAR Zero)
{
    ULONG i;

    for (i = 0; i < Len && i < MEM_INTR; i++) {
        Mem[i] = (UCHAR)(i * 11 + 7);
    }
    OutLen = OutPackets = OutZeros = 0;
    Completed = 0;
    Xfer(&ZX, &ZP, Mem, Len, ZP.DirIn);
    ZX.ZeroPacket = Zero;
    return UsbSubmit(&ZX);
}

/* the zero-length qTD expected at place N after N data qTDs, before the
   controller has run */
static void ZeroTdAt(int N)
{
    int i;
    int good = 1;

    CHECK((int)ZX.Hc[0] == N + 1, "X->Hc[0] counts the zero-length qTD");
    if ((int)ZX.Hc[0] != N + 1) {
        return;
    }
    CHECK(ZBytes(N) == 0 && ZQ()->TdLen[ZSlot(N)] == 0, "the zero-length qTD: Total Bytes to Transfer 0");
    CHECK((ZTd(N)[2] & TOK_PID_MASK) == TOK_PID_OUT && (ZTd(N)[2] & TOK_ACTIVE), "an OUT, active");
    CHECK((ZTd(N)[2] & TOK_IOC) && !(ZTd(N)[2] & TOK_TOGGLE),
          "the interrupt on completion on it, the toggle the queue head's");
    CHECK(ZTd(N)[1] == LINK_T && ZTd(N)[0] == ZQ()->TdPhys[ZQ()->Dummy] &&
          !(ZQ()->Td[ZQ()->Dummy][2] & TOK_ACTIVE) && ZQ()->Td[ZQ()->Dummy][0] == LINK_T,
          "its alternate next T, its next the queue's inactive last qTD");
    for (i = 0; i < N; i++) {
        if ((ZTd(i)[2] & TOK_IOC) || ZTd(i)[0] != ZQ()->TdPhys[ZSlot(i + 1)] || ZBytes(i) == 0 ||
            (ZTd(i)[2] & TOK_PID_MASK) != TOK_PID_OUT) {
            good = 0;
        }
    }
    CHECK(good, "each data qTD an OUT with data, without the interrupt, linked to the next, the last to the zero-length qTD");
}

/* the transfer executed: its bytes at the device, in Packets packets of
   data and Zeros of none after them */
static void ZSent(ULONG Len, ULONG Packets, ULONG Zeros)
{
    CHECK(RunUntil(&ZX) && ZX.Status == USB_OK && ZX.Actual == Len && Completed == 1,
          "completed once, USB_OK, the whole length");
    CHECK(OutLen == Len && OutPackets == Packets + Zeros && OutZeros == Zeros && (Zeros == 0 || OutLastZero),
          "the device got the data's packets, and one of no data last where the flag asks for it");
    CHECK(Len > MEM_INTR || memcmp(OutData, Mem, Len) == 0, "the bytes in order");
    CHECK(ToggleErrors == 0 && Strange == 0, "every toggle the device's");
}

static void ZBulk(ULONG Len, int DataTds)
{
    static char name[4][100];
    static int n;
    char *c = name[n++ & 3];

    sprintf(c, "a bulk OUT of %lu bytes at 512 a packet with the flag", (unsigned long)Len);
    UpRun(c);
    ZOpen(USB_EP_BULK, 0, 512);
    CHECK(ZSubmit(Len, 1) == USB_OK, "submitted");
    ZeroTdAt(DataTds);
    ZSent(Len, Len / 512, 1);
    EhciPipeClose(&ZP);
    Down();
}

static void ZInterrupt(void)
{
    UpRun("an interrupt OUT of 32,768 bytes from a page boundary with the flag");
    ZOpen(USB_EP_INTERRUPT, 0, 1024);
    CHECK(ZSubmit(32768, 1) == USB_OK, "submitted");
    CHECK(ZBytes(0) == 20480 && ZBytes(1) == 12288, "two data qTDs, 20,480 and 12,288 bytes");
    ZeroTdAt(2);
    ZSent(32768, 32, 1);

    /* record 0117's queue: eight qTDs for transfers beside the inactive
       one, 20,480 bytes each from a page boundary */
    Case = "an interrupt OUT of all the pipe's qTDs with the flag";
    CHECK(ZQ()->NTd == EHCI_QUEUE_INT + 1 && EHCI_QUEUE_INT == 8, "eight qTDs beside the inactive one");
    CHECK(ZSubmit(7 * 20480UL, 1) == USB_OK, "seven data qTDs and the zero-length one taken");
    ZeroTdAt(7);
    UsbCancelPipe(&ZP);
    Tick(8);
    CHECK(!ZX.Busy && ZX.Status == USB_ERR_ABORTED && Completed == 1, "cancelled before the controller ran");

    Case = "an interrupt OUT of one qTD too many with the flag";
    CHECK(ZSubmit(8 * 20480UL, 1) == USB_ERR_PARAM && !ZX.Busy, "eight data qTDs and the zero-length one refused");
    CHECK(ZQ()->FreeN == 8 && ZQ()->Depth == 0 && ZP.Cur == NULL, "no qTD taken, the pipe empty");
    CHECK(ZSubmit(8 * 20480UL, 0) == USB_OK && ZX.Hc[0] == 8, "the same without the flag taken");
    UsbCancelPipe(&ZP);
    Tick(8);
    CHECK(!ZX.Busy, "cancelled");
    EhciPipeClose(&ZP);
    Down();
}

static void ZPages(void)
{
    static ULONG pfn[3];
    ULONG base = BUF_PHYS >> 12;
    ULONG i;
    int k;
    int guard = 0;

    /* two pages not contiguous, the entry after the list a guard: a qTD
       built from offset Length would hold its page */
    UpRun("a page list whose data ends at a page's end, with the flag");
    ZOpen(USB_EP_BULK, 0, 512);
    pfn[0] = base + 3;
    pfn[1] = base + 1;
    pfn[2] = 0xDEAD;
    for (i = 0; i < 0x4000; i++) {
        Mem[i] = (UCHAR)(i * 3 + (i >> 9));
    }
    Completed = OutLen = OutPackets = OutZeros = 0;
    memset(&ZX, 0, sizeof(ZX));
    ZX.Pipe = &ZP;
    ZX.Length = 8192;
    ZX.ZeroPacket = 1;
    ZX.Complete = SDone;
    ZX.Pfn = pfn;
    CHECK(UsbSubmit(&ZX) == USB_OK, "submitted");
    CHECK(ZTd(0)[3] == pfn[0] << 12 && ZTd(0)[4] == pfn[1] << 12 && ZTd(0)[5] == 0, "the data qTD on the two pages");
    ZeroTdAt(1);
    for (k = 3; k < 8; k++) {
        if ((ZTd(1)[k] & ~0xFFFUL) == 0xDEAD000UL) {
            guard = 1;
        }
    }
    CHECK(!guard, "no qTD holds the page after the list's last");
    CHECK(RunUntil(&ZX) && ZX.Status == USB_OK && ZX.Actual == 8192 && Completed == 1, "8,192 bytes");
    CHECK(OutLen == 8192 && OutPackets == 17 && OutZeros == 1 && memcmp(OutData, Mem + 0x3000, 4096) == 0 &&
          memcmp(OutData + 4096, Mem + 0x1000, 4096) == 0, "the two pages in the list's order, and the zero-length packet");

    Case = "a page list whose data ends inside a page, with the flag";
    Completed = OutLen = OutPackets = OutZeros = 0;
    memset(&ZX, 0, sizeof(ZX));
    ZX.Pipe = &ZP;
    ZX.Length = 4096;
    ZX.ZeroPacket = 1;
    ZX.Complete = SDone;
    ZX.Pfn = pfn;
    ZX.PageOff = 0x800;
    CHECK(UsbSubmit(&ZX) == USB_OK, "submitted");
    CHECK(ZTd(0)[3] == (pfn[0] << 12) + 0x800 && ZTd(0)[4] == pfn[1] << 12, "the data qTD from the first page's middle");
    ZeroTdAt(1);
    CHECK(RunUntil(&ZX) && ZX.Status == USB_OK && ZX.Actual == 4096 && Completed == 1, "4,096 bytes");
    CHECK(OutLen == 4096 && OutPackets == 9 && OutZeros == 1 && memcmp(OutData, Mem + 0x3800, 2048) == 0 &&
          memcmp(OutData + 2048, Mem + 0x1000, 2048) == 0, "both halves in order, and the zero-length packet");
    CHECK(ToggleErrors == 0 && Strange == 0, "every toggle the device's, no address of nothing");
    EhciPipeClose(&ZP);
    Down();
}

static void ZNoCase(void)
{
    UpRun("a bulk IN of whole packets with the flag");
    ZOpen(USB_EP_BULK, 1, 512);
    InEnd[0] = 1024;
    InMsgs = 1;
    CHECK(ZSubmit(1024, 1) == USB_OK, "submitted");
    CHECK(ZX.Hc[0] == 1 && ZBytes(0) == 1024 && (ZTd(0)[2] & TOK_IOC), "one qTD, no zero-length qTD");
    CHECK(RunUntil(&ZX) && ZX.Status == USB_OK && ZX.Actual == 1024 && memcmp(Mem, InData, 1024) == 0,
          "completed, the data");
    EhciPipeClose(&ZP);
    Down();

    UpRun("a bulk OUT with a short last packet and the flag");
    ZOpen(USB_EP_BULK, 0, 512);
    CHECK(ZSubmit(1000, 1) == USB_OK, "submitted");
    CHECK(ZX.Hc[0] == 1 && ZBytes(0) == 1000 && (ZTd(0)[2] & TOK_IOC), "one qTD, no zero-length qTD");
    ZSent(1000, 2, 0);

    Case = "a bulk OUT of length 0 with the flag";
    CHECK(ZSubmit(0, 1) == USB_OK, "submitted");
    CHECK(ZX.Hc[0] == 1 && ZBytes(0) == 0 && (ZTd(0)[2] & TOK_IOC), "its one qTD of no data, no second");
    ZSent(0, 0, 1);

    Case = "a bulk OUT of whole packets, the flag clear";
    CHECK(ZSubmit(1024, 0) == USB_OK, "submitted");
    CHECK(ZX.Hc[0] == 1 && ZBytes(0) == 1024 && (ZTd(0)[2] & TOK_IOC), "one qTD, no zero-length qTD");
    ZSent(1024, 2, 0);
    EhciPipeClose(&ZP);
    Down();
}

static void ZStall(void)
{
    UpRun("a stall on the zero-length qTD");
    ZOpen(USB_EP_BULK, 0, 512);
    StallZero = 1;
    CHECK(ZSubmit(1024, 1) == USB_OK, "submitted");
    ZeroTdAt(1);
    CHECK(RunUntil(&ZX) && ZX.Status == USB_ERR_STALL && ZX.Actual == 1024 && Completed == 1,
          "USB_ERR_STALL, Actual the whole length");
    CHECK(ZP.Halted, "the pipe marked halted");
    CHECK(OutLen == 1024 && Strange == 0, "the data sent before it");
    EhciPipeClose(&ZP);
    Down();
}

int main(void)
{
    /* each line out at once, so that a run that ends early keeps its readings */
    setvbuf(stdout, NULL, _IONBF, 0);
    Intervals();
    HighBandwidth();
    Spread();
    SIso();
    BudgetHigh();
    BudgetSplit();
    BudgetMultiTt();
    IsoInCmasks();
    IsoBeside();
    IsoMixed();
    IsoAfterKeys();
    BeforeSwitch();
    ClearLimits();
    InterruptsAsBefore();
    StartRunning();
    SControl();
    SBulk();
    SBabble();
    SInterrupt();
    SIsoch();
    IsoFullRing();
    IsoCancelWaits();
    IsoBoundary();
    SCancelPart();
    Sizes();
    QhAllocPartial();
    ZBulk(512, 1);
    ZBulk(1024, 1);
    ZBulk(512 * 64, 2);
    ZBulk(20480, 1);
    ZInterrupt();
    ZPages();
    ZNoCase();
    ZStall();
    if (Fails == 0) {
        printf("test_ehci_ctsched: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ehci_ctsched: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
