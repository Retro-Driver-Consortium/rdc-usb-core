/*
 * test_ehci_ctsplit.c - the EHCI core's control data stage in as many
 * qTDs as it needs (design record 0055, sections 3 and 8) on the fake host
 * of the contract (src/ehci/hcehci.c built with RDCU_ON_CONTRACT, through
 * its table RdcuCoreEhci and the front): EhciPipeOpen, EhciSubmit, CheckQh
 * and EhciCancel under UsbSubmit, UsbCancelPipe and the deferred run
 * (RdcuCtlDeferred). These are the cases of the interim seam's suite
 * test_ehci_ctlsplit.c that test_ehci_ct.c does not cover (design record
 * 0056, section 13.4; release 2's task 2.3-2), each written against the
 * contract's entries; docs/testing/seam-cases-ehcib.md lists the old cases
 * and where each is now.
 *
 * As test_x98_ehci.c does, it includes test_ehci_ct.c for its register
 * model (EHCI 1.0, sections 2.2 and 2.3, the doorbell answered at once),
 * its fake host, its runner and its helpers (Fresh, StartIt, StopIt,
 * EndIt, MkDev), and runs only the cases below. Its own models:
 *
 * - The queue head's execution (EHCI 1.0): the queue advanced when the
 *   overlay is neither Active nor Halted, by the Alternate Next pointer
 *   when Total Bytes to Transfer is not 0 and its T bit is 0, else by the
 *   Next pointer (4.10.2); the data toggle from the qTD, DTC being set
 *   (Table 3-19); packets of the queue head's Maximum Packet Length or what
 *   is left; a packet that crosses a page taken through the next buffer
 *   pointer and C_Page, a C_Page past 4 an error of the core's (3.5.4,
 *   4.10.6); the qTD retired at 0 bytes left, at a short IN packet or
 *   halted (4.10.3), its token written back. One qTD is retired a step, so
 *   that a case can poll or cancel between any two. The fake's device
 *   addresses are not the processor's, so the model finds each qTD the
 *   queue head names among the pipe's own (EQH.TdPhys).
 * - Behind it ctldev.h's device, which follows buffer addresses only:
 *   SETUP, data and status packets, their toggles, a stall, an error or a
 *   babble at a data packet or at the status.
 * - The core's DMA requests counted (the shared pool's blocks), and the
 *   requests the core makes refused from the Nth on (test_ehci_ct.c's
 *   DmaBlockFailAt); Clear TT Buffer reports (UsbTtClearReport) counted
 *   in place of the hub class's.
 * - A second controller with registers of its own, for each one's
 *   inactive qTD.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#if !defined(_WIN32)
#define _XOPEN_SOURCE 600
#endif
#include "fakehost.h"

/* the core's successful DMA requests, counted where test_ehci_ct.c's
   CountDmaAlloc records them; the reports of a Clear TT Buffer counted in
   place of the hub class's */
static void SplitRecord(RDCU_U32 Bytes, RDCU_U32 Ops);
#define FhRecordStartWork SplitRecord
#define UsbTtClearReport(p) SplitTtReport(p)

#undef main
#define main ehci_ctsplit_unused_main
#include "test_ehci_ct.c"
#undef main
#undef FhRecordStartWork
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

#include "ctldev.h"

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-ehcib-seam-mutations.py);
   test_ehci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static int DmaTaken;            /* the core's DMA requests answered */
static int Reports;             /* Clear TT Buffer reports */

/* Any context: the fake's own record, then the count */
static void SplitRecord(RDCU_U32 Bytes, RDCU_U32 Ops)
{
    if (Bytes != 0) {
        DmaTaken++;
    }
    FhRecordStartWork(Bytes, Ops);
}

/* Any context, the lock held or not, as the hub class's */
void SplitTtReport(USB_PIPE *Pipe)
{
    (void)Pipe;
    Reports++;
}

/* the core's blocks out of the pool: taken less given back; a failed
   queue head's absent block, given back as NULL, frees nothing */
static int Out(int NullFrees)
{
    return DmaTaken - ((int)DmaFrees - NullFrees);
}

/* ---- The machine ------------------------------------------------------- */

static USB_DEV *Dev;
static USB_DEV *Hub;
static USB_PIPE *P;
static USB_XFER X;
static ULONG Completed;
static int BadPage;             /* C_Page past the last buffer pointer */
static int BadTotal;            /* a qTD asking for more than its pointers reach */
static int Live;

static void SDone(USB_XFER *Xf)
{
    (void)Xf;
    Completed++;
}

static EQH *Q(void) { return (EQH *)P->HcPriv; }

/* the qTD of the pipe at a device address, or NULL */
static ULONG *Virt(ULONG Phys)
{
    EQH *q = Q();
    int i;

    if (q == NULL) {
        return NULL;
    }
    for (i = 0; i < q->NTd; i++) {
        if (q->TdPhys[i] == (Phys & ~0x1FUL)) {
            return q->Td[i];
        }
    }
    return NULL;
}

/* one deferred run, as the host's; the context restored after it */
static void SPoll(void)
{
    int saved = FhContext();

    FhSetContext(FH_CTX_DEFERRED);
    RdcuCoreEhci.CtlDeferred(Ctl);
    FhSetContext(saved);
}

/* the pipe's transfers ended and their callbacks run; work context */
static void SCancel(void)
{
    FhSetContext(FH_CTX_WORK);
    UsbCancelPipe(P);
    SPoll();
}

/* A fresh controller started, a high-speed hub at address 9 (slot 2) and
   a device at address 1 (slot 1), behind the hub's port 2 unless high
   speed; its default pipe ready to open; work context */
static void SUp(const char *Name, UCHAR Speed, USHORT Mps)
{
    if (Live) {
        NoViolation();
    }
    Fresh(Name, 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK && Hc->Running, "the start succeeds");
    Live = 1;
    DmaBlockFailAt = 0;
    Hub = MkDev(2, USB_SPEED_HIGH, 9, NULL, 0);
    Hub->IsHub = 1;
    Dev = MkDev(1, Speed, 1, Speed != USB_SPEED_HIGH ? Hub : NULL, (UCHAR)(Speed != USB_SPEED_HIGH ? 2 : 0));
    P = &Dev->Ep0;
    P->Type = USB_EP_CONTROL;
    P->Endpoint = 0;
    P->MaxPacket = Mps;
}

static int SOpen(void)
{
    int r = EhciPipeOpen(P);

    P->Opened = (UCHAR)(r == USB_OK);
    return r;
}

/* the pipe closed, the controller stopped and destroyed, everything back */
static void SDown(void)
{
    FhSetContext(FH_CTX_WORK);
    EhciPipeClose(P);
    P->Opened = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped, its halt seen");
    Dev->InUse = Hub->InUse = 0;
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block and page back");
    NoViolation();
    Live = 0;
}

static int SSubmit(ULONG Phys, ULONG Len, int In)
{
    memset(&X, 0, sizeof(X));
    X.Pipe = P;
    X.SetupPhys = 0x7000;
    X.Phys = Phys;
    X.Length = Len;
    X.DirIn = (UCHAR)In;
    X.Complete = SDone;
    Completed = 0;
    FhSetContext(FH_CTX_WORK);
    return UsbSubmit(&X);
}

/* the address of byte 0 of the next N bytes, and C_Page moved past them */
static ULONG Take(ULONG *qh, ULONG N)
{
    ULONG cp = (qh[6] >> 12) & 7;
    ULONG off = qh[7] & 0xFFF;
    ULONG at;

    if (cp > 4) {
        BadPage++;
        return 0;
    }
    at = (qh[7 + cp] & ~0xFFFUL) + off;
    if (off + N > 0x1000) {
        /* the packet ends in the next page: contiguous, so its pointer must
           be the page after */
        if (cp + 1 > 4 || (qh[7 + cp + 1] & ~0xFFFUL) != (qh[7 + cp] & ~0xFFFUL) + 0x1000) {
            BadPage++;
        }
    }
    off += N;
    if (off >= 0x1000) {
        cp++;
        off -= 0x1000;
    }
    qh[6] = (qh[6] & ~(7UL << 12)) | ((cp & 7) << 12);
    qh[7] = (qh[7] & ~0xFFFUL) | off;
    return at;
}

/* One qTD executed to its retirement. FALSE when the queue has nothing to
   do (idle, halted, or at an inactive qTD). As the controller, any time
   the case's thread runs it */
static BOOLEAN SStep(void)
{
    ULONG *qh = Q()->Qh;
    ULONG mps = (qh[1] >> 16) & 0x7FF;
    ULONG *t;
    ULONG total, got;
    int r, tog, pid;

    if (qh[6] & TOK_HALTED) {
        return FALSE;
    }
    if (!(qh[6] & TOK_ACTIVE)) {
        ULONG ptr = (((qh[6] >> 16) & 0x7FFF) != 0 && !(qh[5] & LINK_T)) ? qh[5] : qh[4];
        int k;
        if (ptr & LINK_T) {
            return FALSE;
        }
        t = Virt(ptr);
        CHECK(t != NULL, "the queue head names a qTD of its own");
        if (t == NULL || !(t[2] & TOK_ACTIVE)) {
            return FALSE;
        }
        CHECK((qh[1] & (1UL << 14)) != 0, "DTC set");
        qh[3] = ptr & ~0x1FUL;
        qh[4] = t[0];
        qh[5] = t[1];
        qh[6] = t[2];
        for (k = 3; k < 8; k++) {
            qh[4 + k] = t[k];
        }
        if (((t[2] >> 16) & 0x7FFF) > 0x5000 - (t[3] & 0xFFF)) {
            BadTotal++;
        }
    }
    t = Virt(qh[3]);
    if (t == NULL) {
        return FALSE;
    }
    pid = (int)((qh[6] & TOK_PID_MASK) >> 8);
    for (;;) {
        total = (qh[6] >> 16) & 0x7FFF;
        tog = (qh[6] & TOK_TOGGLE) ? 1 : 0;
        got = 0;
        if (pid == 2) {
            CdSetup(tog, total);
            got = total;
            r = DEV_OK;
        } else if (total == 0 && t == Q()->Td[(int)X.Hc[0] - 1]) {
            r = CdStatus(pid == 1, tog, total);
        } else {
            r = CdData(pid == 1, tog, total, &got);
        }
        if (r != DEV_OK) {
            qh[6] &= ~(ULONG)TOK_ACTIVE;
            qh[6] |= TOK_HALTED;
            if (r == DEV_BABBLE) {
                qh[6] |= TOK_BABBLE;
            } else if (r == DEV_ERROR) {
                qh[6] = (qh[6] & ~(3UL << 10)) | TOK_XACT;
            }
            break;
        }
        if (pid != 2 && got != 0) {
            CdAt(Take(qh, got), got);
        }
        total -= got;
        qh[6] = (qh[6] & ~(0x7FFFUL << 16)) | (total << 16);
        qh[6] ^= TOK_TOGGLE;
        if (total == 0 || (pid == 1 && got < mps)) {
            qh[6] &= ~(ULONG)TOK_ACTIVE;
            break;
        }
    }
    t[2] = qh[6];
    return TRUE;
}

static int ActiveLeft(void)
{
    int i, n = 0;

    for (i = 0; i < Q()->NTd; i++) {
        n += (Q()->Td[i][2] & TOK_ACTIVE) != 0;
    }
    return n;
}

/* steps and deferred runs to the end; the run after each step but the
   last must leave the transfer on the pipe */
static int SRun(void)
{
    int n = 0;

    while (X.Busy && n < 20) {
        if (!SStep()) {
            break;
        }
        n++;
        SPoll();
    }
    return n;
}

/* the case whose first failure Whole has printed: one line a case */
static const char *WholeFailed;

static void SWhole(UCHAR Speed, USHORT Mps, ULONG Phys, ULONG Len, int In)
{
    int n;

    CdArm(Mps, Phys, Len, Len, In);
    BadPage = BadTotal = 0;
    CHECK(SSubmit(Phys, Len, In) == USB_OK, "submitted");
    n = SRun();
    Checks++;
    if (X.Busy || X.Status != USB_OK || X.Actual != Len || Completed != 1 || Cd.Moved != Len || Cd.Statuses != 1 ||
        !CdGood() || BadPage != 0 || BadTotal != 0 || n > 6 || ActiveLeft() != 0) {
        if (Case != WholeFailed) {
            WholeFailed = Case;
            printf("FAIL [%s] speed %d mps %u phys %08lx len %lu %s: busy %d status %ld actual %lu moved %lu toggles %d "
                   "addr %d stage %d after %d page %d total %d qtds %d active %d\n",
                   Case, Speed, Mps, (unsigned long)Phys, (unsigned long)Len, In ? "IN" : "OUT", X.Busy, (long)X.Status,
                   (unsigned long)X.Actual, (unsigned long)Cd.Moved, Cd.BadToggle, Cd.BadAddr, Cd.BadStage,
                   Cd.DataAfterEnd, BadPage, BadTotal, n, ActiveLeft());
        }
        Fails++;
        if (X.Busy) {
            SCancel();
        }
    }
}

static const ULONG Offsets[] = { 0, 1, 64, 0xFC1, 0xFFF };
static const ULONG Lengths[] = { 0, 1, 8, 63, 64, 65, 2048, 4096, 16384, 16385, 16386, 20415, 20416, 20417, 20479, 20480,
                                 20481, 32768, 40960, 65472, 65535 };
static const USHORT Sizes[] = { 8, 16, 32, 64 };

static void Lengthwise(void)
{
    static char name[5][64];
    static const char *speedName[3] = { "full", "high", "low" };
    int s, o, l, in;

    for (s = 0; s < 5; s++) {
        UCHAR speed = (UCHAR)((s == 4) ? USB_SPEED_LOW : (s == 3) ? USB_SPEED_HIGH : USB_SPEED_FULL);
        USHORT mps = (USHORT)((s == 4) ? 8 : Sizes[s]);
        sprintf(name[s], "every length and offset, %s speed, packets of %u",
                speedName[s == 4 ? 2 : (s == 3 ? 1 : 0)], mps);
        SUp(name[s], speed, mps);
        CHECK(SOpen() == USB_OK, "opened");
        CHECK(Q()->NTd == 6, "six qTDs");
        for (o = 0; o < (int)(sizeof(Offsets) / sizeof(Offsets[0])); o++) {
            for (l = 0; l < (int)(sizeof(Lengths) / sizeof(Lengths[0])); l++) {
                for (in = 0; in < 2; in++) {
                    SWhole(speed, mps, 0x100000 + Offsets[o], Lengths[l], in);
                }
            }
        }
        SDown();
    }
    /* full speed at 64 bytes, as any device behind a high speed hub may be */
    SUp("every length and offset, full speed, packets of 64", USB_SPEED_FULL, 64);
    CHECK(SOpen() == USB_OK, "opened");
    SWhole(USB_SPEED_FULL, 64, 0x100040, 65535, 1);
    SWhole(USB_SPEED_FULL, 64, 0x100040, 65535, 0);
    SDown();
}

/* every offset: the longest stage in at most four data qTDs, and one byte
   about each edge of one qTD */
static void EveryOffset(void)
{
    static char name[4][48];
    int s;
    ULONG o;

    for (s = 0; s < 4; s++) {
        sprintf(name[s], "every offset, packets of %u", Sizes[s]);
        SUp(name[s], (UCHAR)(Sizes[s] == 64 ? USB_SPEED_HIGH : USB_SPEED_FULL), Sizes[s]);
        CHECK(SOpen() == USB_OK, "opened");
        for (o = 0; o < 4096; o++) {
            ULONG edge = 0x5000 - o;
            int k, n, ok;
            CHECK(SSubmit(0x200000 + o, 65535, 1) == USB_OK, "65,535 bytes taken");
            n = (int)X.Hc[0];
            ok = n >= 4 && n <= 6;
            for (k = 1; ok && k < n - 1; k++) {
                ULONG len = (Q()->Td[k][2] >> 16) & 0x7FFF;
                if (len > 0x5000 - (Q()->Td[k][3] & 0xFFF) || (k < n - 2 && len % Sizes[s] != 0) || len == 0) {
                    ok = 0;
                }
            }
            CHECK(ok, "its qTDs: three or four, whole packets, within five pages");
            SCancel();
            CHECK(SSubmit(0x200000 + o, edge, 0) == USB_OK && X.Hc[0] == 3, "the most one qTD holds: one data qTD");
            SCancel();
            CHECK(SSubmit(0x200000 + o, edge + 1, 0) == USB_OK && X.Hc[0] == 4, "one byte more: two");
            SCancel();
        }
        SDown();
    }
}

/* a stage of one qTD as it was before the split, dword for dword */
static void AsBefore(void)
{
    int in, k;

    SUp("2,048 bytes as before the split", USB_SPEED_HIGH, 64);
    CHECK(SOpen() == USB_OK, "opened");
    for (in = 0; in < 2; in++) {
        EQH *q;
        CHECK(SSubmit(0x100040, 2048, in) == USB_OK, "submitted");
        q = Q();
        CHECK(X.Hc[0] == 3 && q->DataTd == 1, "SETUP, data, STATUS");
        CHECK(q->Td[0][0] == q->TdPhys[1] && q->Td[0][1] == LINK_T && q->Td[0][3] == 0x7000 &&
              q->Td[0][2] == (TOK_PID_SETUP | (8UL << 16) | TOK_CERR3 | TOK_ACTIVE), "the SETUP qTD");
        CHECK(q->Td[1][0] == q->TdPhys[2] && q->Td[1][1] == q->TdPhys[2] && q->Td[1][3] == 0x100040 &&
              q->Td[1][2] == ((in ? TOK_PID_IN : TOK_PID_OUT) | TOK_TOGGLE | (2048UL << 16) | TOK_CERR3 | TOK_ACTIVE),
              "the data qTD");
        for (k = 1; k < 5; k++) {
            CHECK(q->Td[1][3 + k] == 0x100000UL + 0x1000UL * k, "its page pointers");
        }
        CHECK(q->Td[2][0] == LINK_T && q->Td[2][1] == LINK_T &&
              q->Td[2][2] == ((in ? TOK_PID_OUT : TOK_PID_IN) | TOK_TOGGLE | TOK_IOC | TOK_CERR3 | TOK_ACTIVE),
              "the STATUS qTD");
        CHECK(q->Qh[4] == q->TdPhys[0] && q->Qh[5] == LINK_T && !(q->Qh[6] & TOK_ACTIVE), "the queue head's links");
        SCancel();
    }
    SDown();
}

/* the links and toggles of a stage of several qTDs */
static void Links(void)
{
    int k, n, ioc = 0, tog = 1;

    SUp("65,472 bytes at the WDM host's offset", USB_SPEED_HIGH, 64);
    CHECK(SOpen() == USB_OK, "opened");
    CHECK(SSubmit(0x100040, 65472, 1) == USB_OK, "submitted");
    n = (int)X.Hc[0];
    CHECK(n == 6, "four data qTDs");
    for (k = 1; k < n - 1; k++) {
        ULONG len = (Q()->Td[k][2] >> 16) & 0x7FFF;
        CHECK(Q()->Td[k][1] == Q()->TdPhys[n - 1], "every data qTD's alternate next the STATUS qTD");
        CHECK(Q()->Td[k][0] == Q()->TdPhys[k + 1], "its next the next qTD");
        CHECK(((Q()->Td[k][2] & TOK_TOGGLE) ? 1 : 0) == tog, "its toggle");
        tog ^= (int)((len / 64) & 1);
        ioc += (Q()->Td[k][2] & TOK_IOC) != 0;
    }
    CHECK(n > 0 && ioc == 0 && (Q()->Td[n - 1][2] & TOK_IOC), "the interrupt on completion on STATUS alone");
    SCancel();
    SDown();
}

/* after a case: the pipe idle, no qTD Active, and the next transfer good */
static void SAfterwards(void)
{
    CHECK(ActiveLeft() == 0, "no qTD left Active");
    CHECK(P->Cur == NULL && Completed == 1, "the pipe empty, one completion");
    P->Halted = 0;
    FhSetContext(FH_CTX_WORK);
    CHECK(EhciPipeReset(P) == USB_OK, "the pipe reset");
    SWhole(Dev->Speed, P->MaxPacket, 0x300000, 18, 1);
}

/* the data qTDs of a stage of 65,535 bytes at offset 64: where each ends */
static const ULONG Ends[4] = { 20416, 40896, 61376, 65535 };

static void Shorts(UCHAR Speed)
{
    int k, j;

    SUp(Speed == USB_SPEED_HIGH ? "a short packet in each data qTD, high speed" :
          "a short packet in each data qTD, full speed", Speed, 64);
    CHECK(SOpen() == USB_OK, "opened");
    for (k = 0; k < 4; k++) {
        ULONG from = (k == 0) ? 0 : Ends[k - 1];
        ULONG lens[4];
        lens[0] = from;             /* 0 bytes at its start */
        lens[1] = from + 1;
        lens[2] = from + 63;
        lens[3] = Ends[k] - 1;
        for (j = 0; j < 4; j++) {
            int n;
            CdArm(64, 0x100040, 65535, lens[j], 1);
            BadPage = BadTotal = 0;
            CHECK(SSubmit(0x100040, 65535, 1) == USB_OK, "submitted");
            n = SRun();
            CHECK(!X.Busy && X.Status == USB_OK && X.Actual == lens[j], "USB_OK, Actual what the device sent");
            CHECK(CdGood() && Cd.Statuses == 1 && BadPage == 0, "STATUS after it and no data packet more");
            CHECK(n == k + 3, "no qTD between executed");
            if (X.Busy) {
                SCancel();
            }
            SAfterwards();
        }
    }
    SDown();
}

/* the qTD of the data packet that fails: the packet from which it starts */
static void Failures(UCHAR Speed)
{
    static const int how[3] = { DEV_STALL, DEV_ERROR, DEV_BABBLE };
    static const int want[3] = { USB_ERR_STALL, USB_ERR_IO, USB_ERR_BABBLE };
    const char *name = Speed == USB_SPEED_HIGH ? "a failure in each data qTD, high speed" :
                       "a failure in each data qTD, full speed";
    const char *status = Speed == USB_SPEED_HIGH ? "STATUS failing, high speed" : "STATUS failing, full speed";
    int k, h, in, first;

    for (k = 0; k < 4; k++) {
        ULONG from = (k == 0) ? 0 : Ends[k - 1];
        for (h = 0; h < 3; h++) {
            for (in = 0; in < 2; in++) {
                for (first = 0; first < 2; first++) {
                    SUp(name, Speed, 64);
                    CHECK(SOpen() == USB_OK, "opened");
                    CdArm(64, 0x100040, 65535, 65535, in);
                    Cd.FailAt = (long)(from / 64) + (first ? 0 : 3);
                    Cd.FailHow = how[h];
                    Reports = 0;
                    CHECK(SSubmit(0x100040, 65535, in) == USB_OK, "submitted");
                    SRun();
                    CHECK(!X.Busy && X.Status == want[h], "its status");
                    CHECK(X.Actual == from, "Actual the qTDs before it");
                    CHECK(Cd.Statuses == 0, "no STATUS");
                    CHECK(Reports == (how[h] != DEV_STALL), "Clear TT Buffer reported once, unless a stall");
                    if (X.Busy) {
                        SCancel();
                    }
                    SAfterwards();
                    SDown();
                }
            }
        }
    }

    for (h = 0; h < 2; h++) {
        for (k = 0; k < 2; k++) {
            SUp(status, Speed, 64);
            CHECK(SOpen() == USB_OK, "opened");
            CdArm(64, 0x100040, 65535, k ? 100 : 65535, 1);
            Cd.FailStatus = how[h];
            CHECK(SSubmit(0x100040, 65535, 1) == USB_OK, "submitted");
            SRun();
            CHECK(!X.Busy && X.Status == want[h], "its status");
            CHECK(X.Actual == (k ? 100UL : 65535UL), "Actual the data moved");
            CHECK(Cd.Statuses == 1, "STATUS once");
            if (X.Busy) {
                SCancel();
            }
            SAfterwards();
            SDown();
        }
    }
}

static void Cancels(UCHAR Speed)
{
    const char *name = Speed == USB_SPEED_HIGH ? "a cancel at each retirement, high speed" :
                       "a cancel at each retirement, full speed";
    int at, k, sh;

    for (sh = 0; sh < 2; sh++) {
        int steps = sh ? 4 : 6;     /* SETUP, the data qTDs executed, STATUS */
        for (at = 0; at <= steps; at++) {
            SUp(name, Speed, 64);
            CHECK(SOpen() == USB_OK, "opened");
            CdArm(64, 0x100040, 65535, sh ? Ends[0] + 5 : 65535, 1);
            CHECK(SSubmit(0x100040, 65535, 1) == USB_OK, "submitted");
            for (k = 0; k < at; k++) {
                CHECK(SStep(), "a qTD to execute");
            }
            Reports = 0;
            SCancel();
            if (at == steps) {
                CHECK(!X.Busy && X.Status == USB_OK && X.Actual == (sh ? Ends[0] + 5 : 65535UL),
                      "all retired before the cancel: completed");
            } else {
                CHECK(!X.Busy && X.Status == USB_ERR_ABORTED && X.Actual == 0, "aborted");
            }
            CHECK(Reports == (at != steps), "Clear TT Buffer reported by a cancel with a qTD Active");
            SAfterwards();
            SDown();
        }
    }
}

static void Exhausted(void)
{
    int k, taken, frees, base;

    SUp("the open with the pool at its end", USB_SPEED_HIGH, 64);
    for (k = 0; k < 7; k++) {
        taken = DmaTaken;
        frees = (int)DmaFrees;
        DmaBlockFailAt = (ULONG)k + 1;
        CHECK(SOpen() == USB_ERR_NOMEM, "refused");
        DmaBlockFailAt = 0;
        /* the first request failed: the queue head's block is absent, and
           its free, the one free then made, gives nothing back */
        CHECK((int)DmaFrees - frees == DmaTaken - taken + (k == 0 ? 1 : 0) && DmaTaken - taken == k,
              "everything given back");
        CHECK(P->HcPriv == NULL, "no queue head");
    }
    base = Out(0);
    CHECK(SOpen() == USB_OK && Out(0) == base + 7, "seven blocks: the queue head and six qTDs");
    SWhole(USB_SPEED_HIGH, 64, 0x100000, 64, 1);
    SDown();
}

static int SubmitsSeen;
static int CountSubmit(USB_XFER *Xf)
{
    (void)Xf;
    SubmitsSeen++;
    return USB_OK;
}

/* a transfer the case expected refused but taken: ended, so that the
   case goes on with its transfer free */
static void TakenBack(void)
{
    OS_IRQL irql;

    if (X.Busy) {
        irql = HsLock(Hc);
        UsbXferDone(&X, USB_ERR_ABORTED, 0);
        HsUnlock(Hc, irql);
        SPoll();
        SubmitsSeen = 0;
    }
}

static void Shared(void)
{
    static ULONG pfn[20];
    static HCD_OPS ops;
    OS_IRQL irql;
    int r;

    SUp("a stage the six qTDs cannot hold, at the core", USB_SPEED_HIGH, 64);
    CHECK(SOpen() == USB_OK, "opened");
    memset(&X, 0, sizeof(X));
    X.Pipe = P;
    X.SetupPhys = 0x7000;
    X.Phys = 0x100000;
    X.Length = 4 * 20480 + 1;
    X.DirIn = 1;
    irql = HsLock(Hc);
    r = EhciSubmit(&X);
    HsUnlock(Hc, irql);
    CHECK(r == USB_ERR_PARAM, "refused");
    CHECK(ActiveLeft() == 0 && (Q()->Qh[4] & LINK_T), "nothing written: no qTD Active, the queue head's link T");
    X.Length = 4 * 20480;
    irql = HsLock(Hc);
    r = EhciSubmit(&X);
    HsUnlock(Hc, irql);
    CHECK(r == USB_OK && X.Hc[0] == 6, "one byte less: six qTDs");
    irql = HsLock(Hc);
    QhIdle(Q(), TRUE);
    HsUnlock(Hc, irql);
    SDown();

    SUp("what UsbSubmit refuses", USB_SPEED_HIGH, 64);
    CHECK(SOpen() == USB_OK, "opened");
    ops = EhciOps;
    ops.Submit = CountSubmit;
    Hc->Ops = &ops;
    SubmitsSeen = 0;
    CHECK(SSubmit(0x100000, 65536, 1) == USB_ERR_PARAM && !X.Busy, "65,536 bytes refused");
    TakenBack();
    CHECK(SSubmit(0x100000, 0xFFFFFFFFUL, 0) == USB_ERR_PARAM && !X.Busy, "FFFFFFFFh bytes refused");
    TakenBack();
    memset(&X, 0, sizeof(X));
    X.Pipe = P;
    X.Pfn = pfn;
    X.Length = 64;
    X.DirIn = 1;
    X.Complete = SDone;
    CHECK(UsbSubmit(&X) == USB_ERR_PARAM && !X.Busy, "a page list refused");
    TakenBack();
    CHECK(SubmitsSeen == 0 && P->Cur == NULL, "the core not called, the pipe empty");
    CHECK(SSubmit(0x100000, 65535, 1) == USB_OK && SubmitsSeen == 1, "65,535 bytes given to the core");
    irql = HsLock(Hc);
    UsbXferDone(&X, USB_ERR_ABORTED, 0);
    HsUnlock(Hc, irql);
    SPoll();
    CHECK(Completed == 1 && !X.Busy && P->Cur == NULL, "ended, its callback once");
    Hc->Ops = &EhciOps;
    SDown();
}

/* ---- A second controller's registers ------------------------------------ */

static RDCU_U8 Win2[0x100];
static RDCU_U32 Cmd2, Sts2, Cf2;
static struct RdcuHost Host2;

static RDCU_U32 Model2Read(RDCU_U32 Off, int Width)
{
    switch (Off) {
    case 0:
        return Width == 1 ? 0x20 : 0x01000020UL;
    case 4:
        return 0x00000002UL;                    /* two ports, no companion */
    case OPB + EOP_USBCMD:
        return Cmd2;
    case OPB + EOP_USBSTS:
        return Sts2 | ((Cmd2 & CMD_RS) ? 0 : STS_HALTED) |
               (((Cmd2 & CMD_ASE) && (Cmd2 & CMD_RS)) ? STS_ASS : 0) |
               (((Cmd2 & CMD_PSE) && (Cmd2 & CMD_RS)) ? STS_PSS : 0);
    case OPB + EOP_CONFIGFLAG:
        return Cf2;
    case OPB + 0x44:
    case OPB + 0x48:
        return PORT_PP;
    default:
        return 0;
    }
}

static void Model2Write(RDCU_U32 Off, RDCU_U32 Value)
{
    switch (Off) {
    case OPB + EOP_USBCMD:
        if (Value & CMD_HCRESET) {
            Cmd2 = 0;
            Sts2 = 0;
            Cf2 = 0;
            return;
        }
        Cmd2 = Value & ~CMD_IAAD;
        if (Value & CMD_IAAD) {
            Sts2 |= STS_IAA;
        }
        return;
    case OPB + EOP_USBSTS:
        Sts2 &= ~(Value & STS_ACK_MASK);
        return;
    case OPB + EOP_CONFIGFLAG:
        Cf2 = Value & 1;
        return;
    default:
        return;
    }
}

static int InWin2(volatile void *Base, RDCU_U32 Offset)
{
    volatile RDCU_U8 *a = (volatile RDCU_U8 *)Base + Offset;

    return a >= Win2 && a < Win2 + sizeof(Win2);
}

/* Register model, any context */
static RDCU_U32 TwoRead(volatile void *Base, RDCU_U32 Offset, int Width)
{
    if (InWin2(Base, Offset)) {
        return Model2Read((RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win2), Width);
    }
    return ModelRead(Base, Offset, Width);
}

/* Register model, any context */
static void TwoWrite(volatile void *Base, RDCU_U32 Offset, int Width, RDCU_U32 Value)
{
    if (InWin2(Base, Offset)) {
        Model2Write((RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win2), Value);
        return;
    }
    ModelWrite(Base, Offset, Width, Value);
}

/* two EHCIs, each with an inactive qTD of its own (design record 0056,
   section 5.1, step 3b) */
static void TwoStops(void)
{
    RDCU_PCI_ID id;
    RDCU_CTL *ctl2 = RDCU_NULL;
    RDCU_START start2;
    RDCU_STARTED started2;
    USB_HC *hc2;
    EHC *e1, *e2;
    ULONG first;
    ULONG *firstTd;
    int out, live;

    SUp("two controllers' inactive qTDs", USB_SPEED_HIGH, 64);
    FhRegRead = TwoRead;
    FhRegWrite = TwoWrite;
    e1 = E;
    memset(Win2, 0, sizeof(Win2));
    Cmd2 = Sts2 = Cf2 = 0;
    FhHostInit(&Host2);
    Host2.PciIntxReserved = RDCU_TRUE;
    Host2.Pci[0x04] = 0x06;
    memset(&id, 0, sizeof(id));
    id.Vendor = 0x8086;
    id.Device = 0x293A;
    id.Class = RDCU_PCI_CLASS_EHCI;
    out = Out(0);
    live = FhDmaLive;
    CHECK(RdcuCoreEhci.CtlCreate(&Host2, &id, &ctl2) == RDCU_OK && ctl2 != RDCU_NULL, "the second created");
    if (ctl2 == RDCU_NULL) {
        SDown();
        return;
    }
    hc2 = CTL_HC(ctl2);
    start2 = Start;
    start2.Windows[0].Base = Win2;
    start2.Windows[0].Length = sizeof(Win2);
    memset(&started2, 0, sizeof(started2));
    CHECK(RdcuCoreEhci.CtlStart(ctl2, &start2, &started2) == RDCU_OK && hc2->Running, "the second started");
    e2 = (EHC *)hc2->Priv;
    CHECK(e1->StopTd != NULL && e2->StopTd != NULL && e1->StopTd != e2->StopTd, "one each");
    CHECK(e2->StopTd != NULL && e2->StopTd[0] == LINK_T && e2->StopTd[1] == LINK_T && e2->StopTd[2] == 0,
          "inactive, its ends");
    CHECK(e1->StopTd != NULL && e1->StopTd[0] == LINK_T && e1->StopTd[1] == LINK_T && e1->StopTd[2] == 0,
          "the first's inactive, its ends");
    first = e1->StopTdPhys;
    firstTd = e1->StopTd;
    CHECK(RdcuCoreEhci.CtlStop(ctl2, RDCU_FALSE) == RDCU_TRUE, "the second stopped, its halt seen");
    RdcuCoreEhci.CtlClose(ctl2);
    RdcuCoreEhci.CtlRelease(ctl2);
    CHECK(!e2->Started && !hc2->DmaKept && Out(0) == out, "the second released, every block it took given back");
    RdcuCoreEhci.CtlDestroy(ctl2);
    CHECK(FhDmaLive == live, "with every page it took");
    CHECK(e1->StopTd == firstTd && e1->StopTd[2] == 0 && e1->StopTdPhys == first && e1->StopTd[0] == LINK_T &&
          e1->StopTd[1] == LINK_T, "the first's untouched");
    CHECK(SOpen() == USB_OK, "the first's pipe opened");
    SWhole(USB_SPEED_HIGH, 64, 0x100000, 64, 1);
    SDown();
}

int main(void)
{
    /* each line out at once, so that a run that ends early keeps its readings */
    setvbuf(stdout, NULL, _IONBF, 0);
    Lengthwise();
    EveryOffset();
    AsBefore();
    Links();
    Shorts(USB_SPEED_HIGH);
    Shorts(USB_SPEED_FULL);
    Failures(USB_SPEED_HIGH);
    Failures(USB_SPEED_FULL);
    Cancels(USB_SPEED_HIGH);
    Cancels(USB_SPEED_FULL);
    Exhausted();
    Shared();
    TwoStops();
    if (Fails == 0) {
        printf("test_ehci_ctsplit: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ehci_ctsplit: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
