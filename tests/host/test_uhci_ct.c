/*
 * test_uhci_ct.c - the UHCI core on the host contract (src/uhci/hcuhci.c
 * built with RDCU_ON_CONTRACT; design record 0056, step 6, section 9's row
 * of step 6 for UHCI), on the fake host of the contract, through its table
 * RdcuCoreUhci and the front (src/common/rdcufront.c) over the shared
 * layer's contract build (rdcuctl.c and the units it serves).
 *
 * As test_gone_uhci.c does, it includes the core's source, so that it can
 * read the core's own state, and counts the blocks the core gives back to
 * the DMA pool. Its register model is reached through the fake's port
 * hooks (FhIoIn, FhIoOut): USBCMD, USBSTS, USBINTR and the two root ports
 * as UHCI 1.1 defines them (sections 2.1.1 to 2.1.3 and 2.1.7): HCRESET
 * clears itself, Run/Stop clears HCHalted and its clearing sets it, unless
 * the model ignores the halt (HaltNever) or a number of the writes that
 * clear Run/Stop (Sticky, a read-modify-write racing with them); a port's
 * reset clears its enable, writing its enable sets it while connected, its
 * change bits are written one to clear; a dead controller reads all ones
 * and ignores writes. The schedule's controller is the model's too: at each
 * virtual millisecond of a wait (the fake's wait hook) it answers the
 * control transfers on the schedule from the queue heads' TDs, as a
 * controller writes them back, and leaves every other transfer in flight;
 * then the controller's deferred run is made.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#if !defined(_WIN32)
#define _XOPEN_SOURCE 600
#include <ucontext.h>
#endif
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"

static int TakeoverRefuse;
static unsigned TakeoverWrites;
static int TakeoverLogs, TakeoverContained;
static RDCU_STATUS TakeoverPciWrite(USB_HC *Hc, RDCU_U32 Off, RDCU_U32 Value, int Size);
#undef HsPciWrite
#define HsPciWrite(hc, off, val, size) TakeoverPciWrite((hc), (off), (val), (size))

static int ReleaseFreeKeptDone; /* kept end notices at the first private DMA free */
static void CountDmaFree(USB_HC *H, void *Ptr, ULONG Size);
static RDCU_TOKEN TLock(RDCU_HOST *Host);
static void TStall(RDCU_U32 Us);
#define HsDmaFree(hc, p, s)    CountDmaFree((hc), (p), (s))
#define RdcuSvcCtlLock(h)      TLock((h))
#undef OsStallUs
#define OsStallUs(us)          TStall((RDCU_U32)(us))

#include "../../src/uhci/hcuhci.c"

/* A word of a snapshot image (design record 0072) */
static RDCU_U32 SnapW(const unsigned char *b, RDCU_U32 off)
{
    return (RDCU_U32)b[off] | ((RDCU_U32)b[off + 1] << 8) | ((RDCU_U32)b[off + 2] << 16) |
           ((RDCU_U32)b[off + 3] << 24);
}

/* The body's head word i */
#define SNAPB(b, i) SnapW((b), RDCU_SNAP_HEADER_BYTES + 4UL * (i))

#undef HsPciWrite
/* Work context, no lock held. Refuse only LEGSUP, so the rest of start
   can use PCI normally. */
static RDCU_STATUS TakeoverPciWrite(USB_HC *Hc, RDCU_U32 Off, RDCU_U32 Value, int Size)
{
    if (Off == 0xC0 && TakeoverRefuse) {
        TakeoverWrites++;
        Hc->Host->PciWriteNext = RDCU_E_IO;
    }
    return HsPciWriteOn(Hc->Host, Off, Value, Size);
}

#undef HsDmaFree
#undef RdcuSvcCtlLock
#undef OsStallUs

static ULONG DmaFrees;          /* blocks the core gives back to the DMA pool */
static int FreeWatch;           /* FreeAt taken at the next free */
static int FreeAt;              /* Stalls100 at the first free FreeWatch saw */
static int Stalls100;

static void CountDmaFree(USB_HC *H, void *Ptr, ULONG Size)
{
    DmaFrees++;
    if (ReleaseFreeKeptDone < 0) {
        ReleaseFreeKeptDone = H->Host->KeptDoneCount;
    }
    if (FreeWatch) {
        FreeWatch = 0;
        FreeAt = Stalls100;
    }
    HsDmaFree(H, Ptr, Size);
}

/* ---- The second thread (as test_ehci_ct.c's) --------------------------- */

/* A fiber of the build host's own (a ucontext elsewhere): the host's halt,
   RdcuCtlHalt, which takes no lock and may run while another entry of the
   controller is held anywhere (rdcuhost.h), started inside a hold of the
   lock by the test's thread; it gives the processor back at each of its
   stalls, and the test's thread runs it to its end (Join) */
static void (*T2Fn)(void);
static int T2Alive;
static int OnT2;

#if defined(_WIN32)
void * __stdcall ConvertThreadToFiber(void *Param);
/* the stack's size a SIZE_T, as wide as a pointer */
void * __stdcall CreateFiber(size_t Stack, void (__stdcall *Start)(void *), void *Param);
void __stdcall SwitchToFiber(void *Fiber);
void __stdcall DeleteFiber(void *Fiber);

static void *MainFiber;
static void *T2Fiber;

static void __stdcall T2Entry(void *Param)
{
    (void)Param;
    T2Fn();
    T2Alive = 0;
    OnT2 = 0;
    SwitchToFiber(MainFiber);
}

static void ToT2(void)
{
    OnT2 = 1;
    SwitchToFiber(T2Fiber);
}

static void ToMain(void)
{
    OnT2 = 0;
    SwitchToFiber(MainFiber);
}

static void T2Make(void)
{
    if (MainFiber == NULL) {
        MainFiber = ConvertThreadToFiber(NULL);
    }
    T2Fiber = CreateFiber((size_t)262144UL, T2Entry, NULL);
}

static void T2Drop(void)
{
    if (T2Fiber != NULL) {
        DeleteFiber(T2Fiber);
        T2Fiber = NULL;
    }
}
#else
static ucontext_t MainCtx;
static ucontext_t T2Ctx;
static char T2Stack[262144];

static void T2Entry(void)
{
    T2Fn();
    T2Alive = 0;
    OnT2 = 0;
    swapcontext(&T2Ctx, &MainCtx);
}

static void ToT2(void)
{
    OnT2 = 1;
    swapcontext(&MainCtx, &T2Ctx);
}

static void ToMain(void)
{
    OnT2 = 0;
    swapcontext(&T2Ctx, &MainCtx);
}

static void T2Make(void)
{
    getcontext(&T2Ctx);
    T2Ctx.uc_stack.ss_sp = T2Stack;
    T2Ctx.uc_stack.ss_size = sizeof(T2Stack);
    T2Ctx.uc_link = NULL;
    makecontext(&T2Ctx, T2Entry, 0);
}

static void T2Drop(void)
{
}
#endif

/* the second thread started, running until its first switch */
static void Spawn(void (*Fn)(void))
{
    T2Drop();
    T2Fn = Fn;
    T2Alive = 1;
    T2Make();
    ToT2();
}

static int Fails;

/* the second thread run to its end; one that never ends is a failure */
static void Join(void)
{
    unsigned long n = 0;

    while (T2Alive) {
        if (++n > 1000000UL) {
            printf("FAIL: the second thread did not end\n");
            Fails++;
            T2Alive = 0;
            break;
        }
        ToT2();
    }
    T2Drop();
}

/* the core's stalls: on the second thread each gives the processor back */
static void TStall(RDCU_U32 Us)
{
    RdcuSvcStall(Us);
    if (OnT2) {
        ToMain();
    }
}

/* The image's list of cores, as a host's image defines it (rdcuhost.h) */
const RDCU_CORE *const RdcuCoreList[] = { &RdcuCoreUhci, RDCU_NULL };

static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The register model ------------------------------------------------ */

#define IO          0xC000UL
#define LOG_MAX     512

static struct Model {
    USHORT      Cmd, Sts, Intr, Frnum;
    int         FrameFreeze;
    ULONG       FrameAt;
    ULONG       Frbase;
    USHORT      Port[2];        /* CCS, CSC, PED, PEDC, PR */
    int         Halted;
    int         HaltNever;      /* the halt ignored */
    int         ResetStuck;     /* HCRESET remains set at hand-back */
    int         Sticky;         /* writes that clear Run/Stop ignored, then obeyed */
    int         HaltAfter;      /* HCHalted set only after this many reads of USBSTS after the clearing */
    int         Dead;
    int         Plugged;        /* port 1 */
    int         IoOps;          /* every access */
    int         StsReads;
    int         IntrMaskStuck, IntrReadSync, IntrReadMiss;
    int         FailIrqOn, FailUnwind, UnwindOff;
    unsigned    PciAtOn;
    int         CmdWrites;
    int         PortWrites;
    int         Hold;           /* control transfers left unanswered */
    int         CancelInReset;  /* the cancel word set while port 1 signals reset */
    int         CancelInEnable; /* ... once port 1 is enabled */
    int         EnableOnReset;  /* the port enabled as its reset ends */
    int         StsDeadOnce;    /* the first read of USBSTS after the step before the enable reads all ones */
    int         CancelAtWaitMs; /* the cancel word set at this virtual millisecond of the waits from now */
    RDCU_U32    CancelReason;
    int         WritesAtCancel; /* IoOps when the model set the cancel word */
    int         LogCount;
    USHORT      LogPort[LOG_MAX];
    USHORT      LogVal[LOG_MAX];
    int         LogSync[LOG_MAX];
    USHORT      LogLegsup[LOG_MAX];
    int         LogStep[LOG_MAX];   /* the host's steps seen by then */
} U;

static struct RdcuHost Host;
static USB_HC *Hc;
static RDCU_CTL *Ctl;
static int PollHseInterrupt, HseAcks;
static RDCU_BOOL PollHseClaimed;

static void PciSet(int off, USHORT v);
static USHORT PciWord(int off);

static void FrameTick(void)
{
    ULONG now = RdcuSvcClockMs();
    if (!U.FrameFreeze && (U.Cmd & CMD_RS) && !(U.Cmd & (CMD_EGSM | CMD_FGR)) && !U.Halted) {
        U.Frnum = (USHORT)((U.Frnum + now - U.FrameAt) & 0x7FF);
    }
    U.FrameAt = now;
}

/* Register model, any context, including interrupt exclusion. */
static RDCU_U32 MIn(RDCU_U32 port, int width)
{
    RDCU_U32 off = port - IO;

    FrameTick();
    U.IoOps++;
    if (U.Dead) {
        return width == 1 ? 0xFFUL : width == 2 ? 0xFFFFUL : 0xFFFFFFFFUL;
    }
    switch (off) {
    case UR_USBCMD:
        return U.Cmd;
    case UR_USBSTS:
        if (PollHseInterrupt && FhContext() == FH_CTX_DEFERRED && !FhIrqSyncDepth) {
            RDCU_U32 snapshot = U.Sts;

            PollHseInterrupt = 0;
            FhSetContext(FH_CTX_INTERRUPT);
            PollHseClaimed = RdcuCtlInterrupt(Ctl);
            FhSetContext(FH_CTX_DEFERRED);
            return snapshot;
        }
        U.StsReads++;
        if (U.StsDeadOnce && Host.StepCount >= 2) {
            U.StsDeadOnce = 0;
            if (U.FailIrqOn) {
                U.PciAtOn = Host.PciWrites;
                if (U.FailUnwind) {
                    Host.PciFail = RDCU_E_IO;
                }
            }
            return 0xFFFFUL;
        }
        if (U.PciAtOn && FhIrqSyncDepth) {
            U.UnwindOff++;
            if (U.FailUnwind == 1) {
                Host.PciFail = RDCU_OK;
            }
        }
        if (!U.Halted && !(U.Cmd & CMD_RS) && !U.HaltNever) {
            if (U.HaltAfter > 0) {
                U.HaltAfter--;
            } else {
                U.Halted = 1;
            }
        }
        return (USHORT)(U.Sts | (U.Halted ? STS_HALTED : 0));
    case UR_USBINTR:
        U.IntrReadSync += FhIrqSyncDepth && FhCtlHeld();
        if (U.IntrReadMiss && FhIrqSyncDepth && FhCtlHeld()) {
            U.IntrReadMiss--;
            return 0xFFFF;
        }
        return U.Intr;
    case UR_FRNUM:
        return U.Frnum;
    case UR_PORTSC(1):
    case UR_PORTSC(2):
        return (USHORT)(U.Port[(off - UR_PORTSC(1)) / 2] | 0x0080);
    case UR_FRBASE:
        return U.Frbase;
    default:
        return 0;
    }
}

/* Register model, any context, including interrupt exclusion. */
static void MOut(RDCU_U32 port, int width, RDCU_U32 value)
{
    RDCU_U32 off = port - IO;
    USHORT v = (USHORT)value;

    (void)width;
    FrameTick();
    U.IoOps++;
    if (U.LogCount < LOG_MAX) {
        U.LogPort[U.LogCount] = (USHORT)off;
        U.LogVal[U.LogCount] = v;
        U.LogStep[U.LogCount] = Host.StepCount;
        U.LogSync[U.LogCount] = FhIrqSyncDepth && FhCtlHeld();
        U.LogLegsup[U.LogCount] = PciWord(0xC0);
        U.LogCount++;
    }
    if (U.Dead) {
        return;
    }
    switch (off) {
    case UR_USBCMD:
        U.CmdWrites++;
        if (v & CMD_HCRESET) {
            U.Cmd = U.ResetStuck ? CMD_HCRESET : 0;
            U.Sts = 0;
            U.Intr = 0;
            U.Halted = 1;
            U.Port[0] &= (USHORT)~(PORT_PED | PORT_PR);
            U.Port[1] &= (USHORT)~(PORT_PED | PORT_PR);
            break;
        }
        if (!(v & CMD_RS) && (U.Cmd & CMD_RS) && U.Sticky > 0) {
            U.Sticky--;
            break;
        }
        U.Cmd = v;
        if (v & CMD_RS) {
            U.Halted = 0;
        }
        break;
    case UR_USBSTS:
        if (v & STS_HSE) {
            HseAcks++;
        }
        U.Sts = (USHORT)(U.Sts & ~(v & 0x1F));
        break;
    case UR_USBINTR:
        if (v != 0 || !U.IntrMaskStuck) {
            U.Intr = v;
        }
        break;
    case UR_FRNUM:
        U.Frnum = v;
        break;
    case UR_FRBASE:
        U.Frbase = value;
        break;
    case UR_PORTSC(1):
    case UR_PORTSC(2):
        {
            USHORT *p = &U.Port[(off - UR_PORTSC(1)) / 2];
            U.PortWrites++;
            *p = (USHORT)(*p & ~(v & PORT_RWC));
            if (v & PORT_PR) {
                *p = (USHORT)((*p | PORT_PR) & ~PORT_PED);
            } else if ((*p & PORT_PR) && U.EnableOnReset && (*p & PORT_CCS)) {
                /* a controller that enables the port as its reset ends */
                *p = (USHORT)((*p & ~PORT_PR) | PORT_PED | PORT_PEDC);
            } else {
                *p = (USHORT)(*p & ~PORT_PR);
                if ((v & PORT_PED) && (*p & PORT_CCS)) {
                    *p = (USHORT)(*p | PORT_PED);
                } else if (!(v & PORT_PED)) {
                    *p = (USHORT)(*p & ~PORT_PED);
                }
            }
        }
        break;
    default:
        break;
    }
}

/* how many writes of a port and value the log holds; the first one's place */
static int Logged(USHORT off, USHORT val, int *first)
{
    int i, n = 0;

    for (i = 0; i < U.LogCount; i++) {
        if (U.LogPort[i] == off && U.LogVal[i] == val) {
            if (n == 0 && first != NULL) {
                *first = i;
            }
            n++;
        }
    }
    return n;
}

/* ---- The schedule's controller: control transfers answered -------------- */

static const UCHAR DevDesc[18] = {
    18, 1, 0x10, 0x01, 0, 0, 0, 8, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 0, 1
};
static const UCHAR CfgDesc[25] = {
    9, 2, 25, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 1, 0xFF, 0, 0, 0,
    7, 5, 0x81, 2, 64, 0, 0
};

static UCHAR LargeConfig[65535];
static ULONG LargeReply;
static ULONG LargeBatches, LargePackets, LargeMoved, LargeSetups, LargeStatuses;
static ULONG LargeError;
static UQH *FailedConfigQh;
static int PauseBetweenBatches, LeaveBetweenBatches, WritebackSeen;
static UQH *PausedQh;

/* a TD's actual length field for n bytes (UHCI 1.1, section 3.2.2) */
static ULONG ActLen(ULONG n)
{
    return (n - 1) & 0x7FF;
}

static void Answer(UQH *q)
{
    USB_PIPE *p = q->Pipe;
    USB_XFER *x = p->Cur;
    const UCHAR *s;
    const UCHAR *data = NULL;
    ULONG n = 0, left, i;
    int configData = 0;

    if (x == NULL || q->Used == 0 || (q->Qh[1] & LINK_T)) {
        return;
    }
    s = x->Setup != NULL ? x->Setup : p->Dev->Page;
    if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_DEVICE) {
        data = DevDesc;
        n = sizeof(DevDesc);
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_CONFIG) {
        data = LargeReply == 0 ? CfgDesc : LargeConfig;
        n = LargeReply == 0 ? sizeof(CfgDesc) : LargeReply;
        configData = LargeReply != 0 && x->Length > 9;
    } else if (s[1] != USB_REQ_SET_ADDRESS && s[1] != USB_REQ_SET_CONFIGURATION) {
        q->Td[0][1] = (q->Td[0][1] & ~TD_ACTIVE) | TD_STALLED;
        return;
    }
    if (n > x->Length) {
        n = x->Length;
    }
    if (data != NULL && !configData) {
        memcpy(x->Buf, data, n);
    }
    left = n > x->Hc[2] ? n - x->Hc[2] : 0;
    for (i = 0; i < q->Used; i++) {
        ULONG ctl = q->Td[i][1];
        ULONG token = q->Td[i][2];
        ULONG give = q->TdLen[i];

        if (!(ctl & TD_ACTIVE) || (q->Qh[1] & ~0xFUL) != q->TdPhys[i]) {
            continue;
        }
        if (configData) {
            if (i == 0 && q->Used == q->StatusTd) {
                LargeBatches++;
            }
            if ((token & 0xFF) == PID_SETUP) {
                CHECK(!(token & (1UL << 19)), "SETUP uses DATA0");
                CHECK(q->Td[i][3] == x->SetupPhys, "SETUP buffer address");
                LargeSetups++;
                LargePackets = LargeMoved = 0;
            } else if (i == q->StatusTd) {
                CHECK(token & (1UL << 19), "STATUS uses DATA1");
                CHECK(q->Td[i][3] == 0, "STATUS has no buffer");
                LargeStatuses++;
            } else {
                CHECK(q->Td[i][3] == x->Phys + LargeMoved, "data TD points to the next packet");
                CHECK(((token >> 19) & 1) == (1 ^ (LargePackets & 1)),
                      "toggle follows packet number across batches");
                if (LargeError && x->Hc[2] != 0 && i == 1) {
                    /* A terminal error leaves the element on the failed TD
                       (UHCI 1.1, section 3.4.1.3). */
                    CHECK(q->Td[i + 1][1] & TD_ACTIVE, "another TD follows the failed packet");
                    CHECK(p->Dev->CtlBounce == x->Buf && p->Dev->CtlBounceLen == x->Length,
                          "the read still owns its DMA bounce");
                    /* C_ERR is exhausted on CRC/timeout and unchanged
                       on a STALL handshake (UHCI 1.1, section 3.2.2). */
                    if (LargeError & TD_CRCTO) {
                        ctl &= ~TD_CERR3;
                    }
                    q->Td[i][1] = (ctl & ~(TD_ACTIVE | 0x7FF)) | LargeError | ActLen(0);
                    U.Sts |= STS_ERR;
                    LargeError = 0;
                    FailedConfigQh = q;
                    return;
                }
                LargePackets++;
            }
        }
        if ((token & 0xFF) == PID_IN && i != q->StatusTd) {
            give = left < give ? left : give;
            left -= give;
            if (configData) {
                ULONG offset = q->Td[i][3] - x->Phys;
                if (offset <= n && give <= n - offset) {
                    memcpy((UCHAR *)x->Buf + offset, data + LargeMoved, give);
                }
                LargeMoved += give;
            }
        }
        q->Td[i][1] = (ctl & ~(TD_ACTIVE | 0x7FF)) | ActLen(give);
        if (give < q->TdLen[i] && (ctl & TD_SPD)) {
            return;
        }
        if (PauseBetweenBatches && x->Length > USB_DEV_DATA_MAX &&
            i + 1 == q->Used && q->Used == q->StatusTd) {
            PausedQh = q;
            return; /* hold the element writeback at the last completed TD */
        }
        q->Qh[1] = q->Td[i][0];
    }
}

static void Serve(void)
{
    UHC *u = UHCP(Hc);
    UQH *q;

    if (u == NULL || U.Hold || !(U.Cmd & CMD_RS) || U.Halted) {
        return;
    }
    for (q = u->Skel[1].Next; q != NULL; q = q->Next) {
        Answer(q);
    }
}

/* The runner: at each virtual millisecond of a wait, the model's own
   events, then the schedule served, then the deferred run */
static void Hook(RDCU_HOST *h, void *c)
{
    (void)c;
    if (h->Cancel == RDCU_CANCEL_NONE &&
        ((U.CancelInReset && (U.Port[0] & PORT_PR)) || (U.CancelInEnable && (U.Port[0] & PORT_PED)))) {
        h->Cancel = U.CancelReason;
        U.WritesAtCancel = U.PortWrites;
    }
    if (U.CancelAtWaitMs > 0 && --U.CancelAtWaitMs == 0) {
        h->Cancel = U.CancelReason;
    }
    if (PausedQh != NULL && PausedQh->Cancelling && !WritebackSeen) {
        CHECK(!PausedQh->Linked && PausedQh->Qh[1] == LINK_T,
              "DMA retirement wait runs with the cancelled queue off schedule");
        PausedQh->Qh[1] = PausedQh->TdPhys[0]; /* late writeback over terminate */
        WritebackSeen = 1;
    }
    Serve();
    if (PausedQh != NULL && LeaveBetweenBatches) {
        h->Cancel = RDCU_CANCEL_STOPPING;
    }
    if (UHCP(Hc) != NULL) {
        UsbCtlDeferred(Hc);
    }
    if (FailedConfigQh != NULL) {
        /* Observe the completion before UsbControl resets EP0. */
        CHECK(FailedConfigQh->Linked && FailedConfigQh->Qh[1] == LINK_T &&
              FailedConfigQh->Pipe->Cur == NULL && FailedConfigQh->Pipe->Tail == NULL,
              "poll detaches the TD chain and leaves the idle QH scheduled");
        FailedConfigQh = NULL;
    }
}

/* the stalls of 100 us counted (Stalls100), from where a case sets it to 0;
   while WaitQ is set, each such stall also reads that queue head, which the
   wait guards, still the controller's as it was (WaitUsed TDs, the first
   active), counting each stall that finds it taken back (WaitTaken) */
static UQH *WaitQ;
static ULONG WaitUsed;
static int WaitTaken;

static void StallSeen(RDCU_U32 us, void *c)
{
    (void)c;
    if (us == 100) {
        Stalls100++;
        if (WaitQ != NULL && (WaitQ->Used != WaitUsed || !(WaitQ->Td[0][1] & TD_ACTIVE))) {
            WaitTaken++;
        }
    }
}

/* ---- Set-up ------------------------------------------------------------ */

static RDCU_SETTING Settings[RDCU_SET_COUNT];
static RDCU_START Start;
static RDCU_STARTED Started;

static void FillStart(RDCU_U32 irq)
{
    RDCU_U32 i;

    memset(&Start, 0, sizeof(Start));
    memset(Settings, 0, sizeof(Settings));
    for (i = 0; i < RDCU_SET_COUNT; i++) {
        Settings[i].Id = i;
        Settings[i].State = RDCU_SET_FOUND;
    }
    Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = 5000;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = 3;
    Settings[RDCU_SET_USB3_HUBS].Value = 1;
    Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0xFFFFFFFFUL;
    Settings[RDCU_SET_MAX_PCI_BUS].Value = 255;
    Start.Version = RDCU_CONTRACT_VERSION;
    Start.Size = sizeof(RDCU_START);
    Start.Id.Vendor = 0x8086;
    Start.Id.Device = 0x7112;
    Start.Id.Class = RDCU_PCI_CLASS_UHCI;
    Start.Windows[0].Kind = RDCU_WINDOW_IO;
    Start.Windows[0].Port = IO;
    Start.Windows[0].Length = 32;
    Start.Settings = Settings;
    Start.SettingCount = RDCU_SET_COUNT;
    Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    Start.IrqMode = irq;
    Start.PciCommand = 0x0005;
    Start.PciCommandValid = RDCU_TRUE;
}

static void NoViolation(void)
{
    int svc = 0, why = 0;

    if (FhViolationAt(0, &svc, &why)) {
        printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
    }
    CHECK(FhViolations() == 0, "no call the contract forbids");
}

static USHORT PciWord(int off)
{
    return (USHORT)(Host.Pci[off] | (Host.Pci[off + 1] << 8));
}

static void PciSet(int off, USHORT v)
{
    Host.Pci[off] = (RDCU_U8)v;
    Host.Pci[off + 1] = (RDCU_U8)(v >> 8);
}

/* A fresh fake and model, the controller created through the front;
   work context */
static void Fresh(const char *name)
{
    RDCU_PCI_ID id;
    RDCU_STATUS r;

    Case = name;
    FhReset();
    memset(&U, 0, sizeof(U));
    U.Halted = 1;
    FhHostInit(&Host);
    Host.PciIntxReserved = RDCU_TRUE;
    Host.WaitHook = Hook;
    FhIoIn = MIn;
    FhIoOut = MOut;
    FhStallHook = StallSeen;
    PciSet(4, 0x0005);              /* I/O decode and bus mastering, as the firmware left them */
    PciSet(0xC0, 0x2010);           /* LEGSUP: the firmware's trap enable and USBPIRQDEN */
    FillStart(RDCU_IRQ_NONE);
    FhSetContext(FH_CTX_WORK);
    memset(&id, 0, sizeof(id));
    id.Vendor = 0x8086;
    id.Device = 0x7112;
    id.Class = RDCU_PCI_CLASS_UHCI;
    Ctl = RDCU_NULL;
    Hc = NULL;
    r = RdcuCtlCreate(&Host, &id, &Ctl);
    CHECK(r == RDCU_OK && Ctl != RDCU_NULL, "created through the front");
    Hc = (USB_HC *)(void *)Ctl;
    DmaFrees = 0;
}

static RDCU_STATUS DoStart(void)
{
    FhSetContext(FH_CTX_WORK);
    memset(&Started, 0, sizeof(Started));
    return RdcuCtlStart(Ctl, &Start, &Started);
}

static RDCU_BOOL DoStop(RDCU_BOOL gone)
{
    FhSetContext(FH_CTX_WORK);
    Host.Cancel = gone ? RDCU_CANCEL_GONE : RDCU_CANCEL_STOPPING;
    return RdcuCtlStop(Ctl, gone);
}

/* close and release; the cancel word cleared, as before a next start */
static void CloseRelease(void)
{
    FhSetContext(FH_CTX_WORK);
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    Host.Cancel = RDCU_CANCEL_NONE;
}

static void Finish(void)
{
    CloseRelease();
    RdcuCtlDestroy(Ctl);
}

static USB_DEV *Attach(void)
{
    RDCU_U32 nb = 0;

    U.Plugged = 1;
    U.Port[0] = PORT_CCS | PORT_CSC;
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlWork(Ctl, &nb) == RDCU_WORK_IDLE, "the work entry's pass idle");
    return Hc->RootDev[1];
}

static int Calls;
static LONG LastStatus;

static void Done(USB_XFER *x)
{
    Calls++;
    LastStatus = x->Status;
}

static USB_PIPE PipeB, PipeI, PipeS;
static USB_XFER XB, XI, XS, XE;
static USB_ISO_PACKET Pk[4];
static UCHAR Buf[256];
static const UCHAR EpBulk[7] = { 7, 5, 0x82, 2, 64, 0, 0 };
static const UCHAR EpInt[7] = { 7, 5, 0x83, 3, 8, 0, 8 };
static const UCHAR EpIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };

static void Xfer(USB_XFER *x, USB_PIPE *p, ULONG phys, ULONG len)
{
    memset(x, 0, sizeof(*x));
    x->Pipe = p;
    x->Buf = Buf;
    x->Phys = phys;
    x->Length = len;
    x->DirIn = 1;
    x->Complete = Done;
}

/* A bulk, an interrupt and an isochronous pipe, a transfer queued on each
   and given to the core, none answered; a second bulk transfer ended
   before (XE) */
static void ThreeQueued(USB_DEV *d)
{
    int i;
    UQH *qb;

    CHECK(UsbOpenPipe(d, &PipeB, EpBulk) == USB_OK, "bulk pipe opened");
    CHECK(UsbOpenPipe(d, &PipeI, EpInt) == USB_OK, "interrupt pipe opened");
    CHECK(UsbOpenPipe(d, &PipeS, EpIso) == USB_OK, "isochronous pipe opened");
    Xfer(&XE, &PipeB, 0x9000, 64);
    CHECK(UsbSubmit(&XE) == USB_OK, "a first bulk transfer submitted");
    qb = (UQH *)PipeB.HcPriv;
    /* the model's controller ends it: 64 bytes in its one TD */
    if (qb != NULL) {
        qb->Td[0][1] = (qb->Td[0][1] & ~(TD_ACTIVE | 0x7FF)) | ActLen(64);
    }
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(FH_CTX_WORK);
    CHECK(XE.Busy == 0 && XE.Status == USB_OK && XE.Actual == 64, "the first one ended before the stop");
    Xfer(&XB, &PipeB, 0x9000, 64);
    Xfer(&XI, &PipeI, 0x9100, 8);
    Xfer(&XS, &PipeS, 0x9200, 4 * 64);
    for (i = 0; i < 4; i++) {
        Pk[i].Offset = (ULONG)i * 64;
        Pk[i].Length = 64;
    }
    XS.Iso = Pk;
    XS.IsoCount = 4;
    CHECK(UsbSubmit(&XB) == USB_OK && UsbSubmit(&XI) == USB_OK && UsbSubmit(&XS) == USB_OK,
          "three transfers submitted");
    Calls = 0;
}

static void ClosePipes(void)
{
    FhSetContext(FH_CTX_WORK);
    UsbClosePipe(&PipeB);
    UsbClosePipe(&PipeI);
    UsbClosePipe(&PipeS);
}

/* every frame list slot of the isochronous ring's frames back on its tree
   leaf: nothing of the ring left on the schedule */
static int IsoOff(UHC *u)
{
    ULONG i;

    for (i = 0; i < 1024; i++) {
        if (u->IsoFirst[i] != NULL || u->Frames[i] != (u->TreePhys[UsbSchedLeaf(i)] | LINK_QH)) {
            return 0;
        }
    }
    return 1;
}

/* ---- The one-transfer cancel (record 0065, question 1358, on the core's
   register model): several bulk transfers queued on one pipe, the middle
   one ended alone, the others completing normally and in order ---------- */

static const UCHAR EpBulkIn[7] = { 7, 5, 0x81, 2, 64, 0, 0 };

#define CO_MAX 4

static USB_XFER Cox[CO_MAX];
static int CoDone[CO_MAX];
static LONG CoStatus[CO_MAX];
static RDCU_XFER CoReq[CO_MAX];
static UCHAR CoBuf[CO_MAX][64];
static int CoOrder[CO_MAX];
static int CoOrderN;
static int CoCancelFrom;        /* the transfer whose callback cancels CoCancelOf */
static int CoCancelOf;
static RDCU_BOOL CoCancelAnswer;

static void CoComplete(USB_XFER *X)
{
    int i = (int)(X - Cox);

    CoDone[i]++;
    CoStatus[i] = X->Status;
    CoOrder[i] = ++CoOrderN;
    if (i == CoCancelFrom) {
        CoCancelFrom = -1;
        CoCancelAnswer = UsbDlXferCancelOne((RDCU_PIPE *)(void *)X->Pipe, &CoReq[CoCancelOf]);
    }
}

static int CoSubmit(int I, USB_PIPE *P)
{
    memset(&CoReq[I], 0, sizeof(CoReq[I]));
    CoReq[I].Pipe = (RDCU_PIPE *)(void *)P;
    CoReq[I].Buffer = CoBuf[I];
    CoReq[I].Length = 64;
    CoReq[I].Direction = P->DirIn ? RDCU_DIR_IN : RDCU_DIR_OUT;
    CoDone[I] = 0;
    CoStatus[I] = 0;
    CoOrder[I] = 0;
    memset(&Cox[I], 0, sizeof(Cox[I]));
    Cox[I].Pipe = P;
    Cox[I].Buf = CoBuf[I];
    Cox[I].Phys = 0x00120000UL + (ULONG)I * 0x1000UL;
    Cox[I].Length = 64;
    Cox[I].DirIn = P->DirIn;
    Cox[I].Complete = CoComplete;
    Cox[I].Req = &CoReq[I];
    return UsbSubmit(&Cox[I]);
}

/* one deferred run, as the host's tick */
static void CoDeferred(void)
{
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(FH_CTX_WORK);
}

/* the transfer the core has, retired by the model as the controller would
   write it: its one TD done with the whole 64 bytes, then a deferred run */
static void CoRetire(UQH *qb)
{
    if (qb != NULL && qb->Used != 0) {
        qb->Td[0][1] = (qb->Td[0][1] & ~(TD_ACTIVE | 0x7FF)) | ActLen(64);
    }
    CoDeferred();
}

/* ---- Cases ------------------------------------------------------------- */

static void TestCreate(void)
{
    UHC *u;

    Fresh("create through the front, destroy");
    CHECK(FhMemLive == 5, "five blocks of plain memory: the controller, its slots, its pool's tables, UHC, IsoFirst");
    CHECK(FhDmaLive == 0, "no DMA memory at the create");
    CHECK(U.IoOps == 0, "no register read or written");
    CHECK(RDCU_CTL_CORE(Ctl) == &RdcuCoreUhci, "the head names UHCI's table");
    CHECK(Hc->Ops == &UhciOps && Hc->Type == HC_UHCI && Hc->VendorId == 0x8086, "the shared state set");
    u = (UHC *)Hc->Priv;
    CHECK(u != NULL && u->Hc == Hc && !u->Started && u->IsoFirst != NULL, "UHC made, not started");
    CHECK(UHCP(Hc) == NULL, "UHCP reads it as no state until a start");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_BUSY, "UHCI NONE before start is busy");
    CHECK(U.IoOps == 0 && Host.PciReads == 0 && Host.PciWrites == 0 &&
          Host.IrqSyncCalls == 0, "UHCI NONE before start makes no register, PCI or IRQ sync access");
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "the destroy frees all five");
    NoViolation();

    Case = "create without memory";
    {
        RDCU_PCI_ID id;
        int n;
        memset(&id, 0, sizeof(id));
        id.Class = RDCU_PCI_CLASS_UHCI;
        for (n = 1; n <= 5; n++) {
            FhReset();
            FhSetContext(FH_CTX_WORK);
            FhMemFailAt = n;
            Ctl = (RDCU_CTL *)(void *)&U;
            CHECK(RdcuCtlCreate(&Host, &id, &Ctl) == RDCU_E_NOMEM && Ctl == RDCU_NULL, "refused, no handle");
            CHECK(FhMemLive == 0, "nothing left");
        }
        FhMemFailAt = 0;
    }
    NoViolation();
}

static void TestStart(void)
{
    UHC *u;
    int at = -1, rs = -1;
    int ops;

    Fresh("the start's steps");
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(Host.Sleeps == 3, "three sleeps in the start (each case of TestStartSleep names one)");
    u = UHCP(Hc);
    CHECK(u != NULL && u->Started, "the started word set");
    CHECK(Hc->IoBase == IO && u->Io == IO, "the I/O window latched from Windows[0]");
    CHECK(Started.DeferredPeriodMs == 10 && Started.WorkPeriodMs == 100, "the periods stated");
    CHECK(Host.StepCount == 2 && Host.StepSeen[0] == RDCU_STEP_BEFORE_RESET &&
          Host.StepSeen[1] == RDCU_STEP_BEFORE_ENABLE, "the two steps, in order");
    CHECK(Logged(UR_USBCMD, CMD_GRESET, &at) == 1 && at >= 0 && U.LogStep[at] == 1,
          "the global reset after the step before the reset");
    {
        int i, early = 0;
        for (i = 0; i < U.LogCount; i++) {
            if (U.LogPort[i] == UR_USBCMD && U.LogVal[i] == 0 && U.LogStep[i] == 0) {
                early++;
            }
        }
        CHECK(early >= 1, "the firmware's schedule halted before that step");
    }
    CHECK(Logged(UR_USBCMD, CMD_RS | CMD_CF | CMD_MAXP, &rs) == 1 && U.LogStep[rs] == 1,
          "Run/Stop set before the step before the enable");
    CHECK(U.Intr == 0, "the start enables no interrupt");
    CHECK((PciWord(4) & 0x0004) != 0, "bus mastering on after the reset");
    CHECK(PciWord(0xC0) == 0x8F00, "LEGSUP: SMI and traps off");
    CHECK(Hc->Bios.Owed && Hc->Bios.Acquired && Hc->Bios.Legsup == 0x2010, "the firmware's use noted");
    CHECK(!u->IrqBuilt, "polled: no TD carries IOC");
    CHECK(Hc->Running && Hc->NumPorts == 2, "running, two ports");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every page back");
    NoViolation();

    Fresh("the start with a line");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(UHCP(Hc)->IrqBuilt, "RDCU_START.IrqMode decides the IOC bits");
    CHECK(U.Intr == 0x000F && UHCP(Hc)->UseIrq && Hc->Irq.Live && PciWord(0xC0) == 0x2000,
          "the line's delivery made live by the start: USBINTR and USBPIRQDEN on");
    at = -1;
    CHECK(Logged(UR_USBINTR, 0x000F, &at) == 1 && at >= 0 && U.LogStep[at] == 2,
          "USBINTR enabled after the step before the enable");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_MESSAGE) == RDCU_E_PARAM, "another mode refused");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "back to polled");
    CHECK(U.Intr == 0 && !UHCP(Hc)->UseIrq && PciWord(0xC0) == 0x8F00, "USBINTR and USBPIRQDEN off");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK, "the line's delivery made live again");
    CHECK(U.Intr == 0x000F && UHCP(Hc)->UseIrq && PciWord(0xC0) == 0x2000, "USBINTR and USBPIRQDEN on");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    NoViolation();

    Fresh("a start whose interrupt switch fails");
    FillStart(RDCU_IRQ_LINE);
    U.StsDeadOnce = 1;
    CHECK(DoStart() == RDCU_E_IO, "the switch's answer");
    CHECK(Host.StepCount == 2 && U.Intr == 0 && !Hc->Irq.Live, "both steps, nothing enabled");
    CHECK(!Hc->Running && !(U.Cmd & CMD_RS) && U.Halted, "the controller stopped");
    CHECK((PciWord(4) & 0x0004) == 0, "bus mastering off");
    CHECK(Hc->DmaKept == 0 && Host.DmaKept == 0, "the halt proven, nothing kept");
    CloseRelease();
    CHECK(FhDmaLive == 0, "the release gave the start's memory back");
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "the destroy gave the rest back");
    NoViolation();

    Fresh("a start refused before its bring-up");
    Start.Size = sizeof(RDCU_START) - 4;
    ops = U.IoOps;
    CHECK(DoStart() == RDCU_E_PARAM, "a short structure: RDCU_E_PARAM");
    CHECK(U.IoOps == ops && Host.StepCount == 0 && PciWord(4) == 0x0005, "nothing touched");
    Start.Size = sizeof(RDCU_START);
    CHECK(DoStart() == RDCU_OK, "started");
    ops = U.IoOps;
    CHECK(DoStart() == RDCU_E_BUSY, "a second start: RDCU_E_BUSY");
    CHECK(U.IoOps == ops && Host.StepCount == 2, "nothing touched");
    CHECK(Hc->Running && UHCP(Hc) != NULL && (U.Cmd & CMD_RS) && !U.Halted, "still running");
    CHECK((PciWord(4) & 0x0004) != 0, "bus mastering still on");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    NoViolation();
}

static void TestStepFails(void)
{
    UHC *u;

    Fresh("the step before the reset fails");
    Host.StepAnswer[RDCU_STEP_BEFORE_RESET] = RDCU_E_BUSY;
    CHECK(DoStart() == RDCU_E_BUSY, "the host's status answered");
    CHECK(Logged(UR_USBCMD, CMD_GRESET, NULL) == 0 && Logged(UR_USBCMD, CMD_HCRESET, NULL) == 0,
          "no reset written");
    CHECK((PciWord(4) & 0x0004) == 0, "bus mastering left off");
    CHECK(!Hc->Running && Hc->DmaKept == 0 && U.Halted, "stopped, halted, nothing kept");
    u = UHCP(Hc);
    CHECK(u != NULL, "the start's state stays until the release");
    CloseRelease();
    CHECK(UHCP(Hc) == NULL && FhDmaLive == 0, "released: every page back");
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "destroyed");
    NoViolation();

    Fresh("the step before the enable fails");
    Host.StepAnswer[RDCU_STEP_BEFORE_ENABLE] = RDCU_E_FAILED;
    CHECK(DoStart() == RDCU_E_FAILED, "the host's status answered");
    CHECK(Host.StepCount == 2, "both steps asked, then no more");
    CHECK(Logged(UR_USBCMD, CMD_RS | CMD_CF | CMD_MAXP, NULL) == 1, "the controller had run");
    CHECK(!(U.Cmd & CMD_RS) && U.Halted && !Hc->Running, "halted by the failed start's stop");
    CHECK((PciWord(4) & 0x0004) == 0, "bus mastering off again");
    CHECK(Hc->DmaKept == 0 && Host.DmaKept == 0, "the halt proven, nothing kept");
    CloseRelease();
    CHECK(FhDmaLive == 0, "every page back at the release");
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "destroyed");
    NoViolation();
}

static void TestStartCancelled(RDCU_U32 reason, RDCU_STATUS answer)
{
    Fresh(reason == RDCU_CANCEL_GONE ? "a failed start, gone" : "a failed start, stopping");
    Host.Cancel = reason;
    CHECK(DoStart() == answer, "abandoned at its first sleep, the cancel word's answer");
    CHECK(Logged(UR_USBCMD, CMD_GRESET, NULL) == 0, "no reset written after the sleep");
    CHECK(Host.StepCount == 0, "no step asked");
    CHECK(PciWord(4) == 0x0005, "the Command register not written by the start");
    CHECK(!Hc->Running && Hc->DmaKept == 0, "stopped, the halt proven");
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "nothing left");
    NoViolation();

    Fresh("a failed start, dead");
    U.Dead = 1;
    CHECK(DoStart() != RDCU_OK, "refused");
    CHECK(Hc->DmaKept == 1 && Host.DmaKept == 1, "its halt unreadable: memory kept, told once");
    CloseRelease();
    CHECK(DoStart() == RDCU_E_FAILED, "never started again");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

static void TestEnumerate(void)
{
    USB_DEV *d;

    Fresh("a device enumerated through the schedule's model");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready && d->Address == 1, "enumerated, address 1");
    CHECK(d != NULL && d->Speed == USB_SPEED_FULL, "full speed");
    CHECK(U.Port[0] & PORT_PED, "its port enabled");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    CHECK(Hc->RootDev[1] == NULL, "detached");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every page back");
    NoViolation();
}

static void TestResetCancelled(int inEnable, RDCU_U32 reason, int answer)
{
    UCHAR speed = 0;
    int r;

    Fresh(inEnable == 2 ? "the port's settle after a reset that enabled it, cancelled"
          : inEnable ? "the port's settle after its enable was written, cancelled"
          : (reason == RDCU_CANCEL_GONE ? "the port's reset cancelled, gone" : "the port's reset cancelled"));
    CHECK(DoStart() == RDCU_OK, "started");
    U.Plugged = 1;
    U.Port[0] = PORT_CCS | PORT_CSC;
    U.CancelInReset = !inEnable;
    U.CancelInEnable = inEnable != 0;
    U.EnableOnReset = inEnable == 2;
    U.CancelReason = reason;
    FhSetContext(FH_CTX_WORK);
    r = UhciPortReset(Hc, 1, &speed);
    CHECK(r == answer, "abandoned with the cancel word's answer");
    CHECK(Host.Cancel == reason, "the cancel word was set inside the reset");
    CHECK(U.PortWrites == U.WritesAtCancel, "nothing written to the port after the word");
    if (!inEnable) {
        CHECK((U.Port[0] & PORT_PR) != 0, "the port left in reset signalling, for the stop's halt");
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    NoViolation();
}

/* The pending words: the handler's two causes, each its own word */
static volatile RDCU_U32 *Xchgd[8];
static int XchgCount;
static int HandlerAt;           /* the handler run at the poll's first exchange */

static void XchgSeen(volatile RDCU_U32 *p, RDCU_U32 value, void *c)
{
    (void)c;
    if (value == 0 && XchgCount < 8) {
        Xchgd[XchgCount++] = p;
    }
    if (HandlerAt && value == 0 && p == &UHCP(Hc)->FatalHse) {
        int ctx = FhContext();
        HandlerAt = 0;
        U.Sts = (USHORT)(U.Sts | STS_HCPE);
        FhSetContext(FH_CTX_INTERRUPT);
        (void)RdcuCtlInterrupt(Ctl);
        FhSetContext(ctx);
    }
}

static void TestPending(USHORT cause, const char *name, const char *text, const char *not)
{
    UHC *u;
    RDCU_BOOL ours;

    Fresh(name);
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK, "interrupts live");
    u = UHCP(Hc);
    U.Sts = (USHORT)(U.Sts | cause);
    FhSetContext(FH_CTX_INTERRUPT);
    ours = RdcuCtlInterrupt(Ctl);
    CHECK(ours == RDCU_TRUE && Host.Kicks >= 1, "claimed, the deferred run kicked");
    CHECK(u->FatalHse == ((cause & STS_HSE) ? 1UL : 0UL) && u->FatalHcpe == ((cause & STS_HCPE) ? 1UL : 0UL),
          "each cause in its own word");
    CHECK((U.Sts & (STS_HSE | STS_HCPE)) == 0, "acknowledged by the handler");
    XchgCount = 0;
    FhXchgHook = XchgSeen;
    HandlerAt = (cause == STS_HSE);
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhXchgHook = (FH_XCHG_HOOK)0;
    CHECK(XchgCount >= 2 && Xchgd[0] == &u->FatalHse && Xchgd[1] == &u->FatalHcpe,
          "the poll takes each word by an exchange");
    CHECK(u->FatalHse == 0 && u->FatalHcpe == 0, "both words taken");
    CHECK(Hc->Failed == 1 && Host.Failed == 1 && Host.FailReason == USB_FAIL_FATAL, "failed, told once");
    CHECK(strstr(FhLogLast, text) != NULL, "the causes logged");
    CHECK(not == NULL || strstr(FhLogLast, not) == NULL, "no other cause logged");
    CHECK(!(U.Cmd & CMD_RS) && U.Halted && Hc->DmaKept == 0, "halted by the failure, nothing kept");
    FhSetContext(FH_CTX_WORK);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    NoViolation();
}

static void TestStopProven(void)
{
    USB_DEV *d;
    UHC *u;
    UQH *qb, *qi;
    UISO *iso;
    ULONG frees;

    Fresh("the stop, the halt proven");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    ThreeQueued(d);
    u = UHCP(Hc);
    qb = (UQH *)PipeB.HcPriv;
    qi = (UQH *)PipeI.HcPriv;
    iso = (UISO *)PipeS.HcPriv;
    CHECK(qb != NULL && qi != NULL && iso != NULL, "the core's state of each pipe");
    if (qb == NULL || qi == NULL || iso == NULL) {
        Finish();
        return;
    }
    CHECK(qb->Used == 1 && (qb->Td[0][1] & TD_ACTIVE) && qb->Qh[1] == qb->TdPhys[0], "bulk TD the controller's");
    CHECK(iso->Used == 4 && !IsoOff(u), "four isochronous TDs on the frame list");
    U.Sticky = 1;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "the halt proven, Run/Stop written clear again");
    CHECK(U.Sticky == 0 && !(U.Cmd & CMD_RS) && U.Halted, "halted");
    CHECK(Host.StepCount == 3 && Host.StepSeen[2] == RDCU_STEP_HALTED, "the host's step at the halt");
    CHECK(qb->Qh[1] == LINK_T && !(qb->Td[0][1] & TD_ACTIVE) && qb->Used == 0, "bulk queue taken back");
    CHECK(qi->Qh[1] == LINK_T && !(qi->Td[0][1] & TD_ACTIVE) && qi->Used == 0, "interrupt queue taken back");
    CHECK(iso->Used == 0 && IsoOff(u), "the isochronous TDs off the frame list");
    CHECK(XB.Busy == 0 && XB.Status == USB_ERR_ABORTED && XI.Busy == 0 && XI.Status == USB_ERR_ABORTED &&
          XS.Busy == 0 && XS.Status == USB_ERR_ABORTED, "all three ended as aborted");
    CHECK(XE.Status == USB_OK, "the one ended before keeps its status");
    CHECK(Hc->RootDev[1] == NULL && !d->InUse, "detached");
    CHECK(Hc->DmaKept == 0 && Host.DmaKept == 0, "nothing kept");
    frees = DmaFrees;
    ClosePipes();
    CHECK(DmaFrees > frees && PipeB.HcPriv == NULL && PipeS.HcPriv == NULL, "the client's closes free the core's state");
    Finish();
    CHECK(Calls == 3, "the three called back");
    CHECK(FhDmaLive == 0 && FhMemLive == 0, "every page and block back");
    NoViolation();
}

static void TestStopUnproven(void)
{
    USB_DEV *d;
    UHC *u;
    UQH *qb, *qi;
    UISO *iso;
    ULONG frees;
    int mem, dma, sts;

    Fresh("the stop, the halt not proven");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    ThreeQueued(d);
    u = UHCP(Hc);
    qb = (UQH *)PipeB.HcPriv;
    qi = (UQH *)PipeI.HcPriv;
    iso = (UISO *)PipeS.HcPriv;
    U.HaltNever = 1;
    sts = U.StsReads;
    Stalls100 = 0;
    frees = DmaFrees;
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE, "not proven");
    CHECK(U.StsReads - sts == 502 && Stalls100 == 500,
          "one quiesce read, then 500 stalls with a halt read before and after each");
    CHECK(Hc->DmaKept == 1 && Host.DmaKept == 1, "the memory kept, told once");
    CHECK(PipeB.HcPriv == NULL && PipeI.HcPriv == NULL && PipeS.HcPriv == NULL, "no pipe names the core's state");
    CHECK(u->Skel[2].Next == qb && qi->Linked && iso != NULL && u->IsoList == iso, "the queue heads and ring kept on the schedule");
    CHECK((qb->Td[0][1] & TD_ACTIVE) && iso->Used == 4, "nothing of the controller's taken back");
    CHECK(XB.Busy == 0 && XB.Status == USB_ERR_ABORTED && XS.Busy == 0 && XS.Status == USB_ERR_ABORTED,
          "on contiguous buffers: ended as aborted");
    CHECK(DmaFrees == frees, "the detach freed nothing of the core's");
    CHECK(!d->InUse && Hc->RootDev[1] == NULL, "the device detached all the same");
    ClosePipes();
    CHECK(DmaFrees == frees, "nor the client's closes");
    mem = FhMemLive;
    dma = FhDmaLive;
    CloseRelease();
    CHECK(FhDmaLive == dma && DmaFrees == frees, "the release gives nothing back");
    CHECK(Host.DmaKept == 1, "told once still");
    CHECK(DoStart() == RDCU_E_FAILED, "never started again");
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == mem, "the destroy frees nothing of it");
    NoViolation();
}

static void TestStopLate(void)
{
    Fresh("the stop, the halt seen late");
    CHECK(DoStart() == RDCU_OK, "started");
    U.HaltAfter = 300;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "proven within the bound");
    CHECK(Hc->DmaKept == 0, "nothing kept");
    Finish();
    CHECK(FhDmaLive == 0, "every page back");
    NoViolation();

    Fresh("the stop, the halt seen at the last read the bound allows");
    CHECK(DoStart() == RDCU_OK, "started");
    U.HaltAfter = 500;
    Stalls100 = 0;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "proven at the read after the 500th stall");
    CHECK(Stalls100 == 500 && Hc->DmaKept == 0, "500 stalls, nothing kept");
    Finish();
    NoViolation();

    Fresh("the stop, the halt seen one read too late");
    CHECK(DoStart() == RDCU_OK, "started");
    U.HaltAfter = 501;
    Stalls100 = 0;
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE, "not proven");
    CHECK(Stalls100 == 500 && Hc->DmaKept == 1, "no stall past the bound, the memory kept");
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("the stop, dead");
    CHECK(DoStart() == RDCU_OK, "started");
    U.Dead = 1;
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE, "all ones: not proven");
    CHECK(Hc->DmaKept == 1 && Host.DmaKept == 1, "kept, told");
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

static void TestStopGone(void)
{
    int ops;

    Fresh("the stop, gone");
    CHECK(DoStart() == RDCU_OK, "started");
    ops = U.IoOps;
    Host.BusMasterAnswer = RDCU_OK;
    CHECK(DoStop(RDCU_TRUE) == RDCU_FALSE, "gone is never proven");
    CHECK(U.IoOps == ops, "no register touched");
    CHECK(Hc->Removed && Hc->DmaKept && Host.BusMasterOffs == 1, "removed, kept, fenced");
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

static void TestHalt(void)
{
    OS_IRQL t;

    Fresh("the halt with the lock held elsewhere");
    CHECK(DoStart() == RDCU_OK, "started");
    FhSetContext(FH_CTX_WORK);
    t = HsLock(Hc);
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE, "the halt seen, no lock taken");
    HsUnlock(Hc, t);
    CHECK(!(U.Cmd & CMD_RS) && U.Halted, "halted");
    NoViolation();
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "the stop after it proven");
    Finish();
    NoViolation();

    Fresh("the halt not seen");
    CHECK(DoStart() == RDCU_OK, "started");
    U.HaltNever = 1;
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE, "not proven");
    CHECK(Hc->DmaKept == 1 && Host.DmaKept == 1, "kept, told by the entry");
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE, "the stop after it not proven");
    CHECK(Host.DmaKept == 1, "told once for the run, by the entry and not again by the stop");
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* The host's halt on the second thread (design record 0056, section 9,
   row 5's "OhciHalt run from a second thread while the first is held
   inside the lock", for UHCI by row 6): started by the test's thread at its
   HaltAtLock-th take of the controller lock, once it holds it (TLock) */
static int HaltAtLock;
static int HaltLocks;           /* the controller lock taken on the second thread */
static int HaltHeldSeen;        /* the lock held by the test's thread when the halt began */
static int HaltDone;
static RDCU_BOOL HaltAnswer;

static void HaltFn(void)
{
    HaltHeldSeen = FhCtlHeld();
    HaltAnswer = RdcuCtlHalt(Ctl);
    HaltDone = 1;
}

/* The host's halt from a second thread while the test's thread is held
   inside the controller lock, in UhciCancel's first hold (design record
   0056, section 9, row 6, for UHCI): the halt takes no lock, gives the
   processor back at its first stall, the cancel ends beside it, and the
   halt then ends seen, or not seen with the memory kept and told once */
static void TestHaltSecond(int never)
{
    USB_DEV *d;
    UQH *qb;

    Fresh(never ? "the halt from a second thread, not seen" : "the halt from a second thread inside the lock");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    ThreeQueued(d);
    qb = (UQH *)PipeB.HcPriv;
    U.HaltNever = never;
    HaltLocks = HaltHeldSeen = HaltDone = 0;
    HaltAnswer = RDCU_FALSE;
    HaltAtLock = 1;
    FhSetContext(FH_CTX_WORK);
    Hc->Ops->Cancel(&PipeB);
    HaltAtLock = 0;
    CHECK(HaltHeldSeen, "the halt began while the test's thread held the lock");
    CHECK(T2Alive && !HaltDone, "the halt still in its loop when the cancel returned");
    CHECK(qb != NULL && qb->Used == 0 && !(qb->Td[0][1] & TD_ACTIVE), "the cancel ended beside it");
    Join();
    CHECK(HaltDone && HaltLocks == 0, "the halt ended, having taken no lock");
    if (!never) {
        CHECK(HaltAnswer == RDCU_TRUE && !(U.Cmd & CMD_RS) && U.Halted, "seen: halted");
        CHECK(Hc->DmaKept == 0 && Host.DmaKept == 0, "nothing kept");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "the stop after it proven");
        ClosePipes();
        Finish();
        CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    } else {
        CHECK(HaltAnswer == RDCU_FALSE && Hc->DmaKept == 1 && Host.DmaKept == 1, "not seen: kept, told once");
        CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE, "the stop after it not proven");
        ClosePipes();
        CloseRelease();
        RdcuCtlDestroy(Ctl);
    }
    NoViolation();
}

/* A control transfer whose wait the cancel word ends, through the UHCI
   core (design record 0056, sections 5.3 and 9, row 6): the waiter gone
   with HsAbandon's answer, the transfer still accepted and its TDs the
   controller's, no other control transfer of the device sent, the stack
   written over, the stop's retirement ending it and its callback at the
   release touching the device alone */
static int Scribble(void)
{
    volatile UCHAR junk[512];
    int i, sum = 0;

    for (i = 0; i < 512; i++) {
        junk[i] = 0xCC;
    }
    for (i = 0; i < 512; i++) {
        sum += junk[i];
    }
    return sum;
}

static void TestControlCancelled(RDCU_U32 reason, int answer)
{
    USB_DEV *d;
    UQH *qc;
    UCHAR status[2];
    UCHAR desc[18];
    ULONG got = 0;
    ULONG used;
    int r;
    int gone = reason == RDCU_CANCEL_GONE;

    Fresh(gone ? "a control transfer whose wait is cancelled, gone" : "a control transfer whose wait is cancelled");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    qc = (UQH *)d->Ep0.HcPriv;
    U.Hold = 1;
    U.CancelReason = reason;
    U.CancelAtWaitMs = 3;
    FhSetContext(FH_CTX_WORK);
    r = UsbControl(d, USB_RT_IN, USB_REQ_GET_STATUS, 0, 0, 2, status, 1000, &got);
    CHECK(r == answer, "the waiter gone with the cancel word's answer");
    CHECK(Host.Cancel == reason && U.CancelAtWaitMs == 0, "the word set during the wait");
    CHECK(d->SyncLeft && !d->SyncEnd && d->CtlXfer.Busy, "the waiter's leaving marked, the transfer still accepted");
    CHECK(qc != NULL && qc->Used != 0 && (qc->Td[0][1] & TD_ACTIVE) && qc->Linked,
          "its TDs still the controller's, on the schedule");
    used = qc != NULL ? qc->Used : 0;
    /* not made where the leaving was not marked: it would write over the
       accepted transfer, which the checks above have already failed */
    if (d->SyncLeft) {
        CHECK(UsbControl(d, USB_RT_IN, USB_REQ_GET_DESCRIPTOR, (USHORT)(USB_DT_DEVICE << 8), 0, 18, desc, 1000,
                         &got) == USB_ERR_ABORTED, "a second control transfer of the device refused");
        CHECK(qc != NULL && qc->Used == used && d->Page[1] == USB_REQ_GET_STATUS && d->CtlXfer.Busy,
              "nothing of it sent: the setup packet and the transfer as they were");
    }
    CHECK(Scribble() == 512 * 0xCC, "the stack written over");
    if (gone) {
        Host.BusMasterAnswer = RDCU_OK;
    }
    CHECK(DoStop((RDCU_BOOL)gone) == (gone ? RDCU_FALSE : RDCU_TRUE), "the stop: proven unless gone");
    CHECK(!d->CtlXfer.Busy && d->CtlXfer.Status == USB_ERR_ABORTED, "the retirement ended it as aborted");
    CloseRelease();
    CHECK(d->SyncEnd == 1, "its callback, at the release, touching the device alone");
    RdcuCtlDestroy(Ctl);
    if (!gone) {
        CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    }
    NoViolation();
}

/* Each class R wait of UHCI with the cancel word set (design record 0056,
   section 4: QhUnlink, IsoCancel and UhciCancel): the whole 2 ms pass, in
   stalls of 100 us where the sleep answered cancelled, before what the
   wait guards is taken back or freed */
static void TestRWait(int which)
{
    static const char *const names[3] = {
        "UhciCancel's wait, the cancel word set", "IsoCancel's wait, the cancel word set",
        "QhUnlink's wait, the cancel word set"
    };
    USB_DEV *d;
    UHC *u;
    UQH *qb;
    UISO *iso;
    RDCU_U32 t0;
    ULONG frees;

    Fresh(names[which]);
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    ThreeQueued(d);
    u = UHCP(Hc);
    qb = (UQH *)PipeB.HcPriv;
    iso = (UISO *)PipeS.HcPriv;
    frees = DmaFrees;
    FreeAt = -1;
    FreeWatch = which == 2;
    WaitTaken = 0;
    if (which == 0 && qb != NULL) {
        WaitQ = qb;
        WaitUsed = qb->Used;
    }
    Host.Cancel = RDCU_CANCEL_STOPPING;
    Stalls100 = 0;
    t0 = RdcuSvcClockMs();
    FhSetContext(FH_CTX_WORK);
    if (which == 0) {
        Hc->Ops->Cancel(&PipeB);
    } else if (which == 1) {
        Hc->Ops->Cancel(&PipeS);
    } else {
        Hc->Ops->PipeClose(&PipeI);
    }
    FreeWatch = 0;
    WaitQ = NULL;
    CHECK(RdcuSvcClockMs() - t0 >= 2 && Stalls100 == 20, "the whole 2 ms passed, in 20 stalls of 100 us");
    if (which == 0) {
        CHECK(WaitTaken == 0, "the TDs the controller's through every stall of the wait");
        CHECK(qb != NULL && qb->Qh[1] == LINK_T && qb->Used == 0 && !(qb->Td[0][1] & TD_ACTIVE),
              "then the TDs taken back");
    } else if (which == 1) {
        CHECK(iso != NULL && iso->Used == 0 && IsoOff(u), "the isochronous TDs off the frame list");
    } else {
        CHECK(PipeI.HcPriv == NULL && DmaFrees > frees && FreeAt == 20,
              "the queue head freed only after the whole 2 ms");
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    ClosePipes();
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}

/* The start's second and third sleeps (class B) each the first the cancel
   word ends (design record 0056, sections 4 and 9, row 6): the start
   abandoned there with the word's answer, no sleep after it, nothing of
   the start made after it, the controller halted and nothing kept */
static void TestStartSleep(int n, RDCU_U32 reason)
{
    int gone = reason == RDCU_CANCEL_GONE;

    Fresh(n == 2 ? (gone ? "the start's second sleep cancelled, gone" : "the start's second sleep cancelled")
          : (gone ? "the start's third sleep cancelled, gone" : "the start's third sleep cancelled"));
    Host.CancelAtSleep = n;
    Host.CancelAtSleepReason = reason;
    CHECK(DoStart() == (gone ? RDCU_E_GONE : RDCU_E_CANCELLED), "abandoned at that sleep, the cancel word's answer");
    CHECK(Host.Sleeps == n && Host.CancelAtSleep == 0, "no sleep after it");
    CHECK(Logged(UR_USBCMD, CMD_GRESET, NULL) == 1, "the global reset written before it");
    if (n == 2) {
        CHECK(Logged(UR_USBCMD, CMD_HCRESET, NULL) == 0 && Host.StepCount == 1,
              "no reset of the controller after it, only the step before the reset asked");
        CHECK(Logged(UR_USBCMD, CMD_RS | CMD_CF | CMD_MAXP, NULL) == 0, "never run");
    } else {
        CHECK(Logged(UR_USBCMD, CMD_RS | CMD_CF | CMD_MAXP, NULL) == 1 && Host.StepCount == 1,
              "run before it, the step before the enable not asked");
    }
    CHECK(!Hc->Running && !(U.Cmd & CMD_RS) && U.Halted, "stopped, halted");
    CHECK(Hc->DmaKept == 0 && Host.DmaKept == 0, "nothing kept");
    CHECK((PciWord(4) & 0x0004) == 0, "bus mastering off");
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "nothing left");
    NoViolation();
}

static void Poison(UHC *u)
{
    int i;

    u->Io = 0xA5A5;
    u->Frames = (ULONG *)(void *)&U;
    u->FramesPhys = 0xA5A5A5A5UL;
    for (i = 0; i < USB_SCHED_FRAMES; i++) {
        u->Load[i] = 0xA5A5A5A5UL;
    }
    u->UseIrq = 1;
    u->IrqBuilt = 1;
    for (i = 0; i < 3; i++) {
        u->Skel[i].Qh = (ULONG *)(void *)&U;
        u->Skel[i].Next = (UQH *)(void *)&U;
        u->Skel[i].Linked = 1;
        u->Skel[i].Used = 0xA5;
    }
    for (i = 0; i < USB_SCHED_NODES; i++) {
        u->Tree[i] = (ULONG *)(void *)&U;
        u->TreePhys[i] = 0xA5A5A5A5UL;
        u->TreeFirst[i] = (UQH *)(void *)&U;
    }
    u->Fatal = 0xA5A5;
    u->BmeOn = 0xA5;
    u->FatalHse = 1;
    u->FatalHcpe = 1;
    u->StepFail = RDCU_E_IO;
    u->IsoList = (UISO *)(void *)&U;
    u->IsoFirst[7] = (ULONG *)(void *)&U;
}

static int Fresh2(UHC *u)
{
    int i;

    for (i = 0; i < USB_SCHED_FRAMES; i++) {
        if (u->Load[i] != 0) {
            return 0;
        }
    }
    for (i = 0; i < 1024; i++) {
        if (u->IsoFirst[i] != NULL) {
            return 0;
        }
    }
    for (i = 0; i < 3; i++) {
        if (u->Skel[i].Next != NULL || u->Skel[i].Linked != 0 || u->Skel[i].Used != 0) {
            return 0;
        }
    }
    if (u->Skel[0].Qh != NULL || u->Skel[1].Qh == (ULONG *)(void *)&U || u->Skel[2].Qh == (ULONG *)(void *)&U) {
        return 0;
    }
    for (i = 0; i < USB_SCHED_NODES; i++) {
        if (u->TreeFirst[i] != NULL || u->Tree[i] == (ULONG *)(void *)&U || u->TreePhys[i] == 0xA5A5A5A5UL) {
            return 0;
        }
    }
    return u->Frames != (ULONG *)(void *)&U &&
           u->Io == IO && u->UseIrq == 0 && u->IrqBuilt == 0 && u->Fatal == 0 && u->FatalHse == 0 &&
           u->FatalHcpe == 0 && u->StepFail == RDCU_OK && u->IsoList == NULL && u->BmeOn == 1 &&
           u->Hc == Hc && u->Started == 1;
}

static void TestTwoStarts(void)
{
    UHC *u = NULL;
    ULONG **iso = NULL;
    int mem, round;
    RDCU_U32 outcome = 0;

    Fresh("two starts of one controller, its state poisoned between");
    mem = FhMemLive;
    for (round = 0; round < 2; round++) {
        CHECK(DoStart() == RDCU_OK, "started");
        u = UHCP(Hc);
        CHECK(u != NULL && Fresh2(u), "every field the start resets reset");
        if (round == 0) {
            iso = u->IsoFirst;
        }
        CHECK(u->IsoFirst == iso, "IsoFirst's memory kept across starts");
        CHECK(FhMemLive == mem, "a start allocates no plain memory");
        FhSetContext(FH_CTX_WORK);
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_BUSY && outcome == RDCU_BIOS_REFUSED,
              "the hand-back refused while started");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_BUSY && outcome == RDCU_BIOS_REFUSED,
              "the hand-back refused after the stop, before the release");
        CloseRelease();
        CHECK(UHCP(Hc) == NULL && ((UHC *)Hc->Priv)->Started == 0, "the release ends the start");
        CHECK(FhMemLive == mem, "the release leaves the create's memory");
        CHECK(FhDmaLive == 0, "every page back at the release");
        Poison((UHC *)Hc->Priv);
    }
    CHECK(DoStart() == RDCU_OK && Fresh2(UHCP(Hc)), "the poison read at the third start, reset");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    CHECK(FhMemLive == 0, "destroyed");
    NoViolation();
}

/* The start's reset of UHC's row and its started word in one hold of the
   lock, the two pending words the handler and the poll exchange reset by
   exchange, nothing of the row reset before the hold (design record 0056,
   sections 5.4, 5.6 and 5.7; question 1183). The exchanges of the two
   words made before the started word is set are counted, with the lock
   held, and at the first whether the row's poison still reads; a lock
   taken after the reset began and before the started word was set is a
   second hold. */
static UHC *ResetU;             /* the state watched, NULL when no case watches */
static int ResetXchgs;
static int ResetXchgsHeld;
static int ResetPoisonSeen;
static int ResetRelocks;

static RDCU_TOKEN TLock(RDCU_HOST *Host)
{
    RDCU_TOKEN t;

    if (ResetU != NULL && ResetXchgs > 0 && !ResetU->Started) {
        ResetRelocks++;
    }
    if (OnT2) {
        HaltLocks++;
    }
    t = RdcuSvcCtlLock(Host);
    if (!OnT2 && HaltAtLock > 0 && --HaltAtLock == 0) {
        Spawn(HaltFn);
    }
    return t;
}

static void SeeReset(volatile RDCU_U32 *p, RDCU_U32 value, void *c)
{
    UHC *u = (UHC *)c;

    if (value == 0 && !u->Started && (p == &u->FatalHse || p == &u->FatalHcpe)) {
        if (++ResetXchgs == 1) {
            ResetPoisonSeen = u->Load[0] == 0xA5A5A5A5UL && u->Fatal == 0xA5A5 &&
                              u->IsoList == (UISO *)(void *)&U && u->IsoFirst[7] == (ULONG *)(void *)&U;
        }
        if (FhCtlHeld()) {
            ResetXchgsHeld++;
        }
    }
}

static void TestResetUnderLock(void)
{
    UHC *u;

    Fresh("the start's reset of UHC in the lock's hold");
    u = (UHC *)Hc->Priv;
    Poison(u);
    ResetU = u;
    ResetXchgs = ResetXchgsHeld = ResetPoisonSeen = ResetRelocks = 0;
    FhXchgHook = SeeReset;
    FhXchgHookContext = u;
    CHECK(DoStart() == RDCU_OK, "started");
    FhXchgHook = (FH_XCHG_HOOK)0;
    ResetU = NULL;
    CHECK(ResetXchgs == 2, "FatalHse and FatalHcpe reset by exchange, before the started word");
    CHECK(ResetXchgsHeld == 2, "each with the controller lock held");
    CHECK(ResetPoisonSeen, "nothing of the row reset before the hold");
    CHECK(ResetRelocks == 0, "the started word set in the same hold");
    CHECK(UHCP(Hc) == u && Fresh2(u), "started, every field the start resets reset");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}

static void TestBiosReturn(void)
{
    RDCU_U32 outcome = 0;

    Fresh("the hand-back after the release");
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CloseRelease();
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlBiosReturn(Ctl, RDCU_NULL) == RDCU_E_PARAM, "no place for the outcome");
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NO_PROTOCOL, "given back");
    CHECK(PciWord(0xC0) == 0x2000, "LEGSUP: USBPIRQDEN as the firmware had it, every enable clear");
    CHECK(Logged(UR_USBCMD, CMD_HCRESET, NULL) >= 2, "reset at the hand-back");
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED, "nothing owed after");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("the hand-back, kept");
    CHECK(DoStart() == RDCU_OK, "started");
    U.HaltNever = 1;
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE, "not proven");
    CloseRelease();
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_FAILED && outcome == RDCU_BIOS_REFUSED, "refused");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

static void TestStubs(void)
{
    RDCU_U32 n = 7;
    UCHAR b[8];
    static const RDCU_U8 setup[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    USB_DEV *d;

    Fresh("the device layer's members and those the core has none for");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_NOT_SUPPLIED && RdcuCtlResume(Ctl) == RDCU_E_NOT_SUPPLIED,
          "no suspend with its devices kept");
    CHECK(RdcuCtlShutdown(Ctl) == RDCU_FALSE, "no shutdown entry");
    /* the snapshot (design record 0072, section 2): the registers and the
       ports as the core reads them, the schedule's heads its start built */
    {
        static unsigned char img[2048];
        USB_HC *hc = (USB_HC *)(void *)Ctl;
        UHC *u = UHCP(hc);
        RDCU_SIZE n = 0;
        RDCU_U32 ra, pa, sa;

        memset(img, 0xEE, sizeof(img));
        CHECK(RdcuCtlSnapshot(Ctl, img, sizeof(img), &n) == RDCU_OK && n == SnapW(img, 16) && n == SnapW(img, 12),
              "the snapshot whole");
        CHECK(SnapW(img, 0) == RDCU_SNAP_MAGIC && SnapW(img, 20) == RDCU_LOG_CORE_UHCI &&
                  SnapW(img, 24) == RDCU_SNAP_BODY_USB && SnapW(img, 28) == 0,
              "UHCI's image, its registers read");
        ra = SNAPB(img, RDCU_SNAPB_REGS_AT);
        pa = SNAPB(img, RDCU_SNAPB_PORTS_AT);
        sa = SNAPB(img, RDCU_SNAPB_SCHED_AT);
        CHECK(SNAPB(img, RDCU_SNAPB_REG_WORDS) == 6 && SNAPB(img, RDCU_SNAPB_SCHED_WORDS) == 7 &&
                  SNAPB(img, RDCU_SNAPB_PORT_COUNT) == hc->NumPorts && SNAPB(img, RDCU_SNAPB_DEV_COUNT) == 1,
              "six registers, seven schedule words, the ports, one device");
        CHECK(u != NULL && SnapW(img, ra) == Rd16(u, UR_USBCMD) && SnapW(img, ra + 4) == Rd16(u, UR_USBSTS) &&
                  SnapW(img, ra + 8) == Rd16(u, UR_USBINTR) && SnapW(img, ra + 16) == OsIn32(u->Io + UR_FRBASE) &&
                  SnapW(img, ra + 20) == OsIn8(u->Io + UR_SOFMOD),
              "USBCMD to SOFMOD at their places");
        CHECK(SnapW(img, ra + 16) == u->FramesPhys, "FRBASEADD the frame list's");
        CHECK(SnapW(img, pa) == Rd16(u, UR_PORTSC(1)) && SnapW(img, pa + 4) == hc->PortSeen[1] &&
                  SnapW(img, pa + 12) == Rd16(u, UR_PORTSC(2)),
              "each PORTSC, and the poll's status");
        CHECK(SnapW(img, sa) == u->FramesPhys && SnapW(img, sa + 4) == u->Frames[0] &&
                  SnapW(img, sa + 8) == u->TreePhys[0] && SnapW(img, sa + 12) == u->Skel[1].QhPhys &&
                  SnapW(img, sa + 16) == u->Skel[1].Qh[0] && SnapW(img, sa + 20) == u->Skel[2].QhPhys &&
                  SnapW(img, sa + 24) == u->Skel[2].Qh[0],
              "the schedule's heads");
        CHECK(hc->Counts[RDCU_CTLC_PORT_CHANGES] == 1 && hc->PortSeen[2] == 0,
              "one port change seen, the attach's; the empty port none");
        CHECK(FhCtlHeld() == 0, "the lock let go");
    }
    /* the device layer's members the shared layer's (src/common/rdcudev.c;
       record 0056, step 7, whose cases are test_ctdev.c's) */
    CHECK(RdcuCoreUhci.XferSubmit == UsbDlXferSubmit && RdcuCoreUhci.XferCancelRequest == UsbDlXferCancelRequest &&
          RdcuCoreUhci.XferCancel == UsbDlXferCancel && RdcuCoreUhci.DevControl == UsbDlDevControl &&
          RdcuCoreUhci.DevControlData == UsbDlDevControlData && RdcuCoreUhci.DevInfo == UsbDlDevInfo &&
          RdcuCoreUhci.DevPipe0 == UsbDlDevPipe0, "the device layer's entries the shared layer's (step 7)");
    CHECK(RdcuCoreUhci.XferCancelOne == UsbDlXferCancelOne, "the one-transfer cancel the shared layer's (record 0065)");
    CHECK(RdcuCoreUhci.DevSelectConfig == UsbDlDevSelectConfig,
          "RdcuDevSelectConfig the shared layer's since record 0071, section 10");
    CHECK(RdcuCoreUhci.PipeOpen == UsbDlPipeOpen && RdcuCoreUhci.PipeClose == UsbDlPipeClose &&
          RdcuCoreUhci.PipeReset == UsbDlPipeReset, "a pipe's open, close and reset the shared layer's");
    CHECK(RdcuCoreUhci.DevSelectAlt == UsbDlDevSelectAlt && RdcuCoreUhci.DevReset == UsbDlDevReset,
          "RdcuDevSelectAlt and RdcuDevReset the shared layer's since step 7's rest (question 1234)");
    if (d != NULL) {
        RDCU_DEV *rd = (RDCU_DEV *)(void *)d;
        CHECK(RdcuDevControl(rd, setup, 17, 0, &n) == RDCU_CTL_NOT_SENT && n == 0,
              "a client's control whose wLength is not its length: not sent");
        CHECK(RdcuDevControlData(rd, b, 0) == 0, "no data into no room");
        CHECK(RdcuDevInfo(rd, RDCU_NULL) == RDCU_E_PARAM, "the device's information: no buffer, refused");
        {
            RDCU_DEV_INFO info;
            ULONG want = d->Ep0.MaxPacket != 0 ? 256UL * d->Ep0.MaxPacket : 65535UL;
            if (want > 65535UL) {
                want = 65535UL;
            }
            if (d->Hc->MaxXfer != 0 && d->Hc->MaxXfer < want) {
                want = d->Hc->MaxXfer;
            }
            CHECK(RdcuDevInfo(rd, &info) == RDCU_OK && info.MaxControl == want && info.MaxControl <= 4096,
                  "MaxControl: 256 packets of the default pipe, never above UHCI's largest transfer");
        }
        CHECK(RdcuDevPipe0(rd) == (RDCU_PIPE *)(void *)&d->Ep0, "the default pipe the device's");
        CHECK(RdcuXferSubmit((RDCU_PIPE *)(void *)&d->Ep0, RDCU_NULL) == RDCU_E_PARAM, "a submit of no transfer refused");
        CHECK(RdcuXferCancelRequest((RDCU_PIPE *)(void *)&d->Ep0) == 0, "nothing marked");
        CHECK(RdcuXferCancel((RDCU_PIPE *)(void *)&d->Ep0) == RDCU_OK, "a cancel with nothing outstanding");
        CHECK(RdcuPipeOpen(rd, RDCU_NULL, RDCU_NULL) == RDCU_E_PARAM, "a pipe's open with no handle refused");
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CloseRelease();
    /* after the release: the schedule's memory freed, its words none and
       no register read (design record 0072, section 2) */
    {
        static unsigned char img[2048];
        RDCU_SIZE n = 0;
        RDCU_U32 sa, i;
        int none = 1;

        CHECK(RdcuCtlSnapshot(Ctl, img, sizeof(img), &n) == RDCU_OK && SnapW(img, 28) == RDCU_SNAPF_NO_REGISTERS,
              "released: the snapshot, no register read");
        sa = SNAPB(img, RDCU_SNAPB_SCHED_AT);
        for (i = 0; i < SNAPB(img, RDCU_SNAPB_SCHED_WORDS); i++) {
            if (SnapW(img, sa + 4 * i) != RDCU_SNAP_NONE) {
                none = 0;
            }
        }
        CHECK(none, "released: every schedule word none");
    }
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* record 0063, step 3u: the isochronous slice's rows on the core's own
   register model. The model does not execute the schedule (the seam's
   test_sched_uhci.c does), so a transfer is placed and its descriptors
   read back, not run: the frame query, a pipe's limits, an explicit start
   in its frame's list entry, a late packet not linked, and the MaxPackets
   boundary. */
static USB_ISO_PACKET PkBig[UISO_TDS];

static void TestIsoSlice(void)
{
    UHC *u;
    USB_DEV *d;
    USB_PIPE p, q;
    USB_XFER x;
    USB_ISO_PACKET pk[2];
    RDCU_FRAME fr;
    RDCU_ISO_INFO info;
    OS_IRQL irql;
    ULONG i;
    int r;

    Fresh("the isochronous slice (record 0063, step 3u)");
    CHECK(RdcuCoreUhci.CtlFrame == UsbDlCtlFrame && RdcuCoreUhci.PipeIsoInfo == UsbDlPipeIsoInfo,
          "the table names the two entries");
    CHECK(UhciOps.FrameRead == UhciFrameRead, "FrameRead in the ops table");
    CHECK(DoStart() == RDCU_OK, "started");
    u = UHCP(Hc);
    CHECK(u != NULL && Hc->IsoMaxPackets == UISO_TDS, "IsoMaxPackets 512 at the start");
    if (u == NULL) {
        Finish();
        return;
    }

    /* the frame query: FRNUM, no microframe */
    U.FrameFreeze = 1;
    U.Frnum = 100;
    FhSetContext(FH_CTX_WORK);
    fr.Frame = 0;
    fr.Microframe = 0;
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 100 && fr.Microframe == RDCU_NO_MICROFRAME,
          "the frame read from FRNUM, no microframe");
    CHECK(RdcuCtlFrame(Ctl, RDCU_NULL) == RDCU_E_PARAM, "a frame query of no place refused");
    U.Frnum = 0x8064;          /* low 11 bits 100, reserved bits set */
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 100 && fr.Microframe == RDCU_NO_MICROFRAME,
          "only FRNUM's 11 frame bits taken");
    U.Frnum = 100;

    d = Attach();
    CHECK(d != NULL, "a device attached");
    if (d == NULL) {
        Finish();
        return;
    }

    /* the pipe's limits with the frame, and an explicit start */
    CHECK(UsbOpenPipe(d, &p, EpIso) == USB_OK, "an isochronous pipe opened");
    FhSetContext(FH_CTX_WORK);
    memset(&info, 0, sizeof(info));
    CHECK(RdcuPipeIsoInfo((RDCU_PIPE *)(void *)&p, &info) == RDCU_OK &&
          info.Frame == 100 && info.Microframe == RDCU_NO_MICROFRAME && info.IntervalUframes == 8 &&
          info.MaxPackets == UISO_TDS && info.MaxPacketBytes == 64 && info.Lead == USB_ISO_LEAD_FRAMES &&
          info.Ahead == USB_ISO_AHEAD_FRAMES && info.Behind == USB_ISO_BEHIND_FRAMES &&
          info.Span == USB_ISO_SPAN_FRAMES && info.Flags == 0,
          "the pipe's limits and the frame in one call");
    memset(&x, 0, sizeof(x));
    x.Pipe = &p;
    x.Phys = 0x9000;
    x.Iso = pk;
    x.IsoCount = 2;
    x.IsoPolicy = USB_ISO_AT_FRAME;
    x.IsoStart = 120;
    pk[0].Offset = 0;
    pk[0].Length = 64;
    pk[1].Offset = 64;
    pk[1].Length = 64;
    irql = HsLock(Hc);
    r = IsoSubmit(u, &x);
    HsUnlock(Hc, irql);
    CHECK(r == USB_OK && x.IsoFrame == 120 && p.IsoNext == 122, "an explicit start placed, its frame written back");
    CHECK(u->IsoFirst[120 & 1023] == ((UISO *)p.HcPriv)->Td[0] && u->Frames[120 & 1023] == ((UISO *)p.HcPriv)->TdPhys[0] &&
          u->IsoFirst[121 & 1023] == ((UISO *)p.HcPriv)->Td[1] && u->Frames[121 & 1023] == ((UISO *)p.HcPriv)->TdPhys[1],
          "each TD in its frame's list entry");
    UsbClosePipe(&p);

    /* a leading late packet: not linked, answered USB_ERR_FRAME */
    CHECK(UsbOpenPipe(d, &q, EpIso) == USB_OK, "a second isochronous pipe opened");
    memset(&x, 0, sizeof(x));
    x.Pipe = &q;
    x.Phys = 0x9000;
    x.Iso = pk;
    x.IsoCount = 2;
    x.IsoPolicy = USB_ISO_AT_FRAME;
    x.IsoStart = 101;           /* packet 0 before now + Lead (102) */
    pk[0].Offset = 0;
    pk[0].Length = 64;
    pk[1].Offset = 64;
    pk[1].Length = 64;
    irql = HsLock(Hc);
    r = IsoSubmit(u, &x);
    HsUnlock(Hc, irql);
    CHECK(r == USB_OK && x.IsoFrame == 101 && x.Hc[3] == 1, "a start with a leading late packet accepted");
    CHECK(u->IsoFirst[101 & 1023] == NULL && pk[0].Status == USB_ERR_FRAME && pk[0].Actual == 0,
          "the late packet not linked, answered USB_ERR_FRAME");
    CHECK(u->IsoFirst[102 & 1023] == ((UISO *)q.HcPriv)->Td[1] && pk[1].Status == USB_ERR_BUSY,
          "the next packet in its frame, still busy");
    UsbClosePipe(&q);

    /* a start outside the window refused, IsoFrame not written */
    CHECK(UsbOpenPipe(d, &q, EpIso) == USB_OK, "a pipe for a refused start");
    memset(&x, 0, sizeof(x));
    x.Pipe = &q;
    x.Phys = 0x9000;
    x.Iso = pk;
    x.IsoCount = 2;
    x.IsoPolicy = USB_ISO_AT_FRAME;
    x.IsoStart = 2000;          /* past now + Ahead (100 + 900) */
    pk[0].Offset = 0;
    pk[0].Length = 64;
    pk[1].Offset = 64;
    pk[1].Length = 64;
    irql = HsLock(Hc);
    r = IsoSubmit(u, &x);
    HsUnlock(Hc, irql);
    CHECK(r == USB_ERR_FRAME && x.IsoFrame == 0, "a start past the window refused, its frame not written");
    CHECK(((UISO *)q.HcPriv)->Used == 0 && !((UISO *)q.HcPriv)->Started, "nothing queued by the refusal");
    UsbClosePipe(&q);

    /* the MaxPackets boundary: 512 fill the ring, one more refused */
    CHECK(UsbOpenPipe(d, &q, EpIso) == USB_OK, "a third isochronous pipe opened");
    for (i = 0; i < UISO_TDS; i++) {
        PkBig[i].Offset = 0;
        PkBig[i].Length = 64;
    }
    memset(&x, 0, sizeof(x));
    x.Pipe = &q;
    x.Phys = 0x9000;
    x.Iso = PkBig;
    x.IsoCount = UISO_TDS;
    x.IsoPolicy = USB_ISO_ASAP;
    irql = HsLock(Hc);
    r = IsoSubmit(u, &x);
    HsUnlock(Hc, irql);
    CHECK(r == USB_OK && ((UISO *)q.HcPriv)->Used == UISO_TDS, "512 packets fill the ring");
    CHECK(x.IsoFrame == 108, "an ASAP start's frame from the plan");
    x.Iso = pk;
    x.IsoCount = 1;
    irql = HsLock(Hc);
    r = IsoSubmit(u, &x);
    HsUnlock(Hc, irql);
    CHECK(r == USB_ERR_BUSY, "one more than the ring holds refused");
    UsbClosePipe(&q);

    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every block back");
    NoViolation();
}

static void TestCancelOne(void)
{
    USB_DEV *d;
    USB_PIPE pb;
    UQH *qb;
    RDCU_U32 nb = 0;
    int ops;
    int wakes;
    int kicks;

    Fresh("the one-transfer cancel: the one the core has, marked alone");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    CHECK(UsbOpenPipe(d, &pb, EpBulkIn) == USB_OK, "bulk pipe opened");
    qb = (UQH *)pb.HcPriv;
    CHECK(qb != NULL, "the core's queue head");
    if (qb == NULL) {
        Finish();
        return;
    }
    CoOrderN = 0;
    CoCancelFrom = -1;
    CoCancelOf = -1;
    CHECK(CoSubmit(0, &pb) == USB_OK, "one in flight");
    CHECK(qb->Used == 1 && (qb->Td[0][1] & TD_ACTIVE) && qb->Qh[1] == qb->TdPhys[0],
          "its TD the controller's");
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE, "marked");
    CHECK(pb.Gate == 1 && Hc->AskHead == &pb && Host.Wakes == wakes + 1 && Host.Kicks == kicks,
          "the gate closed, the hardware part owed to the work entry, a deferred run asked, not made");
    CHECK(qb->Used == 1 && (qb->Td[0][1] & TD_ACTIVE), "the core not asked yet: its TD still active");
    CHECK(CoSubmit(1, &pb) == USB_OK && CoSubmit(2, &pb) == USB_OK, "two more accepted behind the gate");
    CHECK(pb.HeldHead != NULL && pb.HeldHead->Req == &CoReq[1] && !pb.HeldHead->Marked &&
          pb.HeldTail != NULL && pb.HeldTail->Req == &CoReq[2] && !pb.HeldTail->Marked,
          "both held, neither marked");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE && pb.Gate == 2,
          "the one the core has again: marked alone, the held ones not");

    Case = "the one-transfer cancel: the hardware part";
    {
        int sleeps = Host.Sleeps;
        UsbCtlWork(Hc, &nb);
        CHECK(Host.Sleeps == sleeps + 1, "the core's cancel made its 2 ms wait");
    }
    CHECK(CoDone[0] == 0, "the marked one's callback a deferred run's, not made yet");
    CHECK(pb.Gate == 0 && Hc->AskHead == NULL && pb.Cur != NULL && pb.Cur->Req == &CoReq[1] &&
          pb.HeldHead != NULL && pb.HeldHead->Req == &CoReq[2],
          "the gate open, the first held one given, the last still held");
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED && CoOrder[0] == 1,
          "the marked one called back once, cancelled");
    CHECK(CoDone[1] == 0 && CoDone[2] == 0, "the others not ended");
    CoRetire(qb);
    CHECK(CoDone[1] == 1 && CoStatus[1] == USB_OK && CoOrder[1] == 2, "the next completes normally, in order");
    CoRetire(qb);
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK && CoOrder[2] == 3, "the last completes normally, in order");
    CHECK(qb->Qh[1] == LINK_T && !(qb->Td[0][1] & TD_ACTIVE), "the queue head idle, no dangling link");

    Case = "the one-transfer cancel: nothing to mark";
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    ops = U.IoOps;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_FALSE, "its callback done: not marked");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[3]) == RDCU_FALSE, "never submitted: not marked");
    CHECK(UsbDlXferCancelOne(RDCU_NULL, &CoReq[1]) == RDCU_FALSE &&
          UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, RDCU_NULL) == RDCU_FALSE,
          "no pipe, no transfer: not marked");
    CHECK(Host.Wakes == wakes && Host.Kicks == kicks && U.IoOps == ops && pb.Gate == 0,
          "nothing asked, no register touched");

    UsbClosePipe(&pb);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();

    Fresh("the one-transfer cancel: the middle held one ended from inside another's callback");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    CHECK(UsbOpenPipe(d, &pb, EpBulkIn) == USB_OK, "bulk pipe opened");
    qb = (UQH *)pb.HcPriv;
    CoOrderN = 0;
    CoCancelFrom = -1;
    CoCancelOf = -1;
    CHECK(CoSubmit(0, &pb) == USB_OK, "one in flight");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE, "the gate closed");
    CHECK(CoSubmit(1, &pb) == USB_OK && CoSubmit(2, &pb) == USB_OK, "two held behind it");
    /* the transfer the core has completes normally before the hardware part,
       its callback cancelling the middle held one */
    CoCancelFrom = 0;
    CoCancelOf = 1;
    {
        int ckicks = Host.Kicks;
        CoRetire(qb);
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK, "the one the core has completed, its status kept");
        CHECK(CoCancelAnswer == RDCU_TRUE, "the middle held one marked from inside that callback");
        CHECK(Host.Kicks == ckicks + 1, "a deferred run asked for the middle one's callback");
        CHECK(CoDone[1] == 0, "no callback of the middle one inside it");
    }
    CoDeferred();
    CHECK(CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED && CoDone[2] == 0,
          "the middle one called back once, cancelled; the last held untouched");
    UsbCtlWork(Hc, &nb);
    CHECK(pb.Gate == 0 && Hc->AskHead == NULL && pb.Cur != NULL && pb.Cur->Req == &CoReq[2],
          "nothing marked left, so the core was not asked; the gate open, the last one given");
    CoRetire(qb);
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK, "the last one completes normally");
    CHECK(CoOrder[0] == 1 && CoOrder[1] == 2 && CoOrder[2] == 3,
          "the three called back in their order, the middle cancelled between two successes");

    UsbClosePipe(&pb);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}


#define R73OfferCheck(out) ((out).Offered == 1)
#define R73_BAD_COUNT 11
#define R73Fresh() Fresh("record 0073: firmware record")
#define R73Start() DoStart()
#define R73Accesses() U.IoOps
static USHORT R73LegWrites[8];
static int R73LegCount;
static void R73PciWrite(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 len)
{
    if (off == 0xC0 && len == 2 && R73LegCount < 8) {
        R73LegWrites[R73LegCount++] = (USHORT)(host->Pci[off] | (host->Pci[off + 1] << 8));
    }
}
static void R73NewModel(void) { }
static void R73Firmware(int smi) { (void)smi; PciSet(0xC0, 0x2010); }
static void R73Return(int mode, const RDCU_BIOS_RECORD *rec)
{
    RDCU_U32 outcome;
    int resets = Logged(UR_USBCMD, CMD_HCRESET, NULL);
    R73LegCount = 0;
    FhPciWriteHook = R73PciWrite;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
          outcome == (mode == 0 ? RDCU_BIOS_NOT_ACQUIRED : RDCU_BIOS_NO_PROTOCOL),
          "0073: second owner's hand-back outcome");
    if (mode != 0) {
        CHECK(Logged(UR_USBCMD, CMD_HCRESET, NULL) == resets + 1 &&
              (RDCU_U32)PciWord(0xC0) == (rec->Legsup & 0x2000) && (PciWord(4) & 5UL) == (rec->PciCmd & 5),
              "0073: hand-back reset, LEGSUP and firmware PCI Command restored");
        CHECK(R73LegCount == 2 && R73LegWrites[0] == 0x8F00 &&
              (RDCU_U32)R73LegWrites[1] == (rec->Legsup & 0x2000), "0073: LEGSUP 8F00 then saved USBPIRQDEN");
    }
    FhPciWriteHook = NULL;
}
#include "firmware_record_cases.h"

static void TestLargeConfig(USHORT advertised, ULONG actual, ULONG batches)
{
    USB_DEV *d;

    Fresh("large configuration through UHCI's schedule");
    memset(LargeConfig, 0, sizeof(LargeConfig));
    memcpy(LargeConfig, CfgDesc, sizeof(CfgDesc));
    PUT16(LargeConfig + 2, advertised);
    LargeConfig[sizeof(CfgDesc)] = 1;  /* end the class walk */
    LargeReply = actual;
    LargeBatches = LargeSetups = LargeStatuses = 0;
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(LargeBatches == batches, "expected number of intermediate batches");
    CHECK(LargeSetups == 1 && LargeStatuses == 1, "one SETUP and one STATUS");
    CHECK(LargePackets == (actual + 7) / 8 && LargeMoved == actual,
          "all eight-byte packets and the final remainder reached the device");
    CHECK(d != NULL && d->Ready && d->ConfigLen == actual &&
          memcmp(d->Config, LargeConfig, actual) == 0, "cache holds actual length and bytes");
    CHECK(d != NULL && d->CtlBounce == NULL, "DMA returned");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every block back");
    LargeReply = 0;
    NoViolation();
}

static void ClientControlDone(RDCU_XFER *x)
{
    (void)x;
    CHECK(0, "a refused transfer cannot complete");
}

static void TestClientControlLimit(void)
{
    USB_DEV *d;
    RDCU_PIPE *pipe;
    RDCU_XFER x;
    RDCU_U32 actual;

    Fresh("UHCI oversized client control refusal");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ep0.MaxPacket == 8, "attached with eight-byte EP0");
    if (d != NULL) {
        pipe = RdcuDevPipe0((RDCU_DEV *)(void *)d);
        memset(&x, 0, sizeof(x));
        x.Pipe = pipe;
        x.Direction = RDCU_DIR_IN;
        x.Setup[0] = USB_RT_IN;
        x.Setup[1] = USB_REQ_GET_DESCRIPTOR;
        x.Setup[3] = USB_DT_CONFIG;
        x.Buffer = LargeConfig;
        x.Complete = ClientControlDone;
        x.Length = 2049;
        PUT16(x.Setup + 6, (USHORT)x.Length);
        CHECK(RdcuXferSubmit(pipe, &x) == RDCU_E_PARAM && d->Ep0.Cur == NULL &&
              strstr(FhLogLast, "UHCI client control length 2049 exceeds 2048") != NULL,
              "257 packets refused before queueing and traced");
        x.Length = 4097;
        PUT16(x.Setup + 6, (USHORT)x.Length);
        CHECK(RdcuXferSubmit(pipe, &x) == RDCU_E_PARAM &&
              strstr(FhLogLast, "UHCI client control length 4097 exceeds 2048") != NULL,
              "length above MaxXfer also traces its refusal");
        FhLogLast[0] = '\0';
        CHECK(RdcuDevControl((RDCU_DEV *)(void *)d, x.Setup, x.Length, 0, &actual) ==
              RDCU_CTL_NOT_SENT && actual == 0 && d->Ep0.Cur == NULL,
              "synchronous client entry refuses without sending a prefix");
        CHECK(strstr(FhLogLast, "UHCI client control length 4097 exceeds 2048") != NULL,
              "synchronous client entry traces its refusal");
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    NoViolation();
}

static void TestBatchWait(int leave)
{
    USB_DEV *d;
    ULONG got;
    int r;

    Fresh(leave ? "cancelled wait between UHCI batches" : "timeout between UHCI batches");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready, "attached before the large read");
    if (d != NULL) {
        LargeReply = sizeof(LargeConfig);
        LargeBatches = 0;
        PauseBetweenBatches = 1;
        LeaveBetweenBatches = leave;
        WritebackSeen = 0;
        r = UsbGetDescriptor(d, USB_DT_CONFIG, 0, 0, LargeConfig, 8192, &got);
        CHECK(r == (leave ? USB_ERR_ABORTED : USB_ERR_TIMEOUT) && got == 0 &&
              LargeBatches == 1 && PausedQh != NULL, "wait ends with no refill or partial result");
        if (leave) {
            CHECK(d->SyncLeft && d->CtlBounce != NULL, "the cancelling waiter leaves the bounce with the controller");
            Host.Cancel = RDCU_CANCEL_NONE;
            LeaveBetweenBatches = 0;
            UsbCancelPipe(&d->Ep0);
            CHECK(WritebackSeen && LargeBatches == 1 && d->CtlBounce != NULL,
                  "explicit cancel retires the queue without refilling or freeing the left wait's bounce");
        } else if (PausedQh != NULL) {
            CHECK(WritebackSeen && PausedQh->Linked && PausedQh->Qh[1] == LINK_T &&
                  PausedQh->Used == 0 && d->CtlBounce == NULL,
                  "late writeback cleared before relink and DMA released");
        }
        PauseBetweenBatches = LeaveBetweenBatches = 0;
        PausedQh = NULL;
        LargeReply = 0;
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    if (d != NULL) {
        CHECK(d->CtlBounce == NULL && d->CtlBounceLen == 0, "stop releases the retired bounce");
    }
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}

static void TestBatchError(ULONG error, int status, const char *name)
{
    USB_DEV *d;
    UCHAR reply[2453];
    ULONG got = sizeof(reply);
    int dma, r;

    Fresh(name);
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready && d->Ep0.MaxPacket == 8, "attached with eight-byte EP0");
    if (d != NULL) {
        dma = FhDmaLive;
        memset(reply, 0xA5, sizeof(reply));
        LargeReply = sizeof(reply);
        LargeBatches = LargeSetups = LargeStatuses = 0;
        LargeError = error;
        r = UsbGetDescriptor(d, USB_DT_CONFIG, 0, 0, reply, sizeof(reply), &got);
        CHECK(LargeError == 0 && LargeBatches == 1 && LargeSetups == 1 && LargeStatuses == 0 &&
              LargePackets == 257 && LargeMoved == 2056,
              "one packet completed after the first refill, followed by the failed TD");
        CHECK(d->CtlXfer.Status == status && d->CtlXfer.Actual == 2056,
              "UHCI reports the error and counts successful data from both batches");
        CHECK(r == status && got == 0 && reply[0] == 0xA5,
              "the synchronous read returns the error without publishing partial data");
        CHECK(d->CtlBounce == NULL && d->CtlBounceLen == 0 && FhDmaLive == dma,
              "the DMA bounce is released before stop");
        LargeError = 0;
        LargeReply = 0;
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}

/* Work context from the fake PCI write, before the register enable.
   Simulate an interrupt dispatch while PIRQ can assert. */
static void IrqAtPciOn(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 len)
{
    (void)host;
    (void)len;
    if (off == 0xC0 && (PciWord(0xC0) & 0x2000)) {
        CHECK(!UHCP(Hc)->UseIrq && Hc->Irq.Armed, "armed before PCI ON, USBINTR still off");
        CHECK(Host.IrqSyncCalls == 1 && !FhIrqSyncDepth && !FhCtlHeld(),
              "a completed publication callback precedes the unlocked PCI write");
        U.Sts |= STS_HSE;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HSE),
              "fatal cause claimed in the PCI start window");
        FhSetContext(FH_CTX_WORK);
    }
}

/* Work context from the fake PCI write. Model a report of completion
   with the high byte of LEGSUP still set. */
static void IrqFalseCompletion(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 len)
{
    (void)host;
    (void)len;
    if (off == 0xC0) {
        PciSet(0xC0, (USHORT)(PciWord(0xC0) | 0x2000));
    }
}

/* Work context from the fake PCI write. Model PIRQ rejecting enable. */
static void IrqRejectEnable(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 len)
{
    (void)host;
    (void)len;
    if (off == 0xC0) {
        PciSet(0xC0, (USHORT)(PciWord(0xC0) & ~0x2000));
    }
}

/* Test driver, enters from work context and switches explicitly. */
static void TestIrqQuiesce(void)
{
    int first, mask, halt, i, access, fault, logs;
    unsigned pci, reads;

    Fresh("0109 UHCI live stop");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    first = U.LogCount;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stop proven");
    mask = halt = -1;
    for (i = first; i < U.LogCount; i++) {
        if (U.LogPort[i] == UR_USBINTR && U.LogVal[i] == 0 && U.LogSync[i]) {
            mask = i;
        }
        if (U.LogPort[i] == UR_USBCMD && U.LogVal[i] == 0 && halt < 0) {
            halt = i;
        }
    }
    CHECK(mask >= 0 && halt > mask && !(U.LogLegsup[mask] & 0x2000),
          "PIRQ off before excluded USBINTR mask, mask before halt");
    CHECK(U.Intr == 0 && !(PciWord(0xC0) & 0x2000) && !Hc->Irq.Armed, "source off");
    Finish();
    NoViolation();

    for (i = 0; i <= 1; i++) {
        Fresh(i ? "0109 UHCI failed stop" : "0109 UHCI failed delivery");
        FillStart(RDCU_IRQ_LINE);
        CHECK(DoStart() == RDCU_OK, "started on the line");
        U.Sts |= STS_HSE;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE, "fatal cause delivered");
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        CHECK(Hc->Failed && (PciWord(0xC0) & 0x2000), "poll failed with PIRQ still on");
        FhSetContext(FH_CTX_WORK);
        if (!i) {
            CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !(PciWord(0xC0) & 0x2000),
                  "NONE masks a failed controller");
        }
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !(PciWord(0xC0) & 0x2000),
              "stop masks a failed controller");
        Finish();
        NoViolation();
    }

    for (fault = 0; fault < 3; fault++) {
        Fresh(fault == 0 ? "0109 UHCI PCI error" : fault == 1 ? "0109 UHCI false full-count PCI write" :
              "0109 UHCI stop with PCI error");
        FillStart(RDCU_IRQ_LINE);
        CHECK(DoStart() == RDCU_OK, "started on the line");
        if (fault == 1) {
            FhPciWriteHook = IrqFalseCompletion;
        } else {
            Host.PciFail = RDCU_E_IO;
        }
        logs = FhLogLines;
        if (fault == 2) {
            CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "PCI mask error leaves halt proof intact");
        } else {
            CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED, "PCI mask failure reported");
            CHECK(FhLogLines == logs + 1 && strstr(FhLogLast, "cannot quiesce interrupts"),
                  "one error logged for the failed mask");
        }
        CHECK(Hc->Irq.Armed && !Hc->Irq.Live && U.Intr == 0 && (PciWord(0xC0) & 0x2000),
              "register half off, PCI mask still owed");
        FhPciWriteHook = NULL;
        Host.PciFail = RDCU_OK;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed &&
              !(PciWord(0xC0) & 0x2000), "retry proves mask");
        if (fault != 2) {
            CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stop proven");
        }
        Finish();
        NoViolation();
    }

    Fresh("0109 UHCI enable read-back fails");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "started and masked");
    pci = Host.PciWrites;
    FhPciWriteHook = IrqRejectEnable;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_FAILED && Host.PciWrites == pci + 2 &&
          !Hc->Irq.Armed && !UHCP(Hc)->LineOpen && U.Intr == 0,
          "enable verification failed, then both halves unwound");
    FhPciWriteHook = NULL;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stop proven");
    Finish();
    NoViolation();

    Fresh("0109 UHCI claims only while the line is open");
    FillStart(RDCU_IRQ_LINE);
    FhPciWriteHook = IrqAtPciOn;
    CHECK(DoStart() == RDCU_OK && UHCP(Hc)->FatalHse, "start-window fatal error latched");
    FhPciWriteHook = NULL;
    /* Give the next poll only the cause left pending after NONE. */
    UHCP(Hc)->FatalHse = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "masked");
    U.Sts |= STS_HSE;
    access = U.IoOps;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && U.IoOps == access && (U.Sts & STS_HSE),
          "masked handler declines without touching USBSTS");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    CHECK(Hc->Failed, "poll still sees the fatal condition");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stop proven");
    Finish();
    NoViolation();

    Fresh("0109 UHCI polled stop");
    CHECK(DoStart() == RDCU_OK && !Hc->Irq.Armed, "started polled");
    pci = Host.PciWrites;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Host.PciWrites == pci, "no PCI write at polled stop");
    Finish();
    NoViolation();

    Fresh("0109 UHCI gone stop");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    pci = Host.PciWrites;
    reads = Host.PciReads;
    access = U.IoOps;
    CHECK(DoStop(RDCU_TRUE) == RDCU_FALSE && Host.PciWrites == pci && Host.PciReads == reads &&
          U.IoOps == access, "gone stop leaves PCI and I/O alone");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_GONE && Host.PciWrites == pci &&
          Host.PciReads == reads && U.IoOps == access, "gone delivery leaves PCI and I/O alone");
    Finish();
    NoViolation();
}


/* Work context in the PCI write model. Arm the USBSTS fault only after
   PCI_ON has exposed PIRQ so startup and takeover reads stay valid. */
static void IrqFailStartOn(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 len)
{
    (void)host;
    if (off == 0xC0 && len == 2 && (PciWord(0xC0) & 0x2000)) {
        U.StsDeadOnce = 1;
        U.FailIrqOn = 1;
    }
}

/* Work context, including the failed-start disconnect sequence. */
static void TestIrqFailedStart(void)
{
    int fault;
    int retryLogs = 0;
    unsigned sync;

    for (fault = 0; fault < 3; fault++) {
        Fresh(fault == 0 ? "0109 UHCI start ON all ones" :
              fault == 1 ? "0109 UHCI start retries a refused unwind" :
              "0109 UHCI start with persistent PCI refusal");
        FillStart(RDCU_IRQ_LINE);
        U.FailUnwind = fault;
        FhPciWriteHook = IrqFailStartOn;
        CHECK(DoStart() == RDCU_E_IO && U.PciAtOn != 0, "front start failed on USBSTS after PCI_ON");
        CHECK(U.UnwindOff == (fault == 2 ? 4 : fault + 1) &&
              Host.PciWrites >= U.PciAtOn + (unsigned)U.UnwindOff,
              "failed start made the bounded retries and stopped on mask proof");
        CHECK(!Hc->Removed && !Hc->Running && !Hc->DmaKept && U.Intr == 0,
              "the transient status did not prevent the direct stop proving halt");
        CHECK((PciWord(0xC0) & 0x2000) == (fault == 2 ? 0x2000 : 0) &&
              Hc->Irq.Armed == (fault == 2), "unwind attempts settle or leave a PCI obligation");
        if (fault == 1) {
            retryLogs = FhLogLines;
        } else if (fault == 2) {
            CHECK(FhLogLines == retryLogs && strstr(FhLogLast, Hc->Ops->Name) &&
                  strstr(FhLogLast, "cannot quiesce interrupts"),
                  "failed start logs the controller once despite persistent retries");
        }
        sync = Host.IrqSyncCalls;
        Host.StopStep = 4;
        Finish();
        CHECK(Host.IrqSyncCalls == sync, "failed-start disconnect and release need no further IRQ sync");
        NoViolation();
    }
}

/* Work context. Each reported service fault is independent of the
   existing full-count write whose high byte did not stick. */
static void TestIrqPciResults(void)
{
    int fault;
    unsigned reads;

    for (fault = 0; fault < 4; fault++) {
        Fresh(fault == 0 ? "0109 UHCI actual PCI short count" :
              fault == 1 ? "0109 UHCI failed LEGSUP read-back" :
              fault == 2 ? "0109 UHCI short LEGSUP read-back" :
              "0109 UHCI verified uncounted PCI write");
        FillStart(RDCU_IRQ_LINE);
        CHECK(DoStart() == RDCU_OK, "started on the line");
        reads = Host.PciReads;
        if (fault == 0) {
            /* Even a clear bit cannot turn a counted short write into success. */
            PciSet(0xC0, 0);
            Host.PciWriteLimit = 1;
        } else if (fault == 3) {
            Host.PciWriteNext = RDCU_E_PCI_UNCOUNTED;
        } else {
            Host.PciReadFail = fault == 1 ? RDCU_E_IO : RDCU_E_SHORT;
        }
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == (fault == 3 ? RDCU_OK : RDCU_E_FAILED),
              "counted short or unreadable proof fails, verified uncounted write succeeds");
        CHECK(Host.PciReads == reads + 1 && U.IntrReadSync == 1 && U.Intr == 0 &&
              !Hc->Removed && !Hc->DmaKept && Hc->Irq.Armed == (fault != 3),
              "PCI read-back and register half both attempted, without claiming removal");
        Host.PciReadFail = RDCU_OK;
        Host.PciWriteLimit = 0;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed, "retry proves the mask");
        Host.PciWriteNext = RDCU_E_PCI_UNCOUNTED;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && U.Intr && (PciWord(0xC0) & 0x2000),
              "PCI_ON also accepts a verified uncounted write");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven");
        Finish();
        NoViolation();
    }

    for (fault = 0; fault < 3; fault++) {
        Fresh(fault == 0 ? "0109 UHCI short PCI_ON" :
              fault == 1 ? "0109 UHCI failed PCI_ON read-back" :
              "0109 UHCI short PCI_ON read-back");
        FillStart(RDCU_IRQ_LINE);
        CHECK(DoStart() == RDCU_OK && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "started and masked");
        reads = Host.PciReads;
        if (fault == 0) {
            Host.PciWriteLimit = 1;
        } else {
            Host.PciReadFail = fault == 1 ? RDCU_E_IO : RDCU_E_SHORT;
        }
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_FAILED && Host.PciReads == reads + 2 &&
              U.IntrReadSync == 2 && !U.Intr && Hc->Irq.Armed && !Hc->Removed,
              "unverified PCI_ON attempts PCI and register unwind");
        Host.PciWriteLimit = 0;
        Host.PciReadFail = RDCU_OK;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed, "unwind mask retried");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven");
        Finish();
        NoViolation();
    }

    Fresh("0109 UHCI uncounted PCI write still needs proof");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    Host.PciWriteNext = RDCU_E_PCI_UNCOUNTED;
    FhPciWriteHook = IrqFalseCompletion;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && Hc->Irq.Armed,
          "uncounted completion with PIRQ still set is unproven");
    FhPciWriteHook = NULL;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->Irq.Armed, "stop retried the mask");
    Finish();
    NoViolation();
}

/* Work and simulated interrupt/deferred contexts, with a connected line. */
static void TestIrqFatalOff(void)
{
    unsigned sync;
    int access;

    Fresh("0109 UHCI fatal-only service until PCI mask proof");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    Host.PciFail = RDCU_E_IO;
    U.Sts |= STS_HSE | STS_USBINT;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && !U.Intr && Hc->Irq.Armed,
          "maskable causes off while PIRQ is still open");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HSE) && (U.Sts & STS_USBINT),
          "partial OFF claims and acknowledges only the fatal cause");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    CHECK(Hc->Failed, "poll failed the controller on the latched fatal cause");
    FhSetContext(FH_CTX_WORK);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Hc->Irq.Armed, "stop proves halt while retrying an owed mask");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED, "persistent failure keeps the connected handler");
    U.Sts |= STS_HCPE;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HCPE),
          "halted but unmasked source still gets acknowledged");
    FhSetContext(FH_CTX_WORK);
    Host.PciFail = RDCU_OK;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed &&
          !(PciWord(0xC0) & 0x2000), "last mask settled before disconnect");
    access = U.IoOps;
    U.Sts |= STS_HSE;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && U.IoOps == access && (U.Sts & STS_HSE),
          "proof publishes decline even with a pending fatal cause");
    sync = Host.IrqSyncCalls;
    Host.StopStep = 4;
    Finish();
    CHECK(Host.IrqSyncCalls == sync, "close and release ran after disconnect");
    NoViolation();
}

/* Work and interrupt contexts, up to the host's mandatory disconnect. */
static void TestIrqPersistentStop(void)
{
    int logs;
    unsigned pci, sync;

    Fresh("0109 UHCI persistent PCI refusal at disconnect");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    Host.PciFail = RDCU_E_IO;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED,
          "the first mask attempt reported its failure");
    Host.PciFail = RDCU_OK;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK,
          "a successful LINE restore starts a new delivery interval");
    logs = FhLogLines;
    Host.PciFail = RDCU_E_IO;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Hc->Irq.Armed &&
          !U.Intr && (PciWord(0xC0) & 0x2000), "halt proof leaves only an owed PCI mask");
    CHECK(FhLogLines == logs + 1 && strstr(FhLogLast, Hc->Ops->Name) &&
          strstr(FhLogLast, "cannot quiesce interrupts"), "stop logs the controller and mask failure");
    pci = Host.PciWrites;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          Host.PciWrites == pci + 1 && Hc->Irq.Armed && !U.Intr &&
          (PciWord(0xC0) & 0x2000), "the final pre-disconnect retry still reports the owed PCI mask");
    CHECK(FhLogLines == logs + 1, "the owed mask is logged only once across stop and retry");
    sync = Host.IrqSyncCalls;
    Host.StopStep = 4;
    Finish();
    CHECK(Host.IrqSyncCalls == sync, "mandatory disconnect ends synchronization even with a mask owed");
    NoViolation();
}

/* Work and interrupt contexts, with the line kept through LINE restore. */
static void TestIrqRestoreFailure(void)
{
    RDCU_STATUS status;

    Fresh("0109 UHCI transient LINE restore failure");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK,
          "verified NONE with the line still connected");
    U.FailUnwind = 1;
    FhPciWriteHook = IrqFailStartOn;
    status = RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE);
    CHECK(status == RDCU_E_FAILED && Hc->Irq.Armed && !Hc->Irq.Live &&
          !Hc->Removed && !Hc->Retired && UHCP(Hc)->LineOpen && !U.Intr &&
          (PciWord(0xC0) & 0x2000), "watchdog keeps the handler on FAILED after a refused unwind");
    U.Sts |= STS_HSE;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HSE),
          "the connected handler still acknowledges fatal causes");
    FhSetContext(FH_CTX_WORK);
    FhPciWriteHook = NULL;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed &&
          !UHCP(Hc)->LineOpen && !(PciWord(0xC0) & 0x2000), "later NONE settles the refused unwind");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven");
    Finish();
    NoViolation();
}

/* Work and interrupt contexts, with neither half of OFF proven. */
static void TestIrqBothMasksOwed(void)
{
    int miss, reads;

    for (miss = 0; miss < 2; miss++) {
        Fresh(miss ? "0109 UHCI combined OFF with unreadable status" :
              "0109 UHCI combined OFF with ignored USBINTR mask");
        FillStart(RDCU_IRQ_LINE);
        CHECK(DoStart() == RDCU_OK, "started on the line");
        Host.PciFail = RDCU_E_IO;
        U.IntrMaskStuck = !miss;
        U.StsDeadOnce = miss;
        U.Sts |= STS_USBINT;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              Hc->Irq.Armed && U.Intr != 0 && (PciWord(0xC0) & 0x2000),
              "neither interrupt mask was proven");
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_USBINT),
              "both proofs lost: the handler claims and acknowledges USBINT");
        FhSetContext(FH_CTX_WORK);
        Host.PciFail = RDCU_OK;
        U.IntrMaskStuck = 0;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed &&
              !U.Intr && !(PciWord(0xC0) & 0x2000), "retry verifies both masks");
        U.Sts |= STS_USBINT | STS_HSE;
        reads = U.StsReads;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && U.StsReads == reads,
              "both proofs publish decline without USBSTS access");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven");
        Finish();
        NoViolation();
    }
}

/* Work and simulated interrupt/deferred contexts, with only PIRQ proven. */
static void TestIrqPIRQMasked(void)
{
    static const USHORT causes[] = {STS_USBINT, STS_HSE};
    int i, reads;

    for (i = 0; i < 2; i++) {
        Fresh(i ? "0109 UHCI PIRQ masked with fatal status" :
              "0109 UHCI PIRQ masked with transaction status");
        FillStart(RDCU_IRQ_LINE);
        CHECK(DoStart() == RDCU_OK, "started on the line");
        U.IntrMaskStuck = 1;
        U.Sts |= causes[i];
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              !(PciWord(0xC0) & 0x2000) && !UHCP(Hc)->LineOpen &&
              UHCP(Hc)->UseIrq && U.Intr != 0 && Hc->Irq.Armed,
              "PIRQ proved clear while USBINTR is still owed");
        reads = U.StsReads;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && U.StsReads == reads &&
              (U.Sts & causes[i]),
              "shared interrupt declines without reading USBSTS");
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        CHECK(!(U.Sts & causes[i]) && !!Hc->Failed == i,
              "poll acknowledges pending status and fails only on the fatal cause");
        FhSetContext(FH_CTX_WORK);
        CHECK(Hc->Irq.Armed && U.Intr != 0, "poll leaves USBINTR proof owed");
        U.IntrMaskStuck = 0;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed &&
              !U.Intr, "retry verifies USBINTR");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven");
        Finish();
        NoViolation();
    }
}

/* Work context, fake PCI write. Preserve PIRQ on a short write, or
   make a full write's LEGSUP read-back inaccessible. */
static void IrqTakeoverFault(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 len)
{
    (void)host;
    if (off == 0xC0 && len == 2) {
        PciSet(0xC0, 0xFFFF);
    }
}

/* Work context in the log sink. Count only this controller's takeover log. */
static void TakeoverLog(const char *Line)
{
    if (strstr(Line, Hc->Ops->Name) && strstr(Line, "PIRQ unproven after LEGSUP takeover")) {
        TakeoverLogs++;
        TakeoverContained = strstr(Line, "INTx contained by Interrupt Disable") != NULL;
    }
}

/* Work and interrupt contexts. Exercise both paths to proof after takeover. */
static void TestIrqTakeover(void)
{
    int fault, access;
    unsigned pci;

    for (fault = 0; fault < 3; fault++) {
        Fresh(fault == 0 ? "0109 UHCI refused polled takeover" :
              fault == 1 ? "0109 UHCI short polled takeover" : "0109 UHCI unreadable polled takeover");
        if (fault == 0) {
            TakeoverRefuse = 1;
        } else {
            Host.PciWriteLimit = fault == 1 ? 1 : 0;
            FhPciWriteHook = IrqTakeoverFault;
        }
        CHECK(DoStart() == RDCU_OK && Hc->Irq.Armed && (PciWord(0xC0) & 0x2000),
              "takeover left PIRQ unproven and a mask owed");
        TakeoverRefuse = 0;
        Host.PciWriteLimit = 0;
        FhPciWriteHook = NULL;
        CHECK(Host.IrqSyncCalls == 1, "polled takeover publishes its claim gate under exclusion");
        U.Sts |= STS_HSE;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HSE),
              "polled takeover claims and acknowledges HSE while PIRQ is unproven");
        FhSetContext(FH_CTX_WORK);
        pci = Host.PciWrites;
        if (fault != 1) {
            CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && Host.PciWrites == pci + 1,
                  "NONE verifies a polled takeover's owed mask");
        } else {
            CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stop proves halt and masks PIRQ");
        }
        U.Sts |= STS_HSE;
        access = U.IoOps;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && U.IoOps == access && (U.Sts & STS_HSE),
              "PIRQ proof makes the handler decline without reading USBSTS");
        FhSetContext(FH_CTX_WORK);
        if (fault != 1) {
            CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven after NONE");
        }
        CHECK(Host.PciWrites == pci + 1 && !Hc->Irq.Armed && !(PciWord(0xC0) & 0x2000),
              "exactly one later PCI_OFF settles takeover");
        Finish();
        NoViolation();
    }

    Fresh("0109 UHCI no handler and persistent takeover refusal");
    TakeoverRefuse = 1;
    TakeoverWrites = 0;
    TakeoverLogs = 0;
    UsbLogTap = TakeoverLog;
    CHECK(DoStart() == RDCU_OK && Hc->Irq.Armed && UHCP(Hc)->LineOpen &&
          !Hc->Irq.Live && (PciWord(0xC0) & 0x2000),
          "polled start remains running with unproven PIRQ and no handler");
    UsbLogTap = NULL;
    CHECK(TakeoverWrites == 3 && TakeoverLogs == 1,
          "three refused takeover writes produce one controller-specific log");
    CHECK(!Hc->IrqClaims && DoStop(RDCU_FALSE) == RDCU_TRUE && Hc->Irq.Armed &&
          TakeoverWrites == 4, "stop retries the mask even without a handler");
    TakeoverRefuse = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed,
          "last NONE settles the no-handler mask before close");
    Finish();
    NoViolation();

    Fresh("0109 UHCI polled takeover retries a transient refusal");
    Host.PciWriteNext = RDCU_E_IO;
    CHECK(DoStart() == RDCU_OK && !Hc->Irq.Armed && !(PciWord(0xC0) & 0x2000),
          "a later takeover write verifies PIRQ off");
    pci = Host.PciWrites;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Host.PciWrites == pci,
          "stop needs no PCI retry after takeover proves PIRQ off");
    Finish();
    NoViolation();

    Fresh("0109 UHCI polled takeover read-back proves clear despite refused write");
    PciSet(0xC0, 0x0010);
    Host.PciWriteNext = RDCU_E_IO;
    CHECK(DoStart() == RDCU_OK && !Hc->Irq.Armed && !(PciWord(0xC0) & 0x2000),
          "valid PIRQ-clear takeover read-back leaves no PCI mask owed");
    pci = Host.PciWrites;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Host.PciWrites == pci, "polled stop kept the proven-clear fast path");
    Finish();
    NoViolation();
}

/* Work context. A release ends access even while PCI still owes a mask. */
static void TestIrqReleased(void)
{
    unsigned pci, sync;
    int access;

    Fresh("0109 UHCI NONE after release");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    Host.PciFail = RDCU_E_IO;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Hc->Irq.Armed, "halt proven with PCI mask owed");
    Host.StopStep = 4;
    CloseRelease();
    CHECK(UHCP(Hc) == NULL, "register run released");
    pci = Host.PciWrites;
    sync = Host.IrqSyncCalls;
    access = U.IoOps;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_BUSY && Hc->Irq.Armed &&
          Host.PciWrites == pci && Host.IrqSyncCalls == sync && U.IoOps == access,
          "released NONE preserves the mask debt without hardware access or synchronization");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* Work, interrupt and deferred contexts on a connected line. */
static void TestIrqPollFail(void)
{
    unsigned sync;
    int mask;

    Fresh("0109 UHCI poll masks USBINTR");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    U.Sts |= STS_HSE;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE, "HSE published to the poll");
    sync = Host.IrqSyncCalls;
    mask = U.LogCount;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    CHECK(Hc->Failed && Hc->Irq.Armed && !U.Intr && Host.IrqSyncCalls == sync + 1 &&
          U.LogCount > mask && U.LogPort[mask] == UR_USBINTR && U.LogSync[mask],
          "poll failure masks USBINTR under exclusion with the controller lock held");
    U.Sts |= STS_USBINT;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && (U.Sts & STS_USBINT),
          "poll mask prevents claiming a shared interrupt for disabled USBINT");
    U.Sts |= STS_HCPE;
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HCPE) && (U.Sts & STS_USBINT),
          "poll mask leaves fatal service until PCI proof");
    FhSetContext(FH_CTX_WORK);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->Irq.Armed, "stop proves mask and halt");
    Finish();
    NoViolation();

    Fresh("0109 UHCI poll cannot read back USBINTR");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    U.Sts |= STS_HSE;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE, "HSE published to the poll");
    U.IntrReadMiss = 1;
    sync = Host.IrqSyncCalls;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    CHECK(Hc->Failed && Hc->Irq.Armed && !U.Intr && !U.IntrReadMiss &&
          Host.IrqSyncCalls == sync + 1 && UHCP(Hc)->UseIrq,
          "an unreadable failure mask preserves the transaction claim gate");
    U.Sts |= STS_USBINT;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_USBINT),
          "the handler still claims a transaction with the mask unproven");
    FhSetContext(FH_CTX_WORK);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->Irq.Armed, "stop proves mask and halt");
    Finish();
    NoViolation();
}

/* Work context. */
static void TestIrqReadbackAndBios(void)
{
    RDCU_U32 outcome;
    unsigned pci, sync;

    Fresh("0109 UHCI USBINTR mask read-back mismatch");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && U.Intr != 0, "started on the line");
    U.IntrMaskStuck = 1;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          U.IntrReadSync == 1 && U.Intr != 0 && UHCP(Hc)->UseIrq && Hc->Irq.Armed,
          "USBINTR read in exclusion and the mask is still owed");
    U.IntrMaskStuck = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && U.Intr == 0 && !Hc->Irq.Armed, "retry proved");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven");
    Finish();
    NoViolation();

    Fresh("0109 UHCI DOS line start and BIOS return");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && U.Intr && (PciWord(0xC0) & 0x2000), "started LINE");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !U.Intr &&
          !(PciWord(0xC0) & 0x2000), "DOS moves immediately to NONE");
    pci = Host.PciWrites;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Host.PciWrites == pci, "stop needs no PCI mask after NONE");
    sync = Host.IrqSyncCalls;
    Host.StopStep = 4;
    CloseRelease();
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NO_PROTOCOL &&
          (PciWord(0xC0) & 0x2000), "BIOS return restores firmware PIRQ after close and release");
    CHECK(Host.IrqSyncCalls == sync, "no IRQ sync after disconnect");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* Work context. Reject only LEGSUP OFF, leaving Command writable. */
static void IntxKeepPirq(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 n)
{
    (void)host;
    (void)n;
    if (off == 0xC0) {
        PciSet(0xC0, 0x2000);
    }
}

/* Work context. A successful PCI write may leave the bit set. */
static void IntxRejectClear(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 n)
{
    (void)n;
    if (off == 5) {
        host->Pci[5] |= 4;
    }
}

/* Work and interrupt contexts, with the fake's PCI Command model. */
static void TestIntxCommand(void)
{
    RDCU_BIOS_RECORD firmware;
    RDCU_U32 outcome;
    unsigned writes;
    int logs;

    Fresh("0109 Command LINE open and stop");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    PciSet(4, 0x0545);
    CHECK(DoStart() == RDCU_OK && PciWord(4) == 0x0145,
          "LINE clears the previous owner's Interrupt Disable bit only");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && PciWord(4) == 0x0545 &&
          Hc->IrqCommand.Implemented, "stop proves Interrupt Disable set");
    writes = Host.PciCommandHighWrites;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK &&
          Host.PciCommandHighWrites == writes + 1, "stopped LINE proves Command on each NONE");
    Finish();
    NoViolation();

    Fresh("0109 Command polled takeover already clear");
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    PciSet(4, 0x0405);
    CHECK(DoStart() == RDCU_OK && !Hc->Irq.Armed &&
          RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK &&
          DoStop(RDCU_FALSE) == RDCU_TRUE, "polled takeover and stop prove source masks");
    CloseRelease();
    PciSet(4, 0x0005); /* Model a config change after the controller stopped. */
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
          Host.PciCommandHighWrites == 0 && !(PciWord(4) & 0x0400),
          "proven polled takeover never writes Interrupt Disable");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("0109 Command clear read-back");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    PciSet(4, 0x0405);
    FhPciWriteHook = IntxRejectClear;
    CHECK(DoStart() == RDCU_E_FAILED && !U.Intr && !Hc->Irq.Live,
          "an accepted clear with a set read-back fails and unwinds start");
    Finish();
    NoViolation();

    Fresh("0109 Command alone contains polled takeover");
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    TakeoverRefuse = 1;
    TakeoverWrites = 0;
    TakeoverLogs = 0;
    UsbLogTap = TakeoverLog;
    CHECK(DoStart() == RDCU_OK && (PciWord(4) & 0x0400) && Hc->Irq.Armed &&
          UHCP(Hc)->LineOpen, "polled takeover keeps the fatal gate with PIRQ owed");
    U.Sts |= STS_HSE;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HSE),
          "polled takeover can claim a fatal interrupt despite Command proof");
    FhSetContext(FH_CTX_WORK);
    CHECK(TakeoverWrites == 3 && TakeoverLogs == 1 && TakeoverContained,
          "three refused LEGSUP attempts precede Command containment and one takeover log");
    UsbLogTap = NULL;
    TakeoverRefuse = 0;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "polled takeover halted");
    Finish();
    NoViolation();

    Fresh("0109 Command DOS hand-back");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    PciSet(4, 0x0145);
    memset(&firmware, 0, sizeof(firmware));
    firmware.Size = sizeof(firmware);
    firmware.Version = RDCU_CONTRACT_VERSION;
    firmware.Id = Start.Id;
    firmware.Owed = 1;
    firmware.CmdValid = 1;
    firmware.PciCmd = 0x0141;
    firmware.Legsup = 0x2010;
    Start.Firmware = &firmware;
    CHECK(DoStart() == RDCU_OK && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK &&
          PciWord(4) == 0x0545, "DOS LINE to NONE contains INTx");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "DOS stop proves halt");
    CloseRelease();
    CHECK(PciWord(4) == 0x0145, "release restores saved bit 10 and leaves bits 0-2 as read");
    PciSet(4, 0x0545); /* Inject a set bit to exercise the hand-back restore separately. */
    writes = Host.PciCommandWrites;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NO_PROTOCOL &&
          PciWord(4) == 0x0141 && (PciWord(0xC0) & 0x2000),
          "DOS BIOS return restores Command and firmware PIRQ");
    CHECK(Host.PciCommandWrites == writes + 2 &&
          FhPciCommandAt(&Host, writes, 4, 1, 0x41) &&
          FhPciCommandAt(&Host, writes + 1, 5, 1, 1),
          "UHCI hand-back writes the low byte before restoring bit 10");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("0109 Command start sample");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    Start.PciCommand = 0x0405;
    CHECK(DoStart() == RDCU_OK && DoStop(RDCU_FALSE) == RDCU_TRUE,
          "start and stop with a discovery value different from the start sample");
    CloseRelease();
    CHECK(PciWord(4) == 0x0005, "release restores the start sample without a given firmware record");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("0109 Command given firmware value");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    firmware.PciCmd = 0x0405;
    Start.Firmware = &firmware;
    CHECK(DoStart() == RDCU_OK && !(PciWord(4) & 0x0400) &&
          DoStop(RDCU_FALSE) == RDCU_TRUE, "given firmware gate does not block LINE");
    CloseRelease();
    CHECK(PciWord(4) == 0x0405, "release prefers the given firmware bit over the start sample");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("0109 Command absent on a pre-2.3 function");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    CHECK(DoStart() == RDCU_OK && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK &&
          !(PciWord(4) & 0x0400) && !Hc->IrqCommand.Implemented && !Hc->Irq.Armed,
          "reserved bit reading zero does not fail source masking");
    FhPciWriteHook = IntxKeepPirq;
    PciSet(0xC0, 0x2000);
    U.IntrMaskStuck = 1;
    U.Intr = 1;
    logs = FhLogLines;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          strstr(FhLogLast, "Interrupt Disable not implemented") &&
          strstr(FhLogLast, "LEGSUP") && strstr(FhLogLast, "registers") &&
          strstr(FhLogLast, Hc->Ops->Name) && FhLogLines == logs + 1,
          "reserved bit and failed source proofs are logged");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && FhLogLines == logs + 1,
          "retries log the owed mask once");
    FhPciWriteHook = NULL;
    U.IntrMaskStuck = 0;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven without Command bit");
    Finish();
    NoViolation();

    Fresh("0109 Command contains refused LEGSUP");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK, "started on LINE");
    FhPciWriteHook = IntxKeepPirq;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && Hc->Irq.Armed &&
          (PciWord(4) & 0x0400) && (PciWord(0xC0) & 0x2000),
          "NONE reports owed LEGSUP even with bit 10 applied");
    U.Sts |= STS_USBINT | STS_HSE;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HSE) && (U.Sts & STS_USBINT),
          "Command proof keeps UHCI fatal-only claims when PIRQ is owed");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_FAILED && (PciWord(4) & 0x0400),
          "LINE refuses to expose an owed source behind Command");
    Host.PciIntxWriteFail = RDCU_E_BUSY;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_FAILED && (PciWord(4) & 0x0400) &&
          RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_FAILED && (PciWord(4) & 0x0400),
          "LINE cannot reopen a contained source with an unproven mask");
    Host.PciIntxWriteFail = RDCU_OK;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven with LEGSUP owed");
    CloseRelease();
    CHECK((PciWord(4) & 0x0400) && strstr(FhLogLast, "at release"),
          "release keeps and logs the gate when LEGSUP is owed");
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_REFUSED && (PciWord(4) & 0x0400),
          "BIOS return refuses to reopen INTx with PIRQ unproven");
    FhPciWriteHook = NULL;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && !(PciWord(4) & 0x0400),
          "BIOS return reopens INTx after obtaining source proof");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("0109 Command cannot prove a failed write");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK, "started on LINE");
    FhPciWriteHook = IntxKeepPirq;
    Host.PciIntxWriteFail = RDCU_E_BUSY;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          UHCP(Hc)->LineOpen && Hc->Irq.Armed &&
          strstr(FhLogLast, "Command write refused"),
          "Command write failure leaves refused LEGSUP deciding containment");
    FhPciWriteHook = NULL;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed,
          "the same Command failure does not block verified source masks");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "halt proven");
    Finish();
    NoViolation();

    Fresh("0109 Command MESSAGE switch-on");
    FillStart(RDCU_IRQ_MESSAGE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    PciSet(4, 0x0405);
    CHECK(DoStart() == RDCU_OK && (PciWord(4) & 0x0400), "MESSAGE start preserves bit 10");
    writes = Host.PciCommandHighWrites;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK &&
          Host.PciCommandHighWrites == writes + 1, "MESSAGE quiesce writes Command and proves the source mask");
    writes = Host.PciWrites;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_MESSAGE) == RDCU_OK &&
          Host.PciWrites == writes + 1 && (PciWord(4) & 0x0400),
          "MESSAGE switch-on writes LEGSUP alone");
    U.IntrMaskStuck = 1;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && Hc->Irq.Armed,
          "bit 10 cannot contain an owed MESSAGE register mask");
    U.IntrMaskStuck = 0;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "MESSAGE halted");
    Finish();
    NoViolation();
}


/* Work and interrupt contexts. The same object can start again after release. */
static void TestIntxRestart(void)
{
    Fresh("0109 UHCI restart after an owed Command restore");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Start.PciCommandValid = RDCU_FALSE;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK, "the first run opens the line");
    FhPciWriteHook = IntxKeepPirq;
    U.IntrMaskStuck = 1;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && Hc->Irq.Armed &&
          (PciWord(4) & 0x0400) && U.Intr && UHCP(Hc)->LineOpen && UHCP(Hc)->UseIrq &&
          strstr(FhLogLast, "PCI Command bit 10 applied, source mask owed"),
          "NONE reports owed source masks and keeps both claim gates with bit 10 applied");
    U.Sts |= STS_USBINT;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_USBINT),
          "Command proof keeps UHCI transaction claims when both source masks are owed");
    U.IntrMaskStuck = 0;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "the first run halts with PIRQ owed");
    CloseRelease();
    CHECK((PciWord(4) & 0x0400) != 0, "the first release leaves Interrupt Disable set");

    FhPciWriteHook = NULL;
    CHECK(DoStart() == RDCU_OK && !(PciWord(4) & 0x0400) &&
          DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->Irq.Armed,
          "the second run opens the line and proves both source masks at stop");
    CloseRelease();
    CHECK(!(PciWord(4) & 0x0400), "the second release restores the original clear bit");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* Work context. Match the pre-grant PCI Command trace with the host's gate set. */
static void TestLegacyCommandTrace(void)
{
    RDCU_U32 outcome;

    Fresh("0109 UHCI legacy Command write sequence");
    FillStart(RDCU_IRQ_LINE);
    Host.PciIntxReserved = RDCU_FALSE;
    Start.PciCommand = 1;
    PciSet(4, 0x0545);
    CHECK(DoStart() == RDCU_OK && Host.PciCommandWrites == 2 &&
          FhPciCommandAt(&Host, 0, 4, 2, 0x0541) &&
          FhPciCommandAt(&Host, 1, 4, 2, 0x0545),
          "UHCI legacy start writes the two original Command words");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Host.PciCommandWrites == 2,
          "UHCI legacy stop leaves Command alone");
    CloseRelease();
    CHECK(Host.PciCommandWrites == 2, "UHCI legacy release leaves Command alone");
    U.ResetStuck = 1;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_TIMEOUT &&
          outcome == RDCU_BIOS_RESET_FAILED && Host.PciCommandWrites == 3 &&
          FhPciCommandAt(&Host, 2, 4, 2, 0x0541),
          "UHCI legacy reset failure writes the original BME-clear word");
    U.ResetStuck = 0;
    PciSet(4, 0x0545);
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
          outcome == RDCU_BIOS_NO_PROTOCOL && Host.PciCommandWrites == 4 &&
          FhPciCommandAt(&Host, 3, 4, 2, 0x0541),
          "UHCI legacy hand-back writes the original decode and BME word");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* Work context in the fake PCI write. */
static void KeepBusMaster(RDCU_HOST *HostArg, RDCU_U32 Offset, RDCU_U32 Length)
{
    (void)Length;
    if (Offset == 4) {
        HostArg->Pci[4] |= 4;
    }
}

/* Work context after disconnect. */
static void TestBiosTimeoutBusMaster(void)
{
    RDCU_U32 outcome;
    unsigned writes, pci;
    int fault;

    for (fault = 0; fault < 4; fault++) {
        Fresh("0109 UHCI reset-timeout bus-master write");
        Host.PciIntxReserved = RDCU_FALSE;
        PciSet(4, 0x0545);
        CHECK(DoStart() == RDCU_OK && DoStop(RDCU_FALSE) == RDCU_TRUE,
              "UHCI started and halted");
        CloseRelease();
        U.ResetStuck = 1;
        Host.PciWriteNext = fault == 0 ? RDCU_E_IO :
                           fault == 1 ? RDCU_OK : RDCU_E_PCI_UNCOUNTED;
        Host.PciWriteLimit = fault == 1 ? 1 : 0;
        if (fault == 2) {
            FhPciWriteHook = KeepBusMaster;
        }
        writes = Host.PciCommandWrites;
        pci = Host.PciWrites;
        FhLogLast[0] = 0;
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_TIMEOUT &&
              outcome == RDCU_BIOS_RESET_FAILED && Hc->Bios.Owed &&
              Host.PciWrites == pci + 1 && FhPciCommandAt(&Host, writes, 4, 2, 0x0541),
              "UHCI reset timeout keeps the outcome and exact BME-only write");
        CHECK((strstr(FhLogLast, "bus-master disable write failed") != NULL) == (fault != 3) &&
              PciWord(4) == ((fault == 0 || fault == 2) ? 0x0545 : 0x0541),
              "UHCI reset timeout logs refused, short and unverified BME writes");
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }
}

/* Work context. The legacy bus-master entry reports an actual write failure. */
static void TestBusMasterWriteFailure(void)
{
    Fresh("0109 UHCI bus-master write failure");
    Host.PciWriteNext = RDCU_E_IO;
    UhciBusMaster(Hc, FALSE);
    CHECK(PciWord(4) == 5 && strstr(FhLogLast, "bus-master disable write failed"),
          "UHCI logs a failed Command write");
    Finish();
    NoViolation();
}

/* Work and interrupt contexts with the host retaining its shared-line gate. */
static void TestIntxHostOwned(void)
{
    RDCU_U32 outcome;

    Fresh("0109 UHCI host-owned Command");
    FillStart(RDCU_IRQ_LINE);
    Host.PciIntxReserved = RDCU_FALSE;
    Start.PciCommand = 0x0001; /* The firmware had bus mastering off. */
    PciSet(4, 0x0441);
    CHECK(DoStart() == RDCU_OK && (PciWord(4) & 0x0400) &&
          Host.PciCommandHighWrites == 0, "no-cap UHCI start leaves the host gate untouched");
    FhPciWriteHook = IntxKeepPirq;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && Hc->Irq.Armed &&
          UHCP(Hc)->LineOpen && Host.PciCommandHighWrites == 0,
          "no-cap refused LEGSUP fails NONE despite the host gate");
    FhPciWriteHook = NULL;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK &&
          RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK &&
          Host.PciCommandHighWrites == 0, "no-cap UHCI can switch after source proof");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && Host.PciCommandHighWrites == 0,
          "no-cap UHCI stop leaves the host gate untouched");
    CloseRelease();
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NO_PROTOCOL &&
          PciWord(4) == 0x0441 && Host.PciCommandHighWrites == 0,
          "no-cap UHCI release and BIOS return leave the host gate untouched");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("0109 UHCI host-owned failed LINE start");
    FillStart(RDCU_IRQ_LINE);
    Host.PciIntxReserved = RDCU_FALSE;
    PciSet(4, 0x0405);
    FhPciWriteHook = IrqFailStartOn;
    CHECK(DoStart() == RDCU_E_IO && !Hc->Irq.Live && Host.PciCommandHighWrites == 0,
          "no-cap failed start unwinds the source without writing Command high");
    Finish();
    NoViolation();

    Fresh("0109 UHCI host-owned polled takeover with PIRQ owed");
    Host.PciIntxReserved = RDCU_FALSE;
    FhPciWriteHook = IntxKeepPirq;
    CHECK(DoStart() == RDCU_OK && Hc->Irq.Armed && UHCP(Hc)->LineOpen &&
          Host.PciCommandHighWrites == 0, "no-cap polled takeover keeps fatal claims");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED,
          "no-cap polled takeover still owes LEGSUP");
    FhPciWriteHook = NULL;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "polled takeover halted after LEGSUP retry");
    Finish();
    CHECK(Host.PciCommandHighWrites == 0, "no-cap polled takeover never writes Interrupt Disable");
    NoViolation();
}

/* Work context, with the model's line connected before start. */
static void WatchStart(const char *Name)
{
    Fresh(Name);
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && Hc->Irq.Live, "started on the line");
}

/* Work context after the model's IRQ scenario. */
static void WatchFinish(void)
{
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "watch case stopped");
    Finish();
    NoViolation();
}

/* Model injection in work or simulated interrupt context. */
static void WatchPending(void)
{
    U.Sts |= STS_USBINT;
}

/* Model injection in work or simulated interrupt context. */
static void WatchCause(void)
{
    WatchPending();
}

/* Work context, after a look or a deferred pass. */
static int WatchPendingSet(void)
{
    return (U.Sts & STS_USBINT) != 0;
}

/* Work context, after a delivery attempt. */
static int WatchMasked(void)
{
    return !U.Intr && !(PciWord(0xC0) & 0x2000) && !UHCP(Hc)->LineOpen;
}

/* Work context, reads only the model's OFF trace. */
static unsigned WatchMaskWrites(void)
{
    unsigned count = 0;
    int i;
    for (i = 0; i < U.LogCount; i++) {
        if (U.LogPort[i] == UR_USBINTR && U.LogVal[i] == 0) {
            count++;
        }
    }
    return count;
}

#include "irq_watch_cases.h"

USB_XFER *FhArmHub(USB_DEV *Dev, struct _HUB **Hub);
int FhHubStatusEnded(const struct _HUB *Hub);

/* Work context, except for the ordinary deferred drain between stop and close. */
static void TestReleaseHubLifecycle(void)
{
    int kept;
    int dma;
    USB_DEV *dev;
    USB_XFER *x;
    USB_PIPE *pipe;
    UQH *qh;
    struct _HUB *hub;

    for (kept = 0; kept < 2; kept++) {
        WatchStart(kept ? "0109 referenced hub retained through deferred drain" :
                          "0109 referenced hub reaped by deferred drain");
        dev = Attach();
        x = dev != NULL ? FhArmHub(dev, &hub) : NULL;
        CHECK(x != NULL && x->Busy, "hub status transfer is active");
        if (x == NULL) {
            WatchFinish();
            continue;
        }
        pipe = x->Pipe;
        qh = (UQH *)pipe->HcPriv;
        CHECK(qh != NULL && qh->Linked && qh->Pipe == pipe && qh->Used == 1,
              "the live periodic schedule references the hub's pipe");
        U.HaltNever = kept;
        CHECK(DoStop(RDCU_FALSE) == (kept ? RDCU_FALSE : RDCU_TRUE),
              "stop returns the model's halt proof");
        CHECK(Hc->HubsSpent == hub && Hc->DoneHead == x && !x->Busy &&
              !Hc->RootDev[1], "stop detached the hub and queued its status completion");
        dma = FhDmaLive;
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        FhSetContext(FH_CTX_WORK);
        CHECK(Hc->DoneHead == NULL, "normal deferred drain ran the queued completion");
        if (kept) {
            CHECK(Hc->HubsSpent == hub && FhHubStatusEnded(hub) &&
                  qh != NULL && qh->Linked && qh->Pipe == pipe,
                  "deferred drain retains the hub named by the unproven schedule");
        } else {
            CHECK(Hc->HubsSpent == NULL, "normal deferred drain reaps the detached hub before close");
        }
        CloseRelease();
        if (kept) {
            CHECK(Hc->HubsSpent == hub && Host.DmaKept == 1 && FhDmaLive == dma,
                  "release retains the referenced hub and its live DMA");
        } else {
            CHECK(FhDmaLive == 0 && Host.KeptDoneCount == 1,
                  "ordinary release returns DMA after the deferred hub reap");
        }
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }
}

/* Work context, release after successful stop and close. */
static void TestReleaseProof(void)
{
    int mode;
    int dma;
    struct _HUB *hub;
    ULONG frees;

    for (mode = 0; mode < 3; mode++) {
        WatchStart(mode == 0 ? "0109 release with halt proof" :
                   mode == 1 ? "0109 release loses halt proof" :
                               "0109 release has a nonempty schedule");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "stop proved the halt");
        RdcuCtlClose(Ctl);
        hub = FhSpentHub(Hc);
        CHECK(hub != NULL, "detached hub queued for reaping");
        dma = FhDmaLive;
        frees = DmaFrees;
        if (mode == 1) {
            U.Halted = 0;
            U.HaltNever = 1;
        } else if (mode == 2) {
            UHCP(Hc)->Skel[0].Next = &UHCP(Hc)->Skel[1];
        }
        ReleaseFreeKeptDone = -1;
        RdcuCtlRelease(Ctl);
        CHECK(Host.KeptDoneCount == 1, "release ends kept notices once");
        if (mode == 0) {
            CHECK(!Hc->DmaKept && Host.DmaKept == 0 && !Hc->HubsSpent &&
                  !FhDmaLive && DmaFrees > frees,
                  "ordinary release returns hubs and DMA");
            CHECK(ReleaseFreeKeptDone == 1, "kept end notice precedes the first private DMA free");
        } else {
            CHECK(Hc->DmaKept && Host.DmaKept == 1 && Hc->HubsSpent == hub &&
                  FhDmaLive == dma && DmaFrees == frees, "release refusal keeps the hub and DMA with one notice");
            UsbCtlTell(Hc);
            CHECK(Host.DmaKept == 1, "keep notice stays once-only");
            Host.Cancel = RDCU_CANCEL_NONE;
            CHECK(DoStart() == RDCU_E_FAILED, "controller cannot start again");
        }
        if (mode != 0 && Hc->HubsSpent == hub) {
            Hc->HubsSpent = NULL;
            FhFreeSpentHub(hub);
        }
        ReleaseFreeKeptDone = 0;
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }
}

/* Work context, including an incomplete watchdog PCI mask and its retry. */
static void TestWatchPciRetry(void)
{
    int first;
    int logs;

    WatchStart("0109 watchdog register mask precedes PCI OFF");
    WatchLook(0);
    WatchPending();
    WatchLook(100);
    WatchLook(200);
    first = U.LogCount;
    logs = FhLogLines;
    Host.PciWriteNext = RDCU_E_IO;
    WatchLook(300);
    CHECK(U.LogCount > first && U.LogPort[first] == UR_USBINTR &&
          U.LogVal[first] == 0 && U.LogSync[first] && (U.LogLegsup[first] & 0x2000),
          "watchdog proves register OFF while PIRQ is still enabled");
    CHECK(!U.Intr && (PciWord(0xC0) & 0x2000) && Hc->Irq.Armed &&
          UHCP(Hc)->LineOpen && !UHCP(Hc)->UseIrq,
          "failed PCI mask is owed and keeps fatal-only eligibility");
    CHECK(!Hc->Irq.Live && Hc->Irq.Fallback == USB_IRQ_UNROUTED &&
          Host.DeliveryPolled == 1, "register proof publishes fallback despite PCI failure");
    CHECK(FhLogLines == logs + 1 && strstr(FhLogLast, Hc->Ops->Name) &&
          strstr(FhLogLast, "cannot quiesce interrupts (PCI") && strstr(FhLogLast, "registers 0"),
          "partial fallback logs the controller and PCI failure once");
    WatchLook(400);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->Irq.Armed && WatchMasked() &&
          Host.DeliveryPolled == 1, "stop settles the owed PCI mask without another notice");
    Finish();
    NoViolation();
}

static int WatchCommandMaskLogs;

/* Work context in the log sink. Count owed-mask logs separately from fallback. */
static void WatchCommandMaskLog(const char *Line)
{
    if (strstr(Line, Hc->Ops->Name) && strstr(Line, "PCI Command bit 10 applied, source mask owed")) {
        WatchCommandMaskLogs++;
    }
}

/* Work context, using the Command gate when the watchdog's PIRQ mask fails. */
static void TestWatchCommandPciRetry(void)
{
    Fresh("0109 watchdog Command contains refused LEGSUP");
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK && Hc->Irq.Live, "started on the line");
    WatchLook(0);
    WatchPending();
    WatchLook(100);
    WatchLook(200);
    WatchCommandMaskLogs = 0;
    UsbLogTap = WatchCommandMaskLog;
    Host.PciWriteNext = RDCU_E_IO;
    WatchLook(300);
    UsbLogTap = NULL;
    CHECK(!U.Intr && (PciWord(0xC0) & 0x2000) && (PciWord(4) & 0x0400) &&
          Hc->Irq.Armed && UHCP(Hc)->LineOpen && !UHCP(Hc)->UseIrq,
          "watchdog Command proof keeps fatal claims with PIRQ still owed");
    CHECK(!Hc->Irq.Live && Hc->Irq.Fallback == USB_IRQ_UNROUTED &&
          Host.DeliveryPolled == 1 && WatchCommandMaskLogs == 1,
          "register proof publishes once and logs the owed PCI mask");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed &&
          Host.DeliveryPolled == 1, "NONE settles the owed PIRQ without another notice");
    WatchFinish();
}

/* Simulated asynchronous cancellation after the register OFF callback. */
static void WatchCancelAfterPending(RDCU_HOST *HostArg)
{
    if (HostArg->IrqSyncCalls == WatchOffCall) {
        WatchCancelAfterSync(HostArg);
    }
}

/* Work context, including stop with the cancel word still set. */
static void TestWatchPciCancel(void)
{
    unsigned pci;

    WatchStart("0109 watchdog cancellation between UHCI masks");
    WatchLook(0);
    WatchPending();
    WatchLook(100);
    WatchLook(200);
    pci = Host.PciWrites;
    WatchOffCall = Host.IrqSyncCalls + 2;
    FhAfterIrqSync = WatchCancelAfterPending;
    WatchLook(300);
    CHECK(Host.Cancel == RDCU_CANCEL_STOPPING && !U.Intr && !Hc->Irq.Live &&
          (PciWord(0xC0) & 0x2000) && UHCP(Hc)->LineOpen &&
          Hc->Irq.Armed && Host.PciWrites == pci && Host.DeliveryPolled == 0,
          "cancel after register OFF leaves PIRQ and its fatal gate owed");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && WatchMasked() &&
          !Hc->Irq.Armed && Host.DeliveryPolled == 0,
          "stop settles PIRQ after watchdog cancellation");
    Finish();
    NoViolation();
}

/* Work, deferred and interrupt contexts with a residual fatal source. */
static void TestFatalPollRace(void)
{
    int inject;
    int logs;

    for (inject = 0; inject <= 1; inject++) {
        Fresh("0109 fatal acknowledgement ownership");
        FillStart(RDCU_IRQ_LINE);
        CHECK(DoStart() == RDCU_OK, "started on LINE");
        Host.PciWriteNext = RDCU_E_IO;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              UHCP(Hc)->LineOpen && !UHCP(Hc)->UseIrq,
              "ISR can still claim HSE with PIRQ owed");
        U.Sts |= STS_HSE;
        HseAcks = 0;
        PollHseClaimed = RDCU_FALSE;
        PollHseInterrupt = inject;
        logs = FhLogLines;
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        RdcuCtlDeferred(Ctl);
        CHECK(!PollHseInterrupt && PollHseClaimed == (RDCU_BOOL)inject,
              "injected ISR claims fatal cause after the poll snapshot");
        CHECK(HseAcks == 1 && !(U.Sts & STS_HSE) && Hc->Failed &&
              FhLogLines == logs + 1 && strstr(FhLogLast, "controller failed"),
              "HSE acknowledged once and controller failed once");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "UHCI halted");
        Finish();
        NoViolation();
    }
}

int main(void)
{
    TestContractWatch();
    TestWatchPciCancel();
    TestReleaseHubLifecycle();
    TestReleaseProof();
    TestWatchPciRetry();
    TestWatchCommandPciRetry();
    TestIrqQuiesce();
    TestIrqFailedStart();
    TestIrqPersistentStop();
    TestIrqRestoreFailure();
    TestIrqBothMasksOwed();
    TestIrqPIRQMasked();
    TestIrqPciResults();
    TestIrqFatalOff();
    TestIrqTakeover();
    TestIrqReleased();
    TestIrqPollFail();
    TestFatalPollRace();
    TestIrqReadbackAndBios();
    TestIntxCommand();
    TestIntxRestart();
    TestLegacyCommandTrace();
    TestBusMasterWriteFailure();
    TestBiosTimeoutBusMaster();
    TestIntxHostOwned();
    TestClientControlLimit();
    TestBatchWait(0);
    TestBatchWait(1);
    TestBatchError(TD_STALLED | TD_CRCTO, USB_ERR_IO, "CRC/timeout in a later UHCI batch");
    TestBatchError(TD_STALLED, USB_ERR_STALL, "STALL in a later UHCI batch");
    TestLargeConfig(2048, 2048, 0);   /* 256 packets */
    TestLargeConfig(2056, 2056, 1);   /* 257 packets */
    TestLargeConfig(65535, 65535, 31);
    TestLargeConfig(65535, 2453, 2);
    /* the log's part: the identity, no notes (design record 0060, step 2a) */
    CHECK(RdcuCoreUhci.LogEntries == USB_LOGX_ENTRIES && RdcuCoreUhci.LogPart == UhciCtlLogPart &&
              RdcuCoreUhci.LogClear == UsbCtlLogClear,
          "the table names the part: identity, counters, ports, and the counting clear (record 0072)");
    TestFirmwareRecord();
    TestCreate();
    TestStart();
    TestStepFails();
    TestStartCancelled(RDCU_CANCEL_STOPPING, RDCU_E_CANCELLED);
    TestStartCancelled(RDCU_CANCEL_GONE, RDCU_E_GONE);
    TestStartSleep(2, RDCU_CANCEL_STOPPING);
    TestStartSleep(2, RDCU_CANCEL_GONE);
    TestStartSleep(3, RDCU_CANCEL_STOPPING);
    TestStartSleep(3, RDCU_CANCEL_GONE);
    TestEnumerate();
    TestControlCancelled(RDCU_CANCEL_STOPPING, USB_ERR_ABORTED);
    TestControlCancelled(RDCU_CANCEL_GONE, USB_ERR_NODEV);
    TestRWait(0);
    TestRWait(1);
    TestRWait(2);
    TestResetCancelled(0, RDCU_CANCEL_STOPPING, USB_ERR_ABORTED);
    TestResetCancelled(0, RDCU_CANCEL_GONE, USB_ERR_NODEV);
    TestResetCancelled(1, RDCU_CANCEL_STOPPING, USB_ERR_ABORTED);
    TestResetCancelled(2, RDCU_CANCEL_GONE, USB_ERR_NODEV);
    TestPending(STS_HSE, "the pending word: a host system error, a process error published in the poll's take",
                "host system error and process error", NULL);
    TestPending(STS_HCPE, "the pending word: a process error", "process error", "host system error");
    TestStopProven();
    TestStopUnproven();
    TestStopLate();
    TestStopGone();
    TestHalt();
    TestHaltSecond(0);
    TestHaltSecond(1);
    TestTwoStarts();
    TestResetUnderLock();
    TestBiosReturn();
    TestStubs();
    TestIsoSlice();
    TestCancelOne();
    if (Fails == 0) {
        printf("test_uhci_ct: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_uhci_ct: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
