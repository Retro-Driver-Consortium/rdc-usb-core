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
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"
#include "qfake_uhci.h"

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

static void (*BeforeWakeDevices)(void);
static void WakeDevices(USB_HC *Hc);

#define UsbCtlWakeDevices WakeDevices
#include "../../src/uhci/hcuhci.c"
#undef UsbCtlWakeDevices

/* Run the competing halt before the shared layer clears the sleep marks. */
static void WakeDevices(USB_HC *Hc)
{
    if (BeforeWakeDevices != NULL) {
        BeforeWakeDevices();
    }
    UsbCtlWakeDevices(Hc);
}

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
    int         ResetStuck;     /* HCRESET remains set */
    ULONG       ResetAt, ResetLastRead, ResetClearMs;
    RDCU_U32    ResetSettleUs, ResetWallAt, ResetObservedUs;
    int         ResetSleepAt, ResetSleeps;
    unsigned    ResetStallAt, ResetStalls;
    int         ResetWriteEnd;
    int         Sticky;         /* writes that clear Run/Stop ignored, then obeyed */
    int         HaltAfter;      /* HCHalted set only after this many reads of USBSTS after the clearing */
    int         Dead;
    int         Plugged;        /* port 1 */
    int         IoOps;          /* every access */
    int         StsReads;
    int         IntrMaskStuck, IntrReadSync, IntrReadMiss;
    USHORT      IntrMaskKeep;
    int         PowerTest, MaskWritten, MaskProven, MaskAfterMarks;
    UCHAR       Sof;
    USHORT      RestartFrame;
    ULONG       RestartBase;
    int         FrameBaseWrites, RestartBaseWrites;
    ULONG       ResumeStarted, ResumeEnded, GlobalResumeMs, FirstScheduleMs;
    int         FailIrqOn, FailUnwind, UnwindOff;
    unsigned    PciAtOn;
    int         CmdWrites;
    int         PortWrites;
    int         Hold;           /* control transfers left unanswered */
    int         CancelInReset;  /* the cancel word set while port 1 signals reset */
    int         CancelInEnable; /* ... once port 1 is enabled */
    int         EnableOnReset;  /* the port enabled as its reset ends */
    void      (*OnCommandRead)(void);
    int         ResumeStatusMiss;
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
        if (U.Cmd & CMD_HCRESET) {
            U.ResetLastRead = RdcuSvcClockMs() - U.ResetAt;
            if ((U.ResetClearMs && U.ResetLastRead >= U.ResetClearMs) ||
                (U.ResetSettleUs && FhWallUs() - U.ResetWallAt >= U.ResetSettleUs)) {
                U.ResetObservedUs = FhWallUs() - U.ResetWallAt;
                U.ResetSleeps = Host.Sleeps - U.ResetSleepAt;
                U.ResetStalls = FhStalls - U.ResetStallAt;
                U.Cmd &= (USHORT)~CMD_HCRESET;
            }
        }
        if (U.OnCommandRead != NULL) {
            void (*f)(void) = U.OnCommandRead;
            U.OnCommandRead = NULL;
            f();
        }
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
        if (FhIrqSyncDepth && U.ResumeStatusMiss) {
            U.ResumeStatusMiss = 0;
            return 0xFFFFUL;
        }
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
        if (U.PowerTest && U.MaskWritten && U.Intr == 0 && FhIrqSyncDepth && FhCtlHeld()) {
            U.MaskWritten = 0;
            if (Hc->Sleeping) {
                U.MaskAfterMarks++;
            } else {
                U.MaskProven++;
            }
        }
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
    case UR_SOFMOD:
        return U.Sof;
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
            U.ResetAt = RdcuSvcClockMs();
            U.ResetWallAt = FhWallUs();
            U.ResetSleepAt = Host.Sleeps;
            U.ResetStallAt = FhStalls;
            U.ResetWriteEnd = U.LogCount;
            U.Cmd = (U.ResetStuck || U.ResetClearMs || U.ResetSettleUs) ? CMD_HCRESET : 0;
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
        if (U.PowerTest && (v & CMD_FGR) && !(U.Cmd & CMD_FGR)) {
            U.ResumeStarted = RdcuSvcClockMs();
        }
        if (U.PowerTest && !(v & CMD_FGR) && (U.Cmd & CMD_FGR)) {
            U.ResumeEnded = RdcuSvcClockMs();
            U.GlobalResumeMs = U.ResumeEnded - U.ResumeStarted;
        }
        if (U.PowerTest && (v & CMD_RS) && !(U.Cmd & CMD_RS)) {
            U.RestartFrame = U.Frnum;
            U.RestartBase = U.Frbase;
            U.RestartBaseWrites = U.FrameBaseWrites;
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
        if (U.PowerTest && v == 0) U.MaskWritten = 1;
        if (v != 0 || !U.IntrMaskStuck) {
            U.Intr = (USHORT)(v == 0 ? U.Intr & U.IntrMaskKeep : v);
        }
        break;
    case UR_FRNUM:
        U.Frnum = v;
        break;
    case UR_FRBASE:
        U.FrameBaseWrites++;
        U.Frbase = value;
        break;
    case UR_SOFMOD:
        U.Sof = (UCHAR)v;
        break;
    case UR_PORTSC(1):
    case UR_PORTSC(2):
        {
            USHORT *p = &U.Port[(off - UR_PORTSC(1)) / 2];
            U.PortWrites++;
            *p = (USHORT)((*p & ~((v & PORT_RWC) | PORT_SUSP | PORT_RD)) | (v & (PORT_SUSP | PORT_RD)));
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
static int PauseBetweenBatches, LeaveBetweenBatches, WritebackSeen, FailInUnlink;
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

    if (U.PowerTest && U.ResumeEnded && (U.Cmd & CMD_RS) && !U.FirstScheduleMs &&
        u != NULL && U.Frbase == u->FramesPhys && u->Frames[U.Frnum & 1023] != LINK_T) {
        U.FirstScheduleMs = RdcuSvcClockMs();
    }
    if (u == NULL || U.Hold || !(U.Cmd & CMD_RS) || U.Halted ||
        (U.PowerTest && (U.Frbase != u->FramesPhys || u->Frames[U.Frnum & 1023] == LINK_T))) {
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
    if (PausedQh != NULL && PausedQh->Cancelling && !PausedQh->Linked && FailInUnlink) {
        U.Sts |= STS_HSE; /* the poll below fails the controller inside the unlink */
        FailInUnlink = 0;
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
    Settings[RDCU_SET_XHCI_EXTENDED_TBC].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT;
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
static UCHAR CoLargeBuf[CO_MAX][UHCI_MAX_XFER];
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

static int CoSubmitBytes(int I, USB_PIPE *P, ULONG Len)
{
    memset(&CoReq[I], 0, sizeof(CoReq[I]));
    CoReq[I].Pipe = (RDCU_PIPE *)(void *)P;
    CoReq[I].Buffer = Len > sizeof(CoBuf[I]) ? CoLargeBuf[I] : CoBuf[I];
    CoReq[I].Length = Len;
    CoReq[I].Direction = P->DirIn ? RDCU_DIR_IN : RDCU_DIR_OUT;
    CoDone[I] = 0;
    CoStatus[I] = 0;
    CoOrder[I] = 0;
    memset(&Cox[I], 0, sizeof(Cox[I]));
    Cox[I].Pipe = P;
    Cox[I].Buf = CoReq[I].Buffer;
    Cox[I].Phys = 0x00120000UL + (ULONG)I * 0x1000UL;
    Cox[I].Length = Len;
    Cox[I].DirIn = P->DirIn;
    Cox[I].Complete = CoComplete;
    Cox[I].Req = &CoReq[I];
    return UsbSubmit(&Cox[I]);
}

static int CoSubmit(int I, USB_PIPE *P)
{
    return CoSubmitBytes(I, P, 64);
}

/* one deferred run, as the host's tick */
static void CoDeferred(void)
{
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(FH_CTX_WORK);
}

static volatile RDCU_U32 *QueueMap(void *context, RDCU_U32 address)
{
    UQH *q = context;
    ULONG i;

    for (i = 0; i < q->NTd; ++i) {
        if (q->TdPhys[i] == address)
            return q->Td[i];
    }
    return NULL;
}

static void QueueModel(QFAKE_UHCI *model, UQH *q)
{
    memset(model, 0, sizeof(*model));
    model->Qh = q->Qh;
    model->Map = QueueMap;
    model->Context = q;
    model->Linked = q->Linked;
}

/* Retire one packet and run the normal deferred pass. */
static void CoRetire(UQH *qb)
{
    QFAKE_UHCI model;

    if (qb != NULL) {
        QueueModel(&model, qb);
        (void)QfakeUhciVisit(&model, 1);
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
    RDCU_SETTING oldSettings[9];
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
    memcpy(oldSettings, Settings, sizeof(oldSettings));
    Start.Settings = oldSettings;
    Start.SettingCount = 9;
    CHECK(DoStart() == RDCU_E_PARAM &&
              strstr(FhLogLast, "entry count 00000009/0000000a") != NULL,
          "nine entries refused and logged");
    Start.Settings = Settings;
    Start.SettingCount = RDCU_SET_COUNT;
    Start.SettingsVersion = 4;
    CHECK(DoStart() == RDCU_E_PARAM &&
              strstr(FhLogLast, "settings version 00000004/00000005") != NULL,
          "table version 4 refused and logged");
    Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    Start.Version = 44;
    CHECK(DoStart() == RDCU_E_PARAM &&
              strstr(FhLogLast, "contract 0000002c/00000030") != NULL,
          "contract 0.44 refused and logged");
    Start.Version = RDCU_CONTRACT_VERSION;
    CHECK(U.IoOps == ops && Host.StepCount == 0 && PciWord(4) == 0x0005,
          "an incompatible settings pin reaches no controller work");
    CHECK(Settings[8].State == RDCU_SET_ABSENT && DoStart() == RDCU_OK,
          "current table with the extended TBC setting absent starts");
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
            CHECK(RdcuDevInfo(rd, &info) == RDCU_OK && info.MaxControl == 4096 && d->Hc->MaxXfer == 4096 &&
                      info.MaxTransfer == 4096,
                  "MaxControl: UHCI's largest transfer at every packet size (record 0055, section 11)");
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
          pb.Cur->QNext != NULL && pb.Cur->QNext->Req == &CoReq[2] && pb.HeldHead == NULL,
          "the gate opens and both held requests enter hardware in order");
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

/* The control chain sized for its transfer (design record 0055, section
   11): SETUP, one TD a packet and STATUS, linked depth first and queued
   once, for every stage the pipe's TDs hold. Short 0 ends the stage on a
   short IN at packet Short - 1 of Short bytes less one; Stall stalls data
   packet Stall - 1; both 0 run it whole. The controller is the queue
   model, the poll the deferred run. */
static USB_XFER XC;

static void TestControlChain(ULONG mp, ULONG len, int in, int irq, ULONG shortAt, ULONG stallAt)
{
    USB_DEV *d;
    UQH *q;
    QFAKE_UHCI model;
    ULONG packets = (len + mp - 1) / mp;
    ULONG n = packets + 2;
    ULONG i, toggle = 1, links = 1, sizes = 1, flags = 1, moved = 0;
    int r;

    Fresh(shortAt ? "UHCI control chain short in the middle" :
          stallAt ? "UHCI control chain stall in the middle" : "UHCI control chain sized per transfer");
    if (irq) {
        FillStart(RDCU_IRQ_LINE);
    }
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready, "attached");
    if (d == NULL) {
        DoStop(RDCU_FALSE);
        Finish();
        return;
    }
    q = (UQH *)d->Ep0.HcPriv;
    CHECK(q != NULL && q->NTd == UHCI_CONTROL_TDS && UHCI_CONTROL_TDS == 4096 / 8 + 2,
          "the control pipe holds 4,096 bytes of eight-byte packets");
    d->Ep0.MaxPacket = (USHORT)mp;
    memset(&XC, 0, sizeof(XC));
    XC.Pipe = &d->Ep0;
    XC.SetupPhys = 0x00180000UL;
    XC.Phys = 0x00200000UL;
    XC.Buf = LargeConfig;
    XC.Length = len;
    XC.DirIn = (UCHAR)in;
    XC.Complete = Done;
    Calls = 0;
    LastStatus = 0;
    r = UsbSubmit(&XC);
    CHECK(r == USB_OK && d->Ep0.Cur == &XC, "submitted");
    CHECK(q->Used == n && q->StatusTd == n - 1 && XC.Hc[0] == len,
          "one chain: SETUP, a TD a packet and STATUS, nothing left for a refill");
    if (r != USB_OK || q->Used != n || n > q->NTd) {
        /* a chain of another shape: nothing more of it to model */
        UsbCancelPipe(&d->Ep0);
        DoStop(RDCU_FALSE);
        Finish();
        return;
    }
    CHECK(q->Qh[1] == q->TdPhys[0], "the queue head's element the SETUP TD");
    {
        ULONG near32 = 0, near64 = 0;

        for (i = 0; i + 1 < q->NTd; i++) {
            ULONG a = q->TdPhys[i], b = q->TdPhys[i + 1];
            ULONG gap = a > b ? a - b : b - a;
            near32 += gap == UHCI_CTL_TD_SIZE;
            near64 += gap == TD_SIZE;
        }
        CHECK(near32 > q->NTd / 2 && near64 == 0,
              "control TDs are 32-byte blocks of the pool (UHCI 1.1, section 3.2)");
    }
    for (i = 0; i < n && i < q->NTd; i++) {
        ULONG ctl = q->Td[i][1], tok = q->Td[i][2];
        ULONG want = (i == 0) ? 8 : (i + 1 == n) ? 0 : (len - (i - 1) * mp < mp ? len - (i - 1) * mp : mp);
        ULONG pid = (i == 0) ? PID_SETUP : (i + 1 == n) ? ((len == 0 || !in) ? PID_IN : PID_OUT) :
                    (in ? PID_IN : PID_OUT);
        if (q->Td[i][0] != ((i + 1 < n) ? (q->TdPhys[i + 1] | LINK_VF) : LINK_T)) {
            links = 0;
        }
        if ((tok & 0xFF) != pid || q->TdLen[i] != want || (((tok >> 21) + 1) & 0x7FF) != want ||
            q->Td[i][3] != (i == 0 ? XC.SetupPhys : (want ? XC.Phys + (i - 1) * mp : 0))) {
            sizes = 0;
        }
        if (i > 0 && i + 1 < n) {
            if (((tok >> 19) & 1) != toggle) {
                toggle = 2;
            }
            if (toggle < 2) {
                toggle ^= 1;
            }
            if (!(ctl & TD_ACTIVE) || ((ctl & TD_SPD) != 0) != (in != 0) || (ctl & TD_IOC)) {
                flags = 0;
            }
        } else if (!(ctl & TD_ACTIVE) || (ctl & TD_SPD) ||
                   ((tok >> 19) & 1) != (ULONG)(i != 0) ||
                   ((ctl & TD_IOC) != 0) != (irq && i + 1 == n)) {
            flags = 0;
        }
    }
    CHECK(links, "each TD linked depth first to the next, STATUS terminating");
    CHECK(sizes, "PIDs, lengths and buffer addresses of SETUP, every packet and STATUS");
    CHECK(toggle < 2, "data toggles alternate from DATA1 along the chain");
    CHECK(flags, "every TD active, SPD on IN data TDs alone, IOC on STATUS alone when built");

    QueueModel(&model, q);
    if (shortAt == 0 && stallAt == 0) {
        CHECK(QfakeUhciVisit(&model, n) == n, "the controller runs the whole chain in one go");
        moved = len;
    } else {
        ULONG k = shortAt ? shortAt : stallAt;
        CHECK(QfakeUhciVisit(&model, k) == k, "SETUP and the packets before the event");
        moved = (k - 1) * mp;
        CHECK(QfakeUhciFetch(&model), "the event's packet fetched");
        if (shortAt) {
            ULONG got = q->TdLen[k] - 1;
            QfakeUhciStatus(&model, got, 0);
            moved += got;
            (void)QfakeUhciElement(&model);
            CHECK((q->Qh[1] & ~0xFUL) == q->TdPhys[k], "SPD keeps the element on the short TD");
        } else {
            QfakeUhciStatus(&model, 0, TD_STALLED);
            (void)QfakeUhciElement(&model);
        }
    }
    CoDeferred();
    if (shortAt) {
        CHECK(Calls == 0 && q->Qh[1] == q->TdPhys[n - 1], "the poll moves the queue to STATUS");
        CHECK(QfakeUhciVisit(&model, n) == 1, "STATUS alone runs after the short packet");
        CoDeferred();
    }
    CHECK(Calls == 1 && LastStatus == (stallAt ? USB_ERR_STALL : USB_OK) && XC.Actual == moved,
          "one completion with the bytes the device moved");
    CHECK(q->Qh[1] == LINK_T && d->Ep0.Cur == NULL, "the queue head idle after the end");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every block back");
    NoViolation();
}

static void ClientControlDone(RDCU_XFER *x)
{
    (void)x;
    CHECK(0, "a refused transfer cannot complete");
}

static int ClientChainCalls;

static void ClientChainDone(RDCU_XFER *x)
{
    (void)x;
    ClientChainCalls++;
}

static void TestClientControlLimit(void)
{
    USB_DEV *d;
    RDCU_PIPE *pipe;
    RDCU_XFER x;
    RDCU_U32 actual;

    Fresh("UHCI client control at and above MaxControl");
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
        {
            /* 4,096 bytes at an eight-byte EP0, MaxControl whole, through
               the public entry: one chain of 514 TDs, run to its end */
            static RDCU_XFER ok;
            UQH *q = (UQH *)d->Ep0.HcPriv;
            QFAKE_UHCI model;

            memset(&ok, 0, sizeof(ok));
            ok.Pipe = pipe;
            ok.Direction = RDCU_DIR_IN;
            ok.Setup[0] = 0xC0;         /* vendor, device, IN */
            ok.Setup[1] = 0x01;
            ok.Buffer = LargeConfig;
            ok.DevAddr = 0x00300000UL;
            ok.Length = 4096;
            ok.Complete = ClientChainDone;
            PUT16(ok.Setup + 6, (USHORT)ok.Length);
            ClientChainCalls = 0;
            CHECK(RdcuXferSubmit(pipe, &ok) == RDCU_OK && q != NULL && q->Used == 514 &&
                      q->StatusTd == 513 && d->Ep0.Cur != NULL && d->Ep0.Cur->Hc[0] == 4096,
                  "4,096 bytes at an eight-byte EP0 taken by the client entry as one chain");
            if (q != NULL && q->Used == 514) {
                QueueModel(&model, q);
                CHECK(QfakeUhciVisit(&model, 514) == 514, "the controller runs the client's chain whole");
                CoDeferred();
            }
            CHECK(ClientChainCalls == 1 && ok.Status == RDCU_OK && ok.Actual == 4096,
                  "the client's 4,096 bytes completed once, whole");
        }
        x.Length = 4097;
        PUT16(x.Setup + 6, (USHORT)x.Length);
        FhLogLast[0] = '\0';
        CHECK(RdcuXferSubmit(pipe, &x) == RDCU_E_PARAM && d->Ep0.Cur == NULL &&
              strstr(FhLogLast, "UHCI client control length 4097 exceeds 4096") != NULL,
              "a stage above MaxControl refused before queueing and traced");
        FhLogLast[0] = '\0';
        CHECK(RdcuDevControl((RDCU_DEV *)(void *)d, x.Setup, x.Length, 0, &actual) ==
              RDCU_CTL_NOT_SENT && actual == 0 && d->Ep0.Cur == NULL,
              "synchronous client entry refuses without sending a prefix");
        CHECK(strstr(FhLogLast, "UHCI client control length 4097 exceeds 4096") != NULL,
              "synchronous client entry traces its refusal");
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Finish();
    NoViolation();
}

/* leave 2: the timeout's cancel meets a controller failure while the
   bounced read is unlinked */
static void TestBatchWait(int leave)
{
    USB_DEV *d;
    ULONG got;
    int r;

    Fresh(leave == 1 ? "cancelled wait between UHCI batches" :
          leave ? "failure in the unlink after a timeout between UHCI batches" :
          "timeout between UHCI batches");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready, "attached before the large read");
    if (d != NULL) {
        LargeReply = sizeof(LargeConfig);
        LargeBatches = 0;
        PauseBetweenBatches = 1;
        LeaveBetweenBatches = leave == 1;
        FailInUnlink = leave == 2;
        WritebackSeen = 0;
        r = UsbGetDescriptor(d, USB_DT_CONFIG, 0, 0, LargeConfig, 8192, &got);
        /* the failure's end of the read is the one its waiter is given */
        CHECK(r == (leave == 1 ? USB_ERR_ABORTED : leave ? USB_ERR_IO : USB_ERR_TIMEOUT) && got == 0 &&
              LargeBatches == 1 && PausedQh != NULL, "wait ends with no refill or partial result");
        if (leave == 2) {
            CHECK(!FailInUnlink && Hc->Failed && PausedQh != NULL && !PausedQh->Linked &&
                  !PausedQh->Cancelling && d->Ep0.Cur == NULL,
                  "a failure inside the unlink ends the read and leaves its queue head off the schedule");
        } else if (leave) {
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
    UCHAR reply[4900];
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
              LargePackets == 513 && LargeMoved == 4104,
              "one packet completed after the first refill, followed by the failed TD");
        CHECK(d->CtlXfer.Status == status && d->CtlXfer.Actual == 4104,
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

/* The deferred path has to service causes the line can no longer signal. */
static void TestIrqPartialMaskPoll(void)
{
    Fresh("UHCI poll with a partial USBINTR mask");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started on the line");
    U.IntrMaskKeep = 1;
    Host.PciFail = RDCU_E_IO;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && U.Intr == 1 &&
          (PciWord(0xC0) & 0x2000), "partial mask leaves the line open");
    U.Sts = STS_ERR | STS_RD | STS_USBINT;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    CHECK(U.Sts == STS_ERR, "poll acknowledges only ineligible transactions");
    FhSetContext(FH_CTX_WORK);
    U.IntrReadMiss = 1;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && U.IntrReadMiss == 0,
          "a later mask read-back is unreadable");
    U.Sts = STS_ERR | STS_RD | STS_HSE;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    CHECK(Hc->Failed && U.Sts == STS_ERR && !Hc->DmaKept,
          "fatal poll preserves the last valid transaction eligibility");
    U.IntrMaskKeep = 0;
    Host.PciFail = RDCU_OK;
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
int FhHubNeedsPoll(const struct _HUB *Hub);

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

static USB_XFER PowerFromCallback;
static UCHAR PowerData[64];
static int PowerCallbacks;
static LONG PowerCallbackStatus;

/* Deferred completion during the final suspend wait. */
static void PowerSubmitFromDone(USB_XFER *x)
{
    int accesses = U.IoOps;

    PowerCallbacks++;
    PowerCallbackStatus = x->Status;
    CHECK(Hc->Sleeping && UsbSubmit(&PowerFromCallback) == USB_OK &&
          PowerFromCallback.Gated && U.IoOps == accesses,
          "completion callback submit stays in software during sleep");
}

/* Public requests use the completion order and counts from the owner. */
static void PowerPublicDone(RDCU_XFER *req)
{
    int i = (int)(req - CoReq);

    CoDone[i]++;
    CoOrder[i] = ++CoOrderN;
}

static RDCU_STATUS PowerPublicSubmit(USB_PIPE *pipe, int i, const RDCU_DEVADDR *page)
{
    RDCU_XFER *req = &CoReq[i];
    RDCU_STATUS r;

    memset(req, 0, sizeof(*req));
    CoDone[i] = CoOrder[i] = 0;
    req->Pipe = (RDCU_PIPE *)(void *)pipe;
    req->Buffer = CoBuf[i];
    if (page != NULL) {
        /* Exercise shared page ownership with one contiguous DMA page.
           The backend still programs its TD from DevAddr. */
        req->DevAddr = *page;
        req->Pages = page;
        req->PageCount = 1;
    } else {
        req->DevAddr = 0x183000 + i * 0x1000;
    }
    req->Length = sizeof(CoBuf[i]);
    req->Direction = RDCU_DIR_IN;
    req->Complete = PowerPublicDone;
    FhSetContext(FH_CTX_DEFERRED);
    r = RdcuXferSubmit(req->Pipe, req);
    FhSetContext(FH_CTX_WORK);
    return r;
}

static void PowerCancelHeld(USB_PIPE *pipe)
{
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)pipe, &CoReq[1]) == RDCU_TRUE,
          "cancel the middle public request while asleep");
    FhSetContext(FH_CTX_WORK);
    CoDeferred();
    CHECK(CoDone[1] == 1 && CoReq[1].Status == RDCU_E_CANCELLED && !CoDone[0] && !CoDone[2],
          "only the cancelled request completes in sleep");
}

static void PowerQueuePublic(USB_PIPE *pipe)
{
    CoOrderN = 0;
    /* Exercise explicit gate admission as well as the sleep hold. */
    pipe->Gate++;
    CHECK(PowerPublicSubmit(pipe, 0, NULL) == RDCU_OK &&
          PowerPublicSubmit(pipe, 1, NULL) == RDCU_OK &&
          PowerPublicSubmit(pipe, 2, NULL) == RDCU_OK, "three public requests accepted in sleep");
    pipe->Gate--;
    PowerCancelHeld(pipe);
}

static void TestPowerFrame(void)
{
    RDCU_FRAME fr;

    Fresh("UHCI frame axis across sleep");
    CHECK(DoStart() == RDCU_OK, "started");
    U.FrameFreeze = 1;
    U.Frnum = 100;
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 100, "first frame");
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    RdcuSvcStall(1500000UL);
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    U.Frnum = 117;
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 117 &&
          fr.Microframe == RDCU_NO_MICROFRAME, "wake advances only to the next matching frame");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    NoViolation();
}

static void TestPowerIsoPackets(int allRetired)
{
    RDCU_XFER *req = &CoReq[0];
    RDCU_ISO_PACKET packets[5];
    UCHAR data[5 * 64];
    USB_DEV *dev;
    USB_PIPE *pipe;
    USB_XFER *x;
    UISO *iso;
    ULONG i, retired;

    Fresh(allRetired ? "UHCI retired iso at suspend" : "UHCI partial iso at suspend");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = Attach();
    CHECK(dev != NULL, "attached");
    if (dev == NULL) {
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
        Finish();
        return;
    }
    pipe = (USB_PIPE *)OsAlloc(sizeof(*pipe));
    CHECK(pipe != NULL, "allocated pipe");
    if (pipe == NULL) {
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
        Finish();
        return;
    }
    if (UsbOpenPipe(dev, pipe, EpIso) != USB_OK) {
        CHECK(0, "opened isochronous pipe");
        OsFree(pipe);
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
        Finish();
        return;
    }
    pipe->Client = 1;
    iso = (UISO *)pipe->HcPriv;

    U.FrameFreeze = 1;
    U.Frnum = 100;
    memset(req, 0, sizeof(*req));
    memset(packets, 0, sizeof(packets));
    CoDone[0] = 0;
    for (i = 0; i < 5; i++) {
        packets[i].Offset = i * 64;
        packets[i].Length = 64;
    }
    req->Pipe = (RDCU_PIPE *)(void *)pipe;
    req->Buffer = data;
    req->DevAddr = 0x180000;
    req->Length = sizeof(data);
    req->Direction = RDCU_DIR_IN;
    req->Packets = packets;
    req->PacketCount = 5;
    req->StartPolicy = RDCU_ISO_AT_FRAME;
    req->StartFrame = 101;
    req->Complete = PowerPublicDone;
    CHECK(RdcuXferSubmit(req->Pipe, req) == RDCU_OK && pipe->Cur != NULL, "request on the ring");
    x = pipe->Cur;
    if (x != NULL) {
        CHECK(x->Hc[3] == 1, "first packet was late");
        retired = allRetired ? 5 : 3;
        for (i = 1; i < retired; i++) {
            ULONG *td = iso->Td[(x->Hc[1] + i) % UISO_TDS];
            ULONG result = i == 1 ? ActLen(19) : i == 2 ? TD_CRCTO | ActLen(3) : ActLen(64);

            td[1] = (td[1] & ~(TD_ACTIVE | 0x7FFUL)) | result;
        }
        U.Frnum = (USHORT)(x->IsoFrame + retired);
        CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended before the iso poll");
        CoDeferred();
        CHECK(req->Status == (allRetired ? RDCU_OK : RDCU_E_CANCELLED) &&
              req->Actual == (allRetired ? 150UL : 22UL), "request reports retired bytes and the right status");
        CHECK(packets[0].Status == RDCU_E_FRAME && packets[0].Actual == 0, "late packet keeps its result");
        CHECK(packets[1].Status == RDCU_OK && packets[1].Actual == 19, "short IN keeps the bytes received");
        CHECK(packets[2].Status == RDCU_E_IO && packets[2].Actual == 3, "retired error keeps its status and length");
        for (i = 3; i < 5; i++) {
            CHECK(packets[i].Status == (allRetired ? RDCU_OK : RDCU_E_CANCELLED) &&
                  packets[i].Actual == (allRetired ? 64UL : 0UL), "remaining packet follows its TD");
        }
        CoDeferred();
        CHECK(CoDone[0] == 1, "exactly one completion callback");
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    }
    CHECK(RdcuPipeClose((RDCU_PIPE *)(void *)pipe) == RDCU_OK, "closed the pipe");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block returned");
    NoViolation();
}

static void TestPowerQueues(void)
{
    USB_DEV *d;
    USB_PIPE isoPipe, bulk, nextBulk;
    USB_ISO_PACKET packet;
    USB_XFER x, isoXfer;
    UISO *iso;
    UQH *q;
    ULONG slot;
    OS_IRQL irql;
    int accesses, kicks;

    Fresh("0110 UHCI sleep queues and isochronous retirement");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        DoStop(RDCU_FALSE);
        Finish();
        return;
    }
    CHECK(UsbOpenPipe(d, &isoPipe, EpIso) == USB_OK &&
          UsbOpenPipe(d, &bulk, EpBulk) == USB_OK &&
          UsbOpenPipe(d, &nextBulk, EpBulkIn) == USB_OK, "opened ordinary and isochronous pipes");
    memset(&isoXfer, 0, sizeof(isoXfer));
    isoXfer.Pipe = &isoPipe;
    isoXfer.Phys = 0x180000;
    isoXfer.Iso = &packet;
    isoXfer.IsoCount = 1;
    packet.Offset = 0;
    packet.Length = 64;
    CHECK(UsbSubmit(&isoXfer) == USB_OK, "isochronous reservation given to hardware");
    iso = (UISO *)isoPipe.HcPriv;
    slot = isoXfer.IsoFrame & 1023;
    CHECK(UHCP(Hc)->IsoFirst[slot] != NULL, "isochronous TD linked in its frame");
    memset(&PowerFromCallback, 0, sizeof(PowerFromCallback));
    PowerFromCallback.Pipe = &nextBulk;
    PowerFromCallback.Buf = PowerData;
    PowerFromCallback.Phys = 0x181000;
    PowerFromCallback.Length = sizeof(PowerData);
    PowerFromCallback.DirIn = 1;
    PowerCallbacks = 0;
    memset(&x, 0, sizeof(x));
    x.Pipe = &bulk;
    x.Buf = PowerData;
    x.Phys = 0x182000;
    x.Length = sizeof(PowerData);
    x.DirIn = bulk.DirIn;
    x.Complete = PowerSubmitFromDone;
    CHECK(UsbSubmit(&x) == USB_OK, "bulk TD given to hardware");
    q = (UQH *)bulk.HcPriv;
    q->Td[0][1] = (q->Td[0][1] & ~(TD_ACTIVE | 0x7FF)) | ActLen(sizeof(PowerData));
    q->Qh[1] = LINK_T;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended at completion");
    CHECK(PowerCallbacks == 1 && PowerCallbackStatus == USB_OK && !x.Busy,
          "completed bulk TD returned at suspend");
    CHECK(!isoXfer.Busy && isoXfer.Status == USB_ERR_ABORTED && !iso->Used && !iso->Started &&
          UHCP(Hc)->IsoFirst[slot] == NULL, "suspend unlinks and completes the live isochronous reservation");
    accesses = U.IoOps;
    PowerQueuePublic(&bulk);
    CHECK(bulk.HeldHead != NULL && bulk.HeldHead->Req == &CoReq[0] && bulk.Cur == NULL,
          "first public request stays in software during sleep");
    irql = HsLock(Hc);
    (void)UsbDlFeed(&bulk);
    (void)UsbDlFeed(&nextBulk);
    HsUnlock(Hc, irql);
    CHECK(bulk.Cur == NULL && PowerFromCallback.Gated && U.IoOps == accesses,
          "held feed during sleep makes no register accesses");
    kicks = Host.Kicks;
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    CHECK(Host.Kicks > kicks, "resume requests a deferred pass");
    if (Host.Kicks > kicks) {
        CoDeferred();
    }
    CHECK(bulk.Cur != NULL && bulk.Cur->Req == &CoReq[0] && !PowerFromCallback.Gated &&
          nextBulk.Cur == &PowerFromCallback, "request and callback transfers fed after resume");
    CoRetire(q);
    CHECK(CoDone[0] == 1 && bulk.Cur != NULL && bulk.Cur->Req == &CoReq[2] && !CoDone[2],
          "first public request completes before the last on the hardware queue");
    CoRetire(q);
    CHECK(CoDone[0] == 1 && CoDone[1] == 1 && CoDone[2] == 1 &&
          CoReq[0].Status == RDCU_OK && CoReq[2].Status == RDCU_OK && CoOrder[0] < CoOrder[2],
          "public requests finish once and in same-pipe order after wake");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    NoViolation();
}


/* Parked work, with SOFs running and frame entries still terminated. */
static void PowerRecoveryFault(RDCU_HOST *host, void *ctx)
{
    int mode = *(int *)ctx;

    if (!(U.Cmd & CMD_RS)) {
        return;
    }
    host->WaitHook = NULL;
    CHECK(UHCP(Hc)->Frames[U.Frnum & 1023] == LINK_T, "fault occurs during SOF-only recovery");
    switch (mode) {
    case 3: U.Sts |= STS_HSE; break;
    case 4: U.Sts |= STS_HCPE; break;
    case 5: (void)RdcuSvcAtomicXchg(&UHCP(Hc)->FatalHse, 1); break;
    case 6: U.Cmd &= (USHORT)~CMD_RS; break;
    case 7: U.Cmd &= (USHORT)~CMD_CF; break;
    case 8: U.Halted = 1; break;
    }
}

/* Work context. Exercise client-page retention at register-free stop. */
static void TestPowerPublicRetire(int mode)
{
    static const RDCU_DEVADDR page = 0x186000;
    USB_DEV *dev;
    USB_PIPE *bulk;
    int dma, accesses;
    unsigned pciReads, pciWrites;

    Fresh("0110 public request retirement across power loss and stop");
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    Hc->RootDev[1] = dev;
    U.Plugged = 1;
    U.Port[0] = PORT_CCS | PORT_PED;
    bulk = (USB_PIPE *)OsAlloc(sizeof(*bulk));
    CHECK(bulk != NULL, "client pipe allocated");
    CHECK(UsbOpenPipe(dev, bulk, EpBulk) == USB_OK, "bulk pipe opened");
    bulk->Client = 1;
    if (mode == 0) {
        Hc->SgMax = RDCU_PAGE_SIZE;   /* fixture-only page-list admission */
    }
    CHECK(PowerPublicSubmit(bulk, 3, mode == 0 ? &page : NULL) == RDCU_OK && bulk->Cur != NULL && bulk->Cur->Req == &CoReq[3],
          "public request given to hardware before sleep");
    {
        RDCU_STATUS suspended = RdcuCtlSuspend(Ctl);

        CHECK(suspended == RDCU_OK, "suspended with active DMA");
        if (suspended != RDCU_OK) {
            Finish();
            NoViolation();
            return;
        }
    }
    PowerQueuePublic(bulk);
    dma = FhDmaLive;
    accesses = U.IoOps;
    pciReads = Host.PciReads;
    pciWrites = Host.PciWrites;
    if (mode == 0) {
        CHECK(!(PciWord(0xC0) & 0x2000), "suspend masked PIRQ");
        PciSet(0xC0, 0x2000);   /* D0 restored before core resume */
        PciSet(4, (USHORT)(PciWord(4) & ~0x0400));
        CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE && !Hc->Running &&
              Hc->DmaKept && Host.DmaKept, "asleep stop keeps DMA and retires software");
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              U.IoOps == accesses && (PciWord(0xC0) & 0x2000) &&
              Host.PciReads == pciReads && Host.PciWrites == pciWrites,
              "NONE rejects the stale sleep proof without touching PCI or registers");
    } else if (mode == 1) {
        U.Dead = 1;
        CHECK(RdcuCtlResume(Ctl) == RDCU_E_GONE && !Hc->Running && Hc->DmaKept,
              "failed resume retires requests while keeping DMA");
        accesses = U.IoOps;
        pciReads = Host.PciReads;
        pciWrites = Host.PciWrites;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_GONE && U.IoOps == accesses &&
              Host.PciReads == pciReads && Host.PciWrites == pciWrites,
              "final NONE reports removal without accessing the controller");
    } else if (mode == 2) {
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept,
              "powered stop proves halt");
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK,
              "powered stop provides a current mask proof");
    } else {
        Host.WaitHook = PowerRecoveryFault;
        Host.WaitHookContext = &mode;
        CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED && !Hc->Running && !Hc->DmaKept &&
              Host.WaitHook == NULL && UHCP(Hc)->Frames[U.Frnum & 1023] == LINK_T,
              "recovery fault fails before restoring frame entries");
    }
    CoDeferred();
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoDone[1] == 1 && CoDone[2] == 1 &&
          CoReq[0].Status == RDCU_E_CANCELLED && CoReq[1].Status == RDCU_E_CANCELLED &&
          CoReq[2].Status == RDCU_E_CANCELLED,
          "stop cancels the software-held requests exactly once");
    if (mode == 0) {
        CHECK(Host.KeptCount == 1 && Host.KeptXfer[0] == &CoReq[3] &&
              CoDone[3] == 0 && Host.KeptDoneCount == 0,
              "active client pages are told kept in place of a completion");
    } else {
        CHECK(Host.KeptCount == 0 && CoDone[3] == 1 && CoReq[3].Status == RDCU_E_CANCELLED,
              "the contiguous request completes exactly once");
    }
    Finish();
    CHECK(FhDmaLive == (mode <= 1 ? dma : 0), "release preserves DMA only when kept");
    CHECK(CoDone[0] == 1 && CoDone[1] == 1 && CoDone[2] == 1 && CoDone[3] == (mode != 0),
          "release makes no further callbacks");
    CHECK(Host.KeptDoneCount == 1 && Host.KeptDoneAt == (mode == 0) &&
          Host.KeptCount == (mode == 0), "release ends the kept start once");
    NoViolation();
}

/* Work context. The host's register window is unavailable after suspend. */
static void PowerResetUpcall(RDCU_HOST *host, RDCU_DEV *dev, int step)
{
    (void)host;
    (void)dev;
    (void)step;
    CHECK(0, "refused sleeping reset made a device upcall");
}

static void TestPowerDevReset(RDCU_U32 kind)
{
    USB_DEV *dev;
    void *ep0;
    int accesses;

    Fresh(kind == RDCU_RESET_PORT ? "0110 UHCI port reset during sleep" :
                                   "0110 UHCI cycle during sleep");
    FillStart(RDCU_IRQ_NONE);
    CHECK(DoStart() == RDCU_OK, "started");
    dev = Attach();
    CHECK(dev != NULL, "attached root device");
    if (dev == NULL) {
        DoStop(RDCU_FALSE);
        Finish();
        return;
    }
    ep0 = dev->Ep0.HcPriv;
    CHECK(ep0 != NULL && dev->Ep0.Opened, "default pipe is intact before sleep");
    U.PowerTest = 1;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK && Hc->Sleeping == USB_SLEEP_KEPT,
          "retained sleep");
    accesses = U.IoOps;
    U.Dead = 1;
    Host.DevHook = PowerResetUpcall;
    CHECK(RdcuDevReset((RDCU_DEV *)(void *)dev, kind) == RDCU_E_BUSY,
          "sleeping device reset returns busy");
    Host.DevHook = NULL;
    CHECK(Hc->RootDev[1] == dev && dev->Sleeping && !dev->Gone && !dev->Absent &&
          !dev->Resetting && !dev->ResetStep && dev->Ep0.Opened && dev->Ep0.HcPriv == ep0,
          "sleeping reset leaves device and default pipe intact");
    CHECK(U.IoOps == accesses, "sleeping reset touches no registers");
    U.Dead = 0;
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    NoViolation();
}

/* Deferred context, if the synchronous entry reaches a wait. */
static void PowerControlDeferred(RDCU_HOST *host, void *ctx)
{
    (void)host;
    (void)ctx;
    RdcuCtlDeferred(Ctl);
}

/* Work context, on a device with a default pipe and scratch page. */
static void CheckPowerControl(USB_DEV *dev)
{
    static const RDCU_U8 setup[8] = { USB_RT_IN, USB_REQ_GET_STATUS, 0, 0, 0, 0, 2, 0 };
    RDCU_U32 actual = 1;
    RDCU_U32 now = RdcuSvcClockMs();
    int accesses = U.IoOps;
    UCHAR saved[8];

    memcpy(saved, dev->Page, sizeof(saved));
    Host.WaitHook = PowerControlDeferred;
    CHECK(RdcuDevControl((RDCU_DEV *)(void *)dev, setup, 2, 0, &actual) == RDCU_CTL_NOT_SENT &&
          actual == 0, "sleeping synchronous control is not sent");
    Host.WaitHook = NULL;
    CHECK(RdcuSvcClockMs() == now, "sleeping synchronous control does not wait");
    CHECK(memcmp(saved, dev->Page, sizeof(saved)) == 0 &&
          U.IoOps == accesses,
          "sleeping synchronous control leaves setup and registers untouched");
}

/* Work context, on an attached device with a client bulk pipe. */
static void TestPowerDeviceEntries(void)
{
    USB_DEV *dev;
    RDCU_DEV *handle;
    RDCU_PIPE *pipe = NULL;
    const UCHAR *config;
    const UCHAR *endpoint;
    RDCU_U32 now;
    int accesses;

    Fresh("0110 UHCI device and pipe admission during sleep");
    FillStart(RDCU_IRQ_NONE);
    CHECK(DoStart() == RDCU_OK, "started");
    dev = Attach();
    CHECK(dev != NULL && dev->Config != NULL, "attached configured root device");
    if (dev != NULL && dev->Config != NULL) {
        handle = (RDCU_DEV *)(void *)dev;
        config = dev->Config;
        endpoint = config + 18;
        CHECK(RdcuPipeOpen(handle, endpoint, &pipe) == RDCU_OK, "opened bulk pipe before sleep");
        U.PowerTest = 1;
        CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "retained sleep");
        U.Dead = 1;
        accesses = U.IoOps;
        CheckPowerControl(dev);
        if (pipe != NULL) {
            now = RdcuSvcClockMs();
            CHECK(RdcuPipeReset(pipe) == RDCU_E_BUSY && ((USB_PIPE *)(void *)pipe)->Client &&
                  RdcuSvcClockMs() == now, "sleeping pipe reset returns busy without waiting");
            CHECK(RdcuPipeClose(pipe) == RDCU_OK, "pipe close allowed during sleep");
        }
        CHECK(RdcuPipeOpen(handle, endpoint, &pipe) == RDCU_E_BUSY && pipe == NULL,
              "sleeping pipe open returns busy without a pipe");
        if (pipe != NULL) {
            CHECK(RdcuPipeClose(pipe) == RDCU_OK, "close unexpected pipe");
        }
        now = RdcuSvcClockMs();
        CHECK(RdcuDevSelectAlt(handle, 0, 0) == RDCU_E_BUSY && !dev->Unsettled &&
              RdcuSvcClockMs() == now, "sleeping alternate selection returns busy without waiting");
        CHECK(RdcuDevSelectConfig(handle, config, dev->ConfigLen, NULL, 0) == RDCU_E_BUSY &&
              dev->Config == config && !dev->Unsettled,
              "sleeping configuration selection returns busy and keeps configuration");
        CHECK(U.IoOps == accesses && Hc->RootDev[1] == dev,
              "sleeping entries leave registers and root device intact");
        U.Dead = 0;
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    NoViolation();
}

/* Work context, with explicit ISR and deferred calls during sleep. */
static void TestPowerRetained(int legacy, int unplug, int polled)
{
    USB_DEV *dev;
    UHC *u;
    struct _HUB *hub = NULL;
    ULONG saved;
    int accesses;
    int kicks, wakes;
    int marks;
    int baseWrites, portWrites;
    USHORT frame;
    OS_IRQL irql;

    Fresh("0110 UHCI retained power");
    FillStart(polled ? RDCU_IRQ_NONE : RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = (RDCU_BOOL)legacy;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_BUSY && RdcuCtlResume(Ctl) == RDCU_E_BUSY, "idle power entries busy");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = Attach();
    CHECK(dev != NULL, "attached device");
    if (dev == NULL) {
        DoStop(RDCU_FALSE);
        Finish();
        return;
    }
    u = UHCP(Hc);
    if (!unplug) {
        CHECK(FhArmHub(dev, &hub) != NULL && hub != NULL && !FhHubNeedsPoll(hub),
              "hub fixture starts with no full poll pending");
    }
    if (!polled) {
        U.Intr = 5;
    }
    saved = U.Frbase;
    baseWrites = U.FrameBaseWrites;
    U.Frnum = 0x401;
    frame = U.Frnum;
    U.PowerTest = 1;
    portWrites = U.PortWrites;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    CHECK(U.PortWrites == portWrites && !(U.Port[0] & PORT_SUSP),
          "global suspend requires no PORTSC writes");
    CHECK(Hc->Sleeping == USB_SLEEP_KEPT && dev->Sleeping && Hc->Running &&
          U.Halted && (U.Cmd & (CMD_RS | CMD_EGSM)) == CMD_EGSM &&
          Hc->RootDev[1] == dev, "sleep keeps the device and halts the schedule");
    CHECK(U.MaskProven > 0 && !U.MaskAfterMarks && U.Intr == 0 &&
          !(PciWord(0xC0) & 0x2000) &&
          ((PciWord(4) & USB_PCI_INTX_DISABLE) != 0) == (!legacy && !polled),
          "applicable masks proven before the marks");
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_BUSY, "second suspend busy");
    accesses = U.IoOps;
    FhSetContext(FH_CTX_INTERRUPT);
    U.Sts |= STS_USBINT;
    /* An unexpected gate opening would reach the handler's registers. */
    u->LineOpen = TRUE;
    u->UseIrq = TRUE;
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && U.IoOps == accesses && (U.Sts & STS_USBINT),
          "sleeping ISR claims nothing and reads nothing");
    u->LineOpen = FALSE;
    u->UseIrq = FALSE;
    FhSetContext(FH_CTX_DEFERRED);
    irql = HsLock(Hc);
    UhciPoll(Hc);
    HsUnlock(Hc, irql);
    CHECK(U.IoOps == accesses, "sleeping poll reads nothing");
    FhSetContext(FH_CTX_WORK);
    if (unplug) {
        U.Port[0] = PORT_CSC | PORT_PEDC;
        U.Plugged = 0;
    }
    U.Sof = 63;
    U.Frnum = 0x123;
    marks = U.MaskAfterMarks;
    kicks = Host.Kicks;
    wakes = Host.Wakes;
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    CHECK(U.PortWrites == portWrites, "global resume requires no PORTSC writes");
    CHECK(U.RestartFrame == frame && U.RestartBase == saved && U.RestartBaseWrites == baseWrites + 1,
          "FRNUM and FRBASE restored before Run/Stop");
    Serve();
    CHECK(U.GlobalResumeMs >= 20 && U.FirstScheduleMs >= U.ResumeEnded + 10 &&
          U.FirstScheduleMs != 0 && U.Sof == 64 && U.Frbase == saved,
          "resume held, framing restored and schedule delayed for recovery");
    CHECK(!Hc->Sleeping && !dev->Sleeping && (U.Cmd & CMD_RS) && !(U.Port[0] & PORT_SUSP) &&
          Host.Kicks > kicks && Host.Wakes > wakes, "marks cleared, port resumed, work signaled");
    CHECK(unplug ? Hc->RootDev[1] == NULL && dev->Gone : Hc->RootDev[1] == dev && !dev->Gone,
          "only an unchanged port keeps its device");
    if (!unplug) {
        CHECK(hub != NULL && FhHubNeedsPoll(hub), "kept hub will poll all ports");
    }
    CHECK(U.Intr == 0 && !Hc->Irq.Live && !(PciWord(0xC0) & 0x2000) && marks == 0,
          "resume leaves delivery masked");
    accesses = U.IoOps;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && U.IoOps == accesses,
          "shared line after wake declines before delivery ON");
    FhSetContext(FH_CTX_WORK);
    if (!polled) {
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && U.Intr == 5 &&
              (PciWord(0xC0) & 0x2000) && !(PciWord(4) & USB_PCI_INTX_DISABLE),
              "host delivery restores the saved IRQ mask and PCI routing");
        FhSetContext(FH_CTX_INTERRUPT);
        U.Sts = (USHORT)((U.Sts & ~(STS_USBINT | STS_ERR)) | STS_RD);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && (U.Sts & STS_RD),
              "a cause the restored mask leaves off is not claimed");
        U.Sts |= STS_ERR;
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_ERR) && (U.Sts & STS_RD),
              "a cause it enables is claimed alone");
        U.Sts &= (USHORT)~STS_RD;
        FhSetContext(FH_CTX_WORK);
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    NoViolation();
}

/* Inside the fake's synchronization return, after the fresh sample. */
static void PowerRestorePciReads(RDCU_HOST *host)
{
    FhAfterIrqSync = NULL;
    host->PciReadFail = RDCU_OK;
}

/* Work context. D0 configuration repair can reopen a polled route. */
static void TestPowerPolledPirq(int mode)
{
    unsigned writes;

    Fresh("0110 polled UHCI D0 legacy route proof");
    FillStart(RDCU_IRQ_NONE);
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "polled controller suspended");
    if (mode < 2) {
        Host.Pci[0xC1] |= 0x20;
    }
    if (mode == 1) {
        Host.PciFail = RDCU_E_IO;
    } else if (mode >= 2) {
        Host.PciReadFail = RDCU_E_IO;
        if (mode == 3) {
            FhAfterIrqSync = PowerRestorePciReads;
            Host.PciWriteNext = RDCU_E_IO;
        }
    }
    writes = Host.PciWrites;
    CHECK(RdcuCtlResume(Ctl) == (mode ? RDCU_E_FAILED : RDCU_OK) && Host.PciWrites > writes,
          "open or unreadable LEGSUP requires a resume mask write and read-back");
    if (mode == 1 || mode == 2) {
        CHECK(Hc->Irq.Armed && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED,
              "an unproven PIRQ mask remains owed to delivery NONE");
        Host.PciFail = Host.PciReadFail = RDCU_OK;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed,
              "accepted write and read-back clear the outstanding PIRQ proof");
    } else if (mode == 0) {
        CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "resumed controller stopped");
    } else {
        CHECK(!Hc->Running && !Hc->Irq.Armed,
              "a refused resume write fails despite closed read-back and a successful stop retry");
    }
    CHECK(!(PciWord(0xC0) & 0x2000), "PIRQ masked after successful proof");
    Finish();
    NoViolation();
}

/* Run the competing halt before delivering the retained-state sample. */
static void PowerHaltAtResumeRead(void)
{
    int writes = U.CmdWrites;

    CHECK(!UHCP(Hc)->Asleep && !UHCP(Hc)->HostHalt && !FhCtlHeld(),
          "halt runs at the unlocked retained-state read");
    /* Present a running command at wake so the halt must clear Run/Stop. */
    U.Cmd = CMD_CF | CMD_RS;
    U.Halted = 0;
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE && U.CmdWrites == writes + 1 &&
          U.Cmd == CMD_CF && U.Halted, "host halt proves stopped before resume samples USBCMD");
}

static void TestPowerResumeHalt(void)
{
    Fresh("0110 UHCI halt at resume command read");
    FillStart(RDCU_IRQ_NONE);
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    U.OnCommandRead = PowerHaltAtResumeRead;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED, "host halt reports resume failure");
    CHECK(U.OnCommandRead == NULL && !Hc->Running && !Hc->DmaKept && !Host.DmaKept,
          "proven halt lets the failure stop release DMA");
    Finish();
    NoViolation();
}

/* Work context. Faults independently hit the mask, state and halt. */
static void PowerHaltBeforeWake(void)
{
    BeforeWakeDevices = NULL;
    CHECK(Hc->Sleeping == USB_SLEEP_KEPT && !FhCtlHeld(), "sleep marks still published");
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE && !(U.Cmd & CMD_RS) && U.Halted,
          "host halt proven before clearing the marks");
}

static void TestPowerLateResumeHalt(void)
{
    int steps;

    Fresh("UHCI halt after the last resume wait");
    FillStart(RDCU_IRQ_NONE);
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    steps = Host.StepCount;
    BeforeWakeDevices = PowerHaltBeforeWake;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED, "late host halt fails resume");
    CHECK(BeforeWakeDevices == NULL && !Hc->Running && !Hc->DmaKept && !Host.DmaKept &&
          Host.StepCount == steps + 1 && Host.StepSeen[steps] == RDCU_STEP_HALTED,
          "the proven halt takes one failure stop without keeping DMA");
    BeforeWakeDevices = NULL;
    if (Hc->Running) {
        (void)DoStop(RDCU_FALSE);
    }
    Finish();
    CHECK(FhDmaLive == 0, "release returns every DMA block");
    NoViolation();
}

static void TestPowerFailure(int kind)
{
    RDCU_STATUS r;
    static const char *const names[] = {
        "0110 UHCI USBINTR mask owed", "0110 UHCI PIRQ mask owed",
        "0110 UHCI lost", "0110 UHCI gone at suspend", "0110 UHCI gone at resume",
        "0110 UHCI halt stalled", "0110 UHCI Command mask refused",
        "0110 UHCI lost without a proven halt", "0110 UHCI halt during powered sleep"
    };

    Fresh(names[kind]);
    FillStart(RDCU_IRQ_LINE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK, "started");
    if (kind == 0) U.IntrMaskStuck = 1;
    if (kind == 1) Host.PciFail = RDCU_E_IO;
    if (kind == 3) U.Dead = 1;
    if (kind == 5) U.HaltNever = 1;
    if (kind == 6) Host.PciIntxWriteFail = RDCU_E_IO;
    r = RdcuCtlSuspend(Ctl);
    if (kind == 2 || kind == 4 || kind == 7 || kind == 8) {
        CHECK(r == RDCU_OK, "suspended before wake fault");
        if (kind == 2) {
            U.Cmd = 0;
            U.Frbase = 0;
        } else if (kind == 7) {
            U.Cmd = CMD_RS;
            U.Halted = 0;
            U.HaltNever = 1;
        } else if (kind == 8) {
            int accesses = U.IoOps;

            U.Dead = 1;
            CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE && U.IoOps == accesses,
                  "halt cannot prove DMA without a powered register window");
            U.Dead = 0;
        } else {
            U.Dead = 1;
        }
        r = RdcuCtlResume(Ctl);
    }
    CHECK(r == (kind == 2 ? RDCU_E_LOST : (kind == 3 || kind == 4) ? RDCU_E_GONE : RDCU_E_FAILED),
          "power status reports injected fault");
    CHECK(!Hc->Sleeping && !Hc->Running && Host.StepCount > 2, "internal stop finished");
    CHECK((Hc->DmaKept != 0) == (kind == 3 || kind == 4 || kind == 5 || kind == 7 || kind == 8), "halt proof controls DMA lifetime");
    CHECK((Hc->Removed != 0) == (kind == 3 || kind == 4), "gone latched");
    if (kind == 0 || kind == 1) {
        CHECK(Hc->Irq.Armed, "source mask still owed after stop");
    }
    if (kind == 6) {
        CHECK(Hc->IrqCommand.PowerMaskOwed && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED,
              "PCI-only proof survives stop and a refused NONE retry");
    }
    U.IntrMaskStuck = 0;
    Host.PciFail = Host.PciIntxWriteFail = RDCU_OK;
    if (kind == 6) {
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->IrqCommand.PowerMaskOwed,
              "NONE clears the PCI proof once read back");
    }
    Finish();
    NoViolation();
}

/* Observe gate publication before the synchronized service returns. */
static void PowerClosedWindow(RDCU_HOST *host)
{
    (void)host;
    FhAfterIrqSync = NULL;
    CHECK(Hc->IrqWindowClosed && Hc->Sleeping, "sleep ISR gate published inside interrupt exclusion");
}

/* The wait hook runs at deferred level while work is parked. */
static void PowerFinalEvent(RDCU_HOST *host, void *ctx)
{
    int *fault = (int *)ctx;

    if (!(U.Cmd & CMD_EGSM)) {
        return;
    }
    host->WaitHook = NULL;
    switch (*fault) {
    case 0: U.Dead = 1; break;
    case 1: U.Cmd &= (USHORT)~CMD_EGSM; break;
    case 2: U.Sts |= STS_HSE; break;
    case 3:
        U.Cmd |= CMD_FGR;
        FhAfterIrqSync = PowerClosedWindow;
        break;
    }
}

static void TestPowerFinalProof(int fault)
{
    Fresh("0110 UHCI final powered read-back");
    CHECK(DoStart() == RDCU_OK, "started");
    Host.WaitHook = PowerFinalEvent;
    Host.WaitHookContext = &fault;
    CHECK(RdcuCtlSuspend(Ctl) == (fault == 0 ? RDCU_E_GONE : fault == 3 ? RDCU_OK : RDCU_E_FAILED),
          "final powered proof sees disappearance, state loss and fatal status, and accepts wake");
    CHECK(Hc->Running == (fault == 3), "only a valid wake state retains the running controller");
    CHECK(FhAfterIrqSync == NULL, "valid final proof uses interrupt exclusion");
    if (fault == 3) {
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "hardware-initiated wake can complete");
        DoStop(RDCU_FALSE);
    }
    Finish();
    NoViolation();
}

static int PowerCommandWrites;

static void PowerCountCommand(RDCU_HOST *host, RDCU_U32 offset, RDCU_U32 width)
{
    (void)host;
    if (offset == 5 && width == 1) {
        PowerCommandWrites++;
    }
}

static void TestPowerMessage(int fail)
{
    Fresh("0110 UHCI MESSAGE resume");
    FillStart(RDCU_IRQ_MESSAGE);
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    Host.Pci[5] &= (UCHAR)~4;
    U.IntrMaskStuck = fail;
    if (fail) {
        U.Intr = 0xF;
        U.Sts = STS_HSE;
        PciSet(0xC0, 0x2000);
        Host.PciFail = RDCU_E_IO;
    }
    PowerCommandWrites = 0;
    FhPciWriteHook = PowerCountCommand;
    CHECK(RdcuCtlResume(Ctl) == (fail ? RDCU_E_FAILED : RDCU_OK) &&
          PowerCommandWrites == 0 && !(Host.Pci[5] & 4),
          "MESSAGE resume leaves PCI Command bit 10 untouched through failure stop");
    FhPciWriteHook = NULL;
    U.IntrMaskStuck = 0;
    Host.PciFail = RDCU_OK;
    if (!fail) {
        DoStop(RDCU_FALSE);
    }
    Finish();
    NoViolation();
}

static int PowerStopPolls;

static void PowerStopPoll(RDCU_U32 us, void *ctx)
{
    int accesses = U.IoOps;

    (void)us;
    (void)ctx;
    PowerStopPolls++;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(Hc->Sleeping && U.IoOps == accesses,
          "deferred poll stays out of the failed-powered stop window");
}

/* A shared-line entry immediately after a D0 mask attempt with causes owed. */
static void PowerFailedWakeIrq(RDCU_HOST *host)
{
    (void)host;
    FhAfterIrqSync = NULL;
    CHECK(Hc->Sleeping && !Hc->IrqWindowClosed && RdcuCtlInterrupt(Ctl) == RDCU_TRUE,
          "failed D0 mask publishes powered eligibility before stop");
    U.Halted = 0;
    U.HaltAfter = 12;
}

static void TestPowerFailedWakeIrq(void)
{
    Fresh("0110 UHCI ISR and failed resume mask");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    U.Intr = 0xF;
    U.Sts = STS_HSE;
    PciSet(0xC0, 0x2000);
    Host.PciFail = RDCU_E_IO;
    U.IntrMaskStuck = 1;
    PowerStopPolls = 0;
    FhAfterIrqSync = PowerFailedWakeIrq;
    FhStallHook = PowerStopPoll;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED && PowerStopPolls > 0,
          "failed resume mask stops with the deferred gate in place");
    FhStallHook = NULL;
    U.IntrMaskStuck = 0;
    Host.PciFail = RDCU_OK;
    Finish();
    NoViolation();
}

/* Inspect the remaining causes after the D0 PIRQ mask was refused. */
static void PowerPartialMaskIrq(RDCU_HOST *host)
{
    if (!Hc->Shut) {
        return;
    }
    FhAfterIrqSync = NULL;
    CHECK(Hc->Sleeping && !Hc->IrqWindowClosed && U.Intr == 1 &&
          (PciWord(0xC0) & 0x2000) && host->PciFail == RDCU_E_IO,
          "powered window owes the PIRQ mask and USBINTR bit zero");
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && U.Sts == STS_RD,
          "disabled Resume Detect alone does not claim the line");
    U.Sts = STS_RD | STS_ERR;
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && U.Sts == STS_RD,
          "the handler acknowledges only USB Error Interrupt");
    U.Sts = STS_RD | STS_HSE;
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && U.Sts == STS_RD,
          "Host System Error can still assert the line");
}

static void TestPowerPartialMaskIrq(void)
{
    Fresh("UHCI partial USBINTR mask at D0");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    U.Intr = 0xF;
    U.IntrMaskKeep = 1;
    U.Sts = STS_RD;
    PciSet(0xC0, 0x2000);
    Host.PciFail = RDCU_E_IO;
    FhAfterIrqSync = PowerPartialMaskIrq;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED && FhAfterIrqSync == NULL,
          "D0 refuses resume with the partial mask");
    FhAfterIrqSync = NULL;
    U.IntrMaskKeep = 0;
    Host.PciFail = RDCU_OK;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "retry proves both masks");
    Finish();
    NoViolation();
}

/* Interrupt context immediately after the resume mask step. */
static void PowerUnreadableStatusIrq(RDCU_HOST *host)
{
    (void)host;
    FhAfterIrqSync = NULL;
    CHECK(!U.ResumeStatusMiss && !Hc->IrqWindowClosed &&
          RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HSE),
          "open PIRQ lets the ISR claim and acknowledge HSE");
}

static void TestPowerUnreadableStatus(void)
{
    Fresh("0110 UHCI unreadable resume status");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    U.Sts = STS_HSE;
    U.ResumeStatusMiss = 1;
    PciSet(0xC0, 0x2000);
    Host.PciFail = RDCU_E_IO;
    FhAfterIrqSync = PowerUnreadableStatusIrq;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED && FhAfterIrqSync == NULL &&
          Hc->Irq.Armed && (PciWord(0xC0) & 0x2000),
          "powered stop leaves the refused PIRQ mask owed");
    Host.PciFail = RDCU_OK;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "NONE masks PIRQ");
    Finish();
    NoViolation();
}

/* The modeled halt leaves during the stop's first drain sleep. */
static void PowerWindowHaltLeave(RDCU_HOST *host, void *ctx)
{
    (void)ctx;
    host->WaitHook = NULL;
    CHECK(Hc->IrqWindowClosed && Hc->HaltAdmission == 0,
          "window still closed while the stop drains the halt");
    UsbCtlHaltLeave(Hc);
}

/* After the excluded stop mask attempt, before the backend stop. */
static void PowerStopWindowOpened(RDCU_HOST *host)
{
    (void)host;
    FhAfterIrqSync = NULL;
    CHECK(Hc->HaltAdmission == (RDCU_U32)-1, "stop mask runs after halt drain");
    CHECK(!Hc->IrqWindowClosed, "powered stop reopens the ISR window under exclusion");
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(U.Sts & STS_HSE),
          "ISR claims and acknowledges the source whose mask is owed");
}

/* Admit the halt just after the suspend closes the ISR window. */
static void PowerWindowHalt(RDCU_HOST *host)
{
    if (!Hc->IrqWindowClosed) {
        return;
    }
    CHECK(UsbCtlHaltEnter(Hc), "halt admitted at final suspend proof");
    (void)RdcuSvcAtomicXchg(&UHCP(Hc)->HostHalt, 1);
    host->WaitHook = PowerWindowHaltLeave;
    PciSet(0xC0, (USHORT)(PciWord(0xC0) | 0x2000));
    host->PciFail = RDCU_E_IO;
    U.Sts |= STS_HSE;
    FhAfterIrqSync = PowerStopWindowOpened;
}

/* Serialized work, with interrupt and halt interleavings driven by hooks. */
static void TestPowerFailedSuspendIrq(void)
{
    Fresh("0110 UHCI halt after suspend closes the ISR window");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started");
    FhAfterIrqSync = PowerWindowHalt;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_FAILED && !Hc->Running && Hc->Irq.Armed &&
          Host.WaitHook == NULL && FhAfterIrqSync == NULL,
          "failed suspend drains the halt and stops with the mask owed");
    Host.PciFail = RDCU_OK;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed,
          "NONE retries and proves the owed source mask");
    Finish();
    NoViolation();
}

static int PowerWaitAccesses;

static void PowerHaltStalled(RDCU_U32 us, void *ctx)
{
    (void)us;
    (void)ctx;
    if (PowerWaitAccesses < 0) {
        PowerWaitAccesses = U.IoOps;
    }
}

/* Stop runs while the admitted halt is paused before its cancellation mark. */
static void PowerHaltInterrupted(volatile RDCU_U32 *word, RDCU_U32 value, void *ctx)
{
    unsigned pci;

    (void)ctx;
    if (word != &UHCP(Hc)->HostHalt || !value) {
        return;
    }
    FhXchgHook = NULL;
    CHECK(Hc->HaltAdmission == 1, "halt admits its window use before publishing cancellation");
    PowerWaitAccesses = -1;
    FhStallHook = PowerHaltStalled;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_FAILED && Hc->DmaKept && !Hc->Running &&
          Hc->HaltMaskDeferred && PowerWaitAccesses == U.IoOps,
          "timed-out halt exclusion retires with DMA kept and skips the register window");
    FhStallHook = NULL;
    pci = Host.PciReads + Host.PciWrites;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED,
          "NONE reports the owed mask while the halt is still admitted");
    CHECK(PowerWaitAccesses == U.IoOps && Host.PciReads + Host.PciWrites == pci,
          "NONE touches neither registers nor PCI while the halt is still admitted");
}

/* The host sleep can run deferred work before the admitted halt leaves. */
static void PowerHaltLeavesDuringSleep(RDCU_HOST *host, void *ctx)
{
    int accesses = U.IoOps;

    (void)ctx;
    host->WaitHook = NULL;
    CHECK(Hc->HaltAdmission == 0 && Hc->Sleeping &&
          FhContext() == FH_CTX_DEFERRED && !FhCtlHeld(),
          "host sleep runs deferred work with the register gate closed");
    RdcuCtlDeferred(Ctl);
    CHECK(U.IoOps == accesses, "deferred run during the wait leaves registers alone");
    FhSetContext(FH_CTX_WORK);
    UsbCtlHaltLeave(Hc);
}

/* Work context, with an admitted halt paused before its register access. */
static void TestPowerHaltDrainSleep(void)
{
    Fresh("0110 UHCI halt drain yields to the host");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && UsbCtlHaltEnter(Hc), "started with a halt admitted");
    Hc->Failed = 1;
    Host.WaitHook = PowerHaltLeavesDuringSleep;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_FAILED && Host.WaitHook == NULL &&
          !Hc->Running && !Hc->DmaKept && !Hc->HaltMaskDeferred,
          "host sleep lets the halt leave before the proven stop");
    Finish();
    NoViolation();
}

/* A one-millisecond host sleep can return after a longer scheduling turn. */
static void PowerHaltSlowSleep(RDCU_HOST *host, void *ctx)
{
    (void)host;
    (void)ctx;
    FhSetClock(RdcuSvcClockMs() + 15);
}

/* Work context, with a halt that stays admitted beyond the drain budget. */
static void TestPowerHaltDrainDeadline(void)
{
    ULONG started;
    ULONG elapsed;

    Fresh("0110 UHCI halt drain with late host sleeps");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && UsbCtlHaltEnter(Hc), "started with a halt admitted");
    Hc->Failed = 1;
    Host.WaitHook = PowerHaltSlowSleep;
    started = RdcuSvcClockMs();
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_FAILED && Hc->DmaKept && Hc->HaltMaskDeferred,
          "past the deadline the stop keeps DMA and defers masking");
    elapsed = RdcuSvcClockMs() - started;
    CHECK(elapsed > 100 && elapsed <= 116, "drain ends on the first late wake past its time budget");
    UsbCtlHaltLeave(Hc);
    Host.WaitHook = NULL;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "mask retried after the halt leaves");
    Finish();
    NoViolation();
}

/* Work context, after a failed power transition has proved the halt. */
static void TestPowerHaltAfterStop(void)
{
    int accesses;

    Fresh("0110 UHCI halt after a proven power stop");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started");
    Hc->Failed = 1;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_FAILED && !Hc->Running && !Hc->DmaKept &&
          Hc->HaltAdmission == (RDCU_U32)-1, "failure stop closed halt admission and proved the halt");
    accesses = U.IoOps;
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE, "late halt returns the existing proof");
    CHECK(!Hc->DmaKept && !Host.DmaKept && U.IoOps == accesses,
          "late halt needs neither DMA retention nor register access");
    Finish();
    NoViolation();
}

static void TestPowerHaltAdmission(void)
{
    Fresh("0110 UHCI halt admission and failure stop");
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK, "started");
    U.IntrMaskStuck = 1;
    FhXchgHook = PowerHaltInterrupted;
    (void)RdcuCtlHalt(Ctl);
    CHECK(FhXchgHook == NULL && Hc->HaltAdmission == (RDCU_U32)-1 && Host.DmaKept == 1,
          "halt user drained after the stop's DMA-kept notice");
    U.IntrMaskStuck = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "NONE retries the mask after the user leaves");
    Finish();
    NoViolation();
}

/* Work context. Settle the hardware by wall time independently of the
   clock steps that govern the Windows host's sleeps. */
static void TestHealthyStartReset(RDCU_U32 settleUs, RDCU_U32 step)
{
    RDCU_U32 expectedReset, expectedTotal, total;
    int qualified = step == 0;
    int pollSleeps = qualified || settleUs > 1000;

    Fresh("UHCI healthy start register timing");
    Host.WaitHook = NULL;
    Host.PumpPeriodMs = qualified ? 10 : 0;
    Host.SleepGuardMs = step;
    Start.ClockResolutionMs = FhClockStep = step;
    Start.Caps = qualified ? RDCU_CAP_SEGMENT_BOUNDED :
                             RDCU_CAP_WORK_THREAD | RDCU_CAP_INTX_OWNED;
    U.ResetSettleUs = settleUs;
    if (!pollSleeps) {
        Start.Size = sizeof(Start) - 4;
        CHECK(DoStart() == RDCU_E_PARAM && FhStalls == 0 && Host.Sleeps == 0,
              "UHCI rejects a short start before waiting");
        Start.Size = sizeof(Start);
    }
    CHECK(DoStart() == RDCU_OK, "healthy UHCI starts");
    total = FhWallUs();
    U.ResetSettleUs = 0;
    expectedReset = settleUs > 1000 ? 32000UL : 1000UL;
    expectedTotal = qualified ? 25000UL : (pollSleeps ? 144000UL : 70000UL);
    printf("UHCI step %lu settle %lu: reset %lu/%d, %u stalls, total %lu/%d\n",
           step, settleUs, U.ResetObservedUs, U.ResetSleeps, U.ResetStalls, total, Host.Sleeps);
    CHECK(U.ResetObservedUs == expectedReset && U.ResetSleeps == pollSleeps &&
          U.ResetStalls == (qualified ? 0U : 50U),
          qualified ? "UHCI qualified HCRESET parks on the first unsettled read" :
          (pollSleeps ? "UHCI slow Windows HCRESET parks after the stall budget" :
                        "UHCI fast Windows HCRESET avoids a sleep"));
    CHECK(total == expectedTotal && Host.Sleeps == 3 + pollSleeps,
          "UHCI healthy start accounts for every sleep");
    if (qualified)
        CHECK(Host.Parks == 4 && FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US,
              "UHCI qualified healthy start keeps its park count and segment stall cap");
    CHECK(DoStop(RDCU_FALSE), "healthy start stops");
    Finish();
    NoViolation();
}

/* Work context. Exercise both exact deadlines and a full late pump wake. */
static void TestStartResetBound(ULONG late, int clears)
{
    ULONG upper, elapsed;
    RDCU_STATUS result;

    Fresh("start HCRESET deadline and reservation");
    Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
    Host.WaitHook = NULL;
    Host.PumpPeriodMs = 10;
    Host.WakeLateMs = late;
    U.ResetStuck = !clears;
    U.ResetClearMs = clears ? UHCI_RESET_WAIT_MS : 0;
    upper = UHCI_RESET_WAIT_MS + 1 + 1 + 1 + late; /* timeout, clock, step, sleep, dispatch */
    result = DoStart();
    elapsed = RdcuSvcClockMs();
    CHECK(result == (clears ? RDCU_OK : RDCU_E_IO), "UHCI reset deadline gives the expected result");
    CHECK(U.ResetLastRead >= UHCI_RESET_WAIT_MS &&
          U.ResetLastRead <= (late ? upper : UHCI_RESET_WAIT_MS),
          late ? "UHCI late reset poll stays in bounds" : "UHCI reset poll ends at its deadline");
    CHECK(Host.Parks == 2 + (UHCI_RESET_WAIT_MS + late) / (1 + late) + clears,
          late ? "UHCI late wake parks once per probe" :
          "UHCI reset polls park and the three fixed sleeps keep their places");
    CHECK(elapsed >= UHCI_BEFORE_RESET_MS + UHCI_GLOBAL_RESET_MS + U.ResetLastRead +
                         (clears ? UHCI_RUN_SETTLE_MS : 0) &&
          elapsed <= UHCI_BEFORE_RESET_MS + UHCI_GLOBAL_RESET_MS + upper +
                         (clears ? UHCI_RUN_SETTLE_MS : 0) + (2 + clears) * late,
          "UHCI start and cleanup fit the elapsed bound");
    /* Charge the schedule's one frame page and the small QHs, including
       writes to the schedule, at one microsecond per 16 bytes. */
    CHECK(FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US &&
          FhStartPeak.BytesZeroed <= 4 * RDCU_PAGE_SIZE &&
          FhStartPeak.MetadataOps <= 2 * (FH_DMA_MAX + 1) &&
          FhStartPeak.StallUs + FhStartPeak.MetadataOps +
              (FhStartPeak.BytesZeroed + RDCU_PAGE_SIZE + (USB_SCHED_NODES + 2) * 32) / 16 <= 1500,
          "UHCI start segment fits stall and work caps");
    if (result == RDCU_OK) {
        CHECK(DoStop(RDCU_FALSE), "started controller stops");
    } else {
        CHECK(!FhDmaLive && !Hc->DmaKept && !(PciWord(4) & 4),
              "reset timeout leaves no schedule or bus mastering");
    }
    Finish();
    CHECK(!FhMemLive && !FhDmaLive, "reset case releases every allocation");
    NoViolation();
}

/* Deferred context. Protect the fixture against an unbounded reset wait. */
static void BoundFrozenReset(RDCU_HOST *host, void *context)
{
    (void)context;
    if (host->Sleeps > 625) {
        CHECK(0, "UHCI frozen reset poll exceeded its bound");
        exit(1);
    }
}

/* Work context. A poll that stops parking must also fail promptly. */
static void BoundFrozenResetStall(RDCU_U32 us, void *context)
{
    StallSeen(us, context);
    if (FhStalls > 1000) {
        CHECK(0, "UHCI frozen reset stall poll exceeded its bound");
        exit(1);
    }
}

/* Work context. Reset remains asserted even though every sleep elapses. */
static void TestFrozenReset(void)
{
    ULONG logLevel = UsbDebugLevel;
    RDCU_STATUS result;

    Fresh("fixed UHCI start reset");
    Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
    Host.WaitHook = BoundFrozenReset;
    FhStallHook = BoundFrozenResetStall;
    U.ResetStuck = 1;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = 0;
    FhClockFrozen = 1;
    result = DoStart();
    CHECK(result == RDCU_E_IO && Host.Sleeps == 625 && FhLogLines == 1 &&
          !strcmp(FhLogLast, "start.reg.poll.cap") &&
          !FhDmaLive && !Hc->DmaKept && !(PciWord(4) & 4),
          "UHCI frozen reset times out and releases start resources");
    FhStallHook = StallSeen;
    FhClockFrozen = 0;
    UsbDebugLevel = logLevel;
    Finish();
    NoViolation();
}

/* Work context. Cancellation on the first sleep of the reset poll. */
static void TestStartResetCancel(RDCU_U32 reason)
{
    RDCU_STATUS result;
    int i, allowed = 1;

    Fresh("cancel while HCRESET is set");
    Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
    U.ResetStuck = 1;
    Host.PumpPeriodMs = 10;
    Host.CancelAtSleep = 3;
    Host.CancelAtSleepReason = reason;
    result = DoStart();
    CHECK(result == (reason == RDCU_CANCEL_GONE ? RDCU_E_GONE : RDCU_E_CANCELLED) &&
          Host.CancelAtSleep == 0 && Host.Parks == 2,
          reason == RDCU_CANCEL_GONE ? "UHCI reset reports cancellation by removal" :
          "UHCI reset obeys the cancel word");
    for (i = U.ResetWriteEnd; i < U.LogCount; i++) {
        if (U.LogVal[i] != 0 || (U.LogPort[i] != UR_USBCMD && U.LogPort[i] != UR_USBINTR))
            allowed = 0;
    }
    CHECK(allowed && U.ResetWriteEnd != 0 && Host.StepCount == 1 && !FhDmaLive,
          "cancelled reset writes only the halt and interrupt mask");
    CHECK(RdcuSvcClockMs() <= 22 + 51 && !FhStalls, "cancelled reset cleanup stays within the stop bound");
    Finish();
    CHECK(!FhMemLive && !FhDmaLive, "cancelled reset leaves no allocations");
    NoViolation();
}

/* Work context as the host rejects the final step after Run/Stop was set. */
static void RejectAfterRun(RDCU_HOST *host, void *context)
{
    (void)context;
    if (U.Cmd & CMD_RS) {
        U.HaltNever = 1;
        U.PowerTest = 1;
        host->StepAnswer[RDCU_STEP_BEFORE_ENABLE] = RDCU_E_IO;
    }
}

/* Work context. Failure cleanup and a bounded stop under a set cancel word. */
static void TestStartResetCleanup(int fail)
{
    RDCU_STATUS result;
    int dma;

    Fresh("UHCI halt proof, mask and keep");
    Host.PumpPeriodMs = 10;
    FillStart(RDCU_IRQ_LINE);
    if (fail)
        Host.WaitHook = RejectAfterRun;
    result = DoStart();
    if (!fail) {
        U.HaltNever = 1;
        U.PowerTest = 1;
        CHECK(result == RDCU_OK && !DoStop(RDCU_FALSE), "unproven stop with cancel set");
        CHECK(U.MaskProven && U.Intr == 0 && !(PciWord(0xC0) & 0x2000),
              "UHCI stop reads back its register and PCI masks");
    } else {
        CHECK(result == RDCU_E_IO && RdcuSvcClockMs() <= 24 + 51,
              "UHCI failed-start cleanup fits the stop bound");
    }
    CHECK(Host.Sleeps == 3 && Host.Parks == 3 && FhStalls == 500 && FhStartPeak.StallUs == 50000,
          fail ? "UHCI failed start uses bounded stop stalls" :
          "UHCI cleanup uses the bounded stop stalls without parking");
    dma = FhDmaLive;
    CHECK(dma > 0 && Host.DmaKept == 1 && Hc->DmaKept,
          fail ? "UHCI failed-start keep reaches the DMA owner" : "UHCI retention reaches the DMA owner");
    Finish();
    CHECK(FhDmaLive == dma && Host.DmaKept == 1, "kept DMA survives release and destroy");
    NoViolation();
}

/* Work context. Fill the fake's one-run slots with single-page runs to
   leave exactly the advertised number of pages available to the start. */
static void TestDmaNeed(int shortRange)
{
    RDCU_HOST other;
    RDCU_DMA_NEED need;
    RDCU_DEVADDR phys;
    RDCU_STATUS result;
    void *pages[FH_DMA_MAX];
    int i, reserved, dmaBefore, io, sleeps;
    unsigned stalls;
    unsigned pci;

    Fresh("UHCI DMA admission");
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && !need.Exact &&
          need.Base == 2 && need.PerDevice == 38 &&
          need.PerBulkPipe == 1 + UHCI_DMA_PAGES(UHCI_BULK_TDS(UHCI_BULK_MIN_PACKET) * TD_SIZE) &&
          need.PerIntPipe == 2 && need.Align == 65536 && need.Boundary == 65536 &&
          need.Margin == 15 * USB_MAX_DEVICES, shortRange ? "short UHCI start has the same admission figure" :
          "UHCI publishes its class DMA sizes before mapping");
    FhHostInit(&other);
    reserved = FH_DMA_MAX - 1;
    for (i = 0; i < reserved; i++) {
        pages[i] = RdcuSvcDmaAlloc(&other, RDCU_PAGE_SIZE, RDCU_PAGE_SIZE, RDCU_PAGE_SIZE, &phys);
        CHECK(pages[i] != NULL, "reserve one fake DMA page");
    }
    if (!shortRange) {
        RdcuSvcDmaFree(&other, pages[1], RDCU_PAGE_SIZE);
        pages[1] = NULL;
    }
    dmaBefore = FhDmaLive;
    Host.PumpPeriodMs = 10;
    memset(&FhStartPeak, 0, sizeof(FhStartPeak));
    memset(&FhStartCurrent, 0, sizeof(FhStartCurrent));
    result = DoStart();
    CHECK(result == (shortRange ? RDCU_E_NOMEM : RDCU_OK), "UHCI start fits exactly two DMA pages");
    if (result == RDCU_OK) {
        CHECK(FhStartPeak.MetadataOps <= 2 * (FH_DMA_MAX + 1) &&
              FhStartPeak.MetadataOps + UHCI_FRAME_BYTES / 16 +
                  ((USB_SCHED_NODES + UHCI_ASYNC_QHS) * UHCI_QH_SIZE) / 16 <= 1500,
              "UHCI fragmented start fits the metadata and callback caps");
        io = U.LogCount;
        pci = Host.PciWrites;
        sleeps = Host.Sleeps;
        stalls = FhStalls;
        CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && need.Exact &&
              need.Base == (RDCU_U32)(FhDmaLive - dmaBefore),
              "UHCI publishes its exact mapped DMA sizes");
        CHECK(U.LogCount == io && Host.PciWrites == pci && Host.Sleeps == sleeps && FhStalls == stalls,
              "the DMA query writes no register and never waits");
        U.Dead = 1;
        CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_E_GONE && U.LogCount == io,
              "the DMA query reports nonresponding hardware without writing it");
        CHECK(!DoStop(RDCU_TRUE) && RdcuCtlDmaNeed(Ctl, &need) == RDCU_E_GONE,
              "the DMA query reports a gone UHCI controller");
    } else {
        CHECK(!(PciWord(4) & 4) && !Hc->Running, "short DMA range unwinds the start");
    }
    for (i = 0; i < reserved; i++) {
        if (pages[i] != NULL)
            RdcuSvcDmaFree(&other, pages[i], RDCU_PAGE_SIZE);
    }
    Finish();
    CHECK(!shortRange || (!FhDmaLive && !FhMemLive), "short DMA range releases every allocation");
    NoViolation();
}

/* Work context. A full endpoint address set with the default pipe, two
   worst-size full-speed bulk pools and the largest configuration run. */
static void TestDmaNeedPipes(void)
{
    RDCU_DMA_NEED need;
    USB_DEV *dev;
    USB_PIPE pipes[30];
    UCHAR ep[] = {7, USB_DT_ENDPOINT, 0, USB_EP_INTERRUPT, 8, 0, 32};
    RDCU_U32 base;
    ULONG phys;
    void *bounce;
    int i;

    Fresh("UHCI DMA sizing with all nonzero endpoint addresses");
    CHECK(DoStart() == RDCU_OK, "started for pipe sizing");
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK &&
          need.PerBulkPipe == 1 + UHCI_DMA_PAGES(UHCI_BULK_TDS(UHCI_BULK_MIN_PACKET) * TD_SIZE) &&
          need.PerIntPipe == 1 + UHCI_DMA_PAGES(UHCI_INT_TDS * TD_SIZE) &&
          UHCI_BULK_TDS(64) == UHCI_QUEUE_TDS,
          "published UHCI pipe sizing uses the descriptor pool sizes");
    dev = Attach();
    if (dev == NULL) {
        CHECK(0, "UHCI sizing device attaches");
    } else {
        for (i = 0; i < 30; i++) {
            ep[2] = (UCHAR)((i % 15) + 1 + (i >= 15 ? 0x80 : 0));
            ep[3] = i % 15 == 0 ? USB_EP_BULK : USB_EP_INTERRUPT;
            CHECK(UsbOpenPipe(dev, &pipes[i], ep) == USB_OK,
                  "open the UHCI endpoint using its production pool");
        }
        base = FhDmaNext;
        bounce = HsPageAlloc(Hc, 0xFFFFUL, &phys);
        CHECK(bounce != NULL && (phys & (need.Align - 1)) == 0 &&
              (phys & (need.Boundary - 1)) + 0xFFFFUL <= need.Boundary,
              "the largest configuration run fits its alignment and boundary");
        CHECK(FhDmaLive - 1 + (FhDmaNext - base + RDCU_PAGE_SIZE - 1) / RDCU_PAGE_SIZE <=
              need.Base + need.PerDevice + 2 * need.PerBulkPipe + 28 * need.PerIntPipe + need.Margin,
              "the device and pipe set fits the UHCI DMA estimate");
        if (bounce != NULL)
            HsPageFree(Hc, bounce, 0xFFFFUL);
        for (i = 0; i < 30; i++) {
            if (pipes[i].Opened)
                UsbClosePipe(&pipes[i]);
        }
    }
    CHECK(DoStop(RDCU_FALSE), "stop after sizing the endpoint set");
    Finish();
    CHECK(!FhDmaLive && !FhMemLive, "all device and pipe sizing allocations returned");
    NoViolation();
}

static UQH *QueueStart(USB_PIPE *pipe, const UCHAR *ep, const char *name)
{
    USB_DEV *dev;

    Fresh(name);
    CHECK(DoStart() == RDCU_OK, "started with queue hardware");
    dev = Attach();
    CHECK(dev != NULL, "attached for queue cases");
    memset(pipe, 0, sizeof(*pipe));
    CoOrderN = 0;
    CoCancelFrom = -1;
    if (dev == NULL)
        return NULL;
    CHECK(UsbOpenPipe(dev, pipe, ep) == USB_OK, "opened queue pipe");
    CHECK(Hc->QueueOk, "UHCI advertises queued transfers");
    return pipe->HcPriv;
}

static void QueueFinish(USB_PIPE *pipe)
{
    if (pipe->Opened)
        UsbClosePipe(pipe);
    CHECK(DoStop(RDCU_FALSE), "queue controller stopped");
    Finish();
    NoViolation();
    CHECK(!FhDmaLive && !FhMemLive, "queue allocations returned");
}

static const UCHAR EpBulkOut[7] = { 7, 5, 0x02, 2, 64, 0, 0 };

static void TestQueueDepth(const UCHAR *ep)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, ep, "queued depth and completion order");
    QFAKE_UHCI model;
    ULONG len = ep[3] == 3 ? 8 : 64;
    int i;

    if (q != NULL) {
        QueueModel(&model, q);
        for (i = 0; i < 3; ++i)
            CHECK(CoSubmitBytes(i, &pipe, len) == USB_OK, "three requests accepted before hardware advances");
        CHECK(q->Used == 3 && q->Peak == 3 && q->Depth == 3, "queue reaches depth three");
        if (ep[3] == 3) {
            for (i = 0; i < 3; ++i)
                CHECK(QfakeUhciVisit(&model, 3) == 1, "interrupt visit advances one TD");
        } else {
            CHECK(QfakeUhciVisit(&model, 3) == 3, "bulk visit follows the whole depth-first chain");
        }
        CoDeferred();
        for (i = 0; i < 3; ++i)
            CHECK(CoDone[i] == 1 && CoOrder[i] == i + 1 &&
                  CoStatus[i] == USB_OK && Cox[i].Actual == len,
                  "one successful callback per request in order");
    }
    QueueFinish(&pipe);
}

static void TestQueueShort(int packet)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "short packet and split element writeback");
    QFAKE_UHCI model;
    volatile RDCU_U32 *next;
    ULONG element;
    ULONG rest[2] = { 0, 0 };
    int i;

    if (q != NULL && CoSubmitBytes(0, &pipe, 192) == USB_OK &&
        CoSubmit(1, &pipe) == USB_OK && CoSubmit(2, &pipe) == USB_OK) {
        QueueModel(&model, q);
        CHECK(QfakeUhciVisit(&model, packet) == (unsigned)packet, "packets before the short complete");
        CHECK(QfakeUhciFetch(&model), "short TD fetched");
        for (i = packet + 1; i < 3; ++i)
            rest[i - packet - 1] = q->Chain[i];
        if (model.Fetched != NULL) {
            element = q->Qh[1];
            QfakeUhciStatus(&model, 5, 0);
            CHECK(model.Advance == (packet == 2), "SPD stops only an interior short");
            if (packet == 2) {
                CoDeferred();
                CHECK(q->Qh[1] == element, "poll leaves split element writeback alone");
                QfakeUhciElement(&model);
            } else {
                QfakeUhciElement(&model);
                CHECK(q->Qh[1] == element, "interior short leaves hardware element in place");
                CoDeferred();
                CHECK(!(q->Td[rest[0]][1] & TD_ACTIVE) &&
                      (packet == 1 || !(q->Td[rest[1]][1] & TD_ACTIVE)),
                      "an interior short makes the transfer's unrun TDs inactive");
            }
            if (QfakeUhciFetch(&model)) {
                next = model.Fetched;
                CHECK(((next[2] >> 19) & 1) == (ULONG)((packet + 1) & 1),
                      "successor toggle follows the short packet");
                QfakeUhciStatus(&model, 64, 0);
                QfakeUhciElement(&model);
            } else {
                CHECK(0, "successor runnable after a short");
            }
            CHECK(QfakeUhciVisit(&model, 2) == 1, "third transfer remains reachable after a short");
            CoDeferred();
            CHECK(Cox[0].Actual == (ULONG)(64 * packet + 5), "short byte count");
            for (i = 0; i < 3; ++i)
                CHECK(CoDone[i] == 1 && CoOrder[i] == i + 1 && CoStatus[i] == USB_OK,
                      "short and its successors end successfully in order");
        }
    } else {
        CHECK(0, "three requests queue for short-packet case");
    }
    QueueFinish(&pipe);
}

static void TestQueueRestart(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "append after the controller fetched terminate");
    QFAKE_UHCI model;

    if (q != NULL && CoSubmit(0, &pipe) == USB_OK) {
        QueueModel(&model, q);
        CHECK(QfakeUhciFetch(&model), "old last TD fetched before append");
        CHECK(CoSubmit(1, &pipe) == USB_OK, "append while old last TD fetched");
        if (model.Fetched != NULL) {
            QfakeUhciStatus(&model, 64, 0);
            QfakeUhciElement(&model);
            CHECK(q->Qh[1] == LINK_T, "cached terminate overwrites the element");
            CoDeferred();
            CHECK(QfakeUhciVisit(&model, 2) == 1, "poll restarts a lost append");
            CoDeferred();
            CHECK(CoDone[0] == 1 && CoDone[1] == 1, "both restart requests end once");
        }
    }
    QueueFinish(&pipe);
}

static void TestQueueCancel(int victim, int progress)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "one marked request in a live queue");
    QFAKE_UHCI model;
    RDCU_U32 nb = 0;
    int i, sleeps, order = 1;
    unsigned count = 2;

    if (q != NULL && CoSubmitBytes(0, &pipe, progress == 1 ? 128 : 64) == USB_OK &&
        CoSubmit(1, &pipe) == USB_OK && CoSubmit(2, &pipe) == USB_OK) {
        QueueModel(&model, q);
        if (progress)
            CHECK(QfakeUhciVisit(&model, 1) == 1, "oldest made one packet of progress");
        if (progress == 2) {
            CoDeferred();
            CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && q->Used == 2,
                  "poll retires the oldest request before cancellation");
            CHECK(Cox[1].Hc[0] == 0 && Cox[2].Hc[0] == 1,
                  "poll rebases surviving transfer ranges");
            ++order;
            count = 1;
        }
        sleeps = Host.Sleeps;
        CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[victim]), "mark exactly one queued request");
        UsbCtlWork(Hc, &nb);
        CoDeferred();
        CHECK(Host.Sleeps == sleeps + 1, "marked cancellation waits once");
        CHECK(CoDone[victim] == 1 && CoStatus[victim] == USB_ERR_ABORTED, "only requested transfer aborted");
        CHECK(q->Depth == count, "queue depth counts the surviving transfers");
        if (victim == 2) {
            CHECK(q->Used && q->Td[q->Chain[q->Used - 1]][0] == LINK_T,
                  "cancelling the youngest terminates the surviving tail");
        }
        CHECK(QfakeUhciFetch(&model), "survivor reachable after cancellation");
        if (model.Fetched != NULL) {
            CHECK(((model.Fetched[2] >> 19) & 1) == (ULONG)(progress != 0),
                  "first survivor has the device toggle");
            QfakeUhciStatus(&model, 64, 0);
            QfakeUhciElement(&model);
            --count;
        }
        CHECK(QfakeUhciVisit(&model, 4) == count, "remaining links bypass cancelled transfer");
        CoDeferred();
        for (i = 0; i < 3; ++i) {
            if (i != victim && !(i == 0 && progress == 2)) {
                CHECK(CoDone[i] == 1 && CoStatus[i] == USB_OK && CoOrder[i] == ++order &&
                      Cox[i].Actual == (ULONG)(i == 0 && progress == 1 ? 128 : 64),
                      "surviving transfers complete once in order with the right bytes");
            }
        }
        if (victim == 2) {
            CHECK(q->Used == 0 && CoSubmitBytes(3, &pipe, 128) == USB_OK &&
                  QfakeUhciVisit(&model, 4) == 2,
                  "a transfer appended after the survivors runs");
            CoDeferred();
            CHECK(CoDone[3] == 1 && CoStatus[3] == USB_OK && Cox[3].Actual == 128,
                  "the appended transfer completes");
        }
    } else {
        CHECK(0, "three requests queue for cancellation");
    }
    QueueFinish(&pipe);
}

static void TestQueueError(ULONG error, LONG status, int reset)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "error stops a nonempty queue");
    QFAKE_UHCI model;
    RDCU_U32 nb = 0;
    int i;

    if (q != NULL && CoSubmit(0, &pipe) == USB_OK && CoSubmit(1, &pipe) == USB_OK &&
        CoSubmit(2, &pipe) == USB_OK) {
        QueueModel(&model, q);
        CHECK(QfakeUhciFetch(&model), "error TD fetched");
        if (model.Fetched != NULL) {
            QfakeUhciStatus(&model, 0, error);
            QfakeUhciElement(&model);
        }
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == status, "oldest ends with hardware error");
        CHECK(CoSubmit(3, &pipe) == USB_OK, "stopped queue accepts a fourth transfer");
        CHECK(q->Used == 3 && pipe.Toggle == 0 &&
              ((q->Td[q->Chain[0]][2] >> 19) & 1) == 0 && ((q->Td[q->Chain[1]][2] >> 19) & 1) == 1 &&
              ((q->Td[q->Chain[2]][2] >> 19) & 1) == 0,
              "error retoggles the stopped successors from the device toggle");
        CHECK(!QfakeUhciFetch(&model), "error leaves younger requests stopped");
        if (reset) {
            UsbResetPipeToggle(&pipe);
        } else {
            for (i = 1; i < 4; ++i) {
                CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[i]), "mark stopped request");
                UsbCtlWork(Hc, &nb);
                CHECK(!QfakeUhciFetch(&model), "partial cancellation keeps the pipe stopped");
            }
        }
        CHECK(!q->Stopped && q->Qh[1] == LINK_T, "cancel that empties the queue clears Stopped");
        CoDeferred();
        for (i = 1; i < 4; ++i)
            CHECK(CoDone[i] == 1 && CoStatus[i] == USB_ERR_ABORTED, "stopped requests end once");
        CHECK(CoSubmit(0, &pipe) == USB_OK && QfakeUhciFetch(&model),
              "empty stopped queue can run again");
        if (model.Fetched != NULL) {
            CHECK(((model.Fetched[2] >> 19) & 1) == 0, "next packet starts with DATA0");
            QfakeUhciStatus(&model, 64, 0);
            QfakeUhciElement(&model);
        }
        CoDeferred();
    } else {
        CHECK(0, "three requests queue for error case");
    }
    QueueFinish(&pipe);
}

static void TestQueueFull(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpInt, "full queue and held request");
    QFAKE_UHCI model;
    USB_XFER x[8];
    ULONG before[8][16], qh[2];
    USHORT chain[8], freeSlots[8], lengths[8];
    ULONG used, i, freeN, depth, peak, toggle;
    int full = 1;

    if (q != NULL) {
        CHECK(q->NTd == 8, "interrupt pool has eight slots");
        QueueModel(&model, q);
        for (i = 0; i < 8; ++i) {
            Xfer(&x[i], &pipe, 0x00120000UL + i * 64, 8);
            if (UsbSubmit(&x[i]) != USB_OK)
                full = 0;
        }
        CHECK(full, "interrupt pool fills with single packet transfers");
        if (full && q->NTd == 8) {
            for (i = 0; i < 8; ++i)
                memcpy(before[i], q->Td[i], sizeof(before[i]));
            memcpy(qh, q->Qh, sizeof(qh));
            memcpy(chain, q->Chain, sizeof(chain));
            memcpy(freeSlots, q->Free, sizeof(freeSlots));
            memcpy(lengths, q->TdLen, sizeof(lengths));
            used = q->Used;
            freeN = q->FreeN;
            depth = q->Depth;
            peak = q->Peak;
            toggle = q->TogQ;
            CHECK(CoSubmitBytes(0, &pipe, 8) == USB_ERR_BUSY && !Cox[0].Busy,
                  "full pool refuses a fresh submit without callback");
            /* The altered copy may have published a link beyond the pool. */
            if (Cox[0].Busy)
                exit(1);
            CHECK(q->Used == used && q->FreeN == freeN && q->Depth == depth &&
                  q->Peak == peak && q->TogQ == toggle && memcmp(qh, q->Qh, sizeof(qh)) == 0,
                  "BUSY leaves the queue head and count unchanged");
            CHECK(memcmp(chain, q->Chain, sizeof(chain)) == 0 &&
                  memcmp(freeSlots, q->Free, sizeof(freeSlots)) == 0 &&
                  memcmp(lengths, q->TdLen, sizeof(lengths)) == 0,
                  "BUSY leaves the slot records unchanged");
            for (i = 0; i < 8; ++i)
                CHECK(memcmp(before[i], q->Td[i], sizeof(before[i])) == 0,
                      "BUSY leaves every descriptor unchanged");
            ++pipe.Gate;
            CHECK(CoSubmitBytes(0, &pipe, 8) == USB_OK, "same request accepted behind closed gate");
            --pipe.Gate;
            CoDeferred();
            CHECK(pipe.HeldHead == &Cox[0] && !CoDone[0], "BUSY held request stays held");
            CHECK(QfakeUhciVisit(&model, 8) == 1, "one slot returned in one frame");
            CoDeferred();
            CHECK(!pipe.HeldHead && Cox[0].Busy, "held request fed when a slot returns");
            for (i = 0; i < 8; ++i)
                CHECK(QfakeUhciVisit(&model, 8) == 1, "full interrupt chain remains breadth-first");
            CoDeferred();
            CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK, "fed request completes once");
        }
    }
    QueueFinish(&pipe);
}

static QFAKE_UHCI *CancelModel;
static UQH *CancelQh;
static int CancelUnlinked;
static unsigned CancelWaitMs;

static void QueueCancelWait(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    if (CancelQh->Cancelling)
        ++CancelWaitMs;
    if (CancelModel->Fetched != NULL) {
        CancelUnlinked = !CancelQh->Linked;
        CancelModel->Linked = CancelQh->Linked;
        QfakeUhciStatus(CancelModel, 64, 0);
        QfakeUhciElement(CancelModel);
        CHECK(!QfakeUhciFetch(CancelModel), "fetched TD writes back but unlinked QH cannot fetch again");
    }
}

/* Windows: the hosts give the core one request per pipe and cancel it by
   the request form (an abort) or the one-request form (a cancelled IRP). */
static void TestQueueUnlink(int marked, int windows)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, windows ? "Windows bulk cancel" :
                       "cancel with a prefetched TD");
    QFAKE_UHCI model;
    RDCU_U32 nb = 0;
    int sleeps;

    if (q != NULL && windows)
        Hc->QueueOk = 0; /* Windows hosts give the core one request per pipe. */
    if (q != NULL && CoSubmitBytes(0, &pipe, 128) == USB_OK &&
        (windows || CoSubmit(1, &pipe) == USB_OK)) {
        QueueModel(&model, q);
        CHECK(QfakeUhciFetch(&model), "old TD fetched before cancel");
        CancelModel = &model;
        CancelQh = q;
        CancelUnlinked = 0;
        CancelWaitMs = 0;
        sleeps = Host.Sleeps;
        Host.WaitHook = QueueCancelWait;
        if (windows) {
            CHECK(q->Depth == 1 &&
                  (marked ? RdcuXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[0]) == RDCU_TRUE :
                            RdcuXferCancelRequest((RDCU_PIPE *)&pipe) == 1),
                  "the one active bulk request marked");
            UsbCtlWork(Hc, &nb);
        } else if (marked) {
            CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[0]), "mark the prefetched transfer");
            UsbCtlWork(Hc, &nb);
        } else {
            UsbCancelPipe(&pipe);
        }
        Host.WaitHook = Hook;
        CHECK(CancelWaitMs == 2, "bulk cancel waits exactly two milliseconds");
        CHECK(CancelUnlinked && q->Linked && Host.Sleeps == sleeps + 1,
              "cancel unlinks during its single retirement wait");
        CHECK(q->Qh[1] == (marked && !windows ? q->TdPhys[2] : LINK_T),
              "relinked element names the survivor or terminate");
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED, "prefetched request aborted once");
    } else {
        CHECK(0, "submitted the requests for unlink");
    }
    QueueFinish(&pipe);
}

/* In the cancel's wait, its queue head off the schedule: the controller
   writes back the TD it had fetched, and the deferred run of that TD's
   interrupt cannot see the queue. */
static void CancelSpentWait(RDCU_HOST *host, void *context)
{
    QFAKE_UHCI *model = context;

    host->WaitHook = Hook;
    CHECK(CancelQh->Cancelling && !CancelQh->Linked, "the wait after the unlink");
    QfakeUhciStatus(model, 0, TD_CRCTO);
    QfakeUhciElement(model);
    CoDeferred();
    CHECK(CoDone[0] == 0 && CancelQh->Pipe->Cur == &Cox[0], "the interrupt's deferred run passes the unlinked queue");
}

/* Work context: a request the controller ends during its own cancel. */
static void TestQueueEndsInCancel(const UCHAR *ep, int marked)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, ep, "a request ends during its cancel's wait");
    QFAKE_UHCI model;
    RDCU_U32 nb = 0;
    int kicks;

    if (q != NULL && CoSubmitBytes(0, &pipe, 8) == USB_OK) {
        QueueModel(&model, q);
        CHECK(QfakeUhciFetch(&model), "TD fetched before the cancel");
        CancelQh = q;
        if (marked) {
            CHECK(RdcuXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[0]) == RDCU_TRUE, "the one request marked");
        } else {
            CHECK(RdcuXferCancelRequest((RDCU_PIPE *)&pipe) == 1, "the pipe's request marked");
        }
        kicks = Host.Kicks;
        Host.WaitHook = CancelSpentWait;
        Host.WaitHookContext = &model;
        UsbCtlWork(Hc, &nb);
        CHECK(Host.WaitHook == Hook && pipe.Cur == NULL && CoDone[0] == 0,
              "ended in the cancel, not called back by it");
        Host.WaitHook = Hook;
        Host.WaitHookContext = NULL;
        CHECK(Host.Kicks == kicks + 1, "the callback of a request ended during its cancel is asked for");
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO, "called back once with the controller's status");
    } else {
        CHECK(0, "submitted the request that ends in its cancel");
    }
    QueueFinish(&pipe);
}

/* Deferred context, while the cancellation wait has dropped the lock. */
static void QueueFailWait(RDCU_HOST *host, void *context)
{
    UQH *q = context;

    host->WaitHook = Hook;
    CHECK(q->Cancelling && !q->Linked, "failure arrives during unlink retirement");
    U.Sts |= STS_HSE;
    RdcuCtlDeferred(Ctl);
    CHECK(Hc->Failed && q->Pipe->Cur != NULL, "fatal poll skips the unlinked pipe");
}

/* Work context. Windows: one request on the pipe, cancelled by the request form. */
static void TestQueueFailDuringCancel(int windows)
{
    USB_PIPE pipe;
    RDCU_U32 nb = 0;
    UQH *q = QueueStart(&pipe, EpBulkIn, windows ? "Windows bulk cancel during failure" :
                       "marked cancel during controller failure");

    if (q != NULL && windows)
        Hc->QueueOk = 0; /* Windows hosts give the core one request per pipe. */
    if (q != NULL && CoSubmit(0, &pipe) == USB_OK &&
        (windows || CoSubmit(1, &pipe) == USB_OK)) {
        Host.WaitHook = QueueFailWait;
        Host.WaitHookContext = q;
        if (windows) {
            CHECK(RdcuXferCancelRequest((RDCU_PIPE *)&pipe) == 1, "the one active bulk request marked");
        } else {
            CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[0]), "mark only the oldest request");
        }
        UsbCtlWork(Hc, &nb);
        Host.WaitHook = Hook;
        Host.WaitHookContext = NULL;
        CHECK(Hc->Failed && !q->Linked && !q->Cancelling,
              "cancel leaves the queue head unlinked after failure");
        CoDeferred();
        CHECK(pipe.Cur == NULL && pipe.Tail == NULL &&
              CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO && Cox[0].Actual == 0,
              "failure ends the cancelled request once with IO");
        if (!windows) {
            CHECK(CoDone[1] == 1 && CoStatus[1] == USB_ERR_IO && Cox[1].Actual == 0,
                  "failure ends the unmarked survivor once with IO");
        }
    } else {
        CHECK(0, "submitted the requests for failure during unlink");
    }
    QueueFinish(&pipe);
}

static void TestQueueStop(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "cancel word and queue retirement");
    ULONG element, used;
    int sleeps, i;

    if (q != NULL && CoSubmit(0, &pipe) == USB_OK && CoSubmit(1, &pipe) == USB_OK &&
        CoSubmit(2, &pipe) == USB_OK) {
        element = q->Qh[1];
        used = q->Used;
        sleeps = Host.Sleeps;
        Host.Cancel = RDCU_CANCEL_STOPPING;
        CHECK(UsbDlXferCancel((RDCU_PIPE *)&pipe) == RDCU_E_CANCELLED,
              "cancel word refuses a synchronous queue cancellation");
        CHECK(Host.Sleeps == sleeps && q->Qh[1] == element && q->Used == used,
              "cancel word leaves the running queue alone without waiting");
        CHECK(DoStop(RDCU_FALSE), "retire queued transfers at stop");
        CloseRelease();
        for (i = 0; i < 3; ++i)
            CHECK(CoDone[i] == 1 && CoStatus[i] == USB_ERR_ABORTED, "stop ends each queued request once");
        CHECK(Host.KeptCount == 0, "queued stop does not send a kept notice as well as a callback");
        RdcuCtlDestroy(Ctl);
        NoViolation();
        return;
    }
    CHECK(0, "three requests queue before stop");
    QueueFinish(&pipe);
}

static UQH *OrderQh;
static ULONG OrderElement, OrderLink;
static int OrderHits, OrderCancel;

static void QueueOrder(volatile RDCU_U32 *word, RDCU_U32 value, void *context)
{
    UQH *q = OrderQh;
    ULONG *td;

    (void)word;
    (void)value;
    (void)context;
    if (OrderCancel && !Cox[0].HwOff)
        return;
    ++OrderHits;
    if (OrderCancel) {
        CHECK(!q->Linked && q->Qh[1] == OrderElement,
              "cancel publishes the repaired element before relink");
        return;
    }
    td = q->Td[q->Chain[1]];
    CHECK(q->Td[q->Chain[0]][0] == OrderLink && q->Qh[1] == OrderElement,
          "append leaves the old link untouched until the order barrier");
    CHECK(td[0] == LINK_T && (td[1] & (TD_ACTIVE | TD_SPD)) == TD_ACTIVE &&
          (td[2] & 0xff) == PID_IN && td[3] == Cox[1].Phys,
          "new descriptor is complete at the order barrier");
}

static void TestQueueOrder(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "append publication and marked cancel relink");
    RDCU_U32 nb = 0;
    QFAKE_UHCI model;

    if (q != NULL && CoSubmit(0, &pipe) == USB_OK) {
        OrderQh = q;
        OrderElement = q->Qh[1];
        OrderLink = q->Td[0][0];
        OrderHits = OrderCancel = 0;
        FhXchgHook = QueueOrder;
        CHECK(CoSubmit(1, &pipe) == USB_OK, "second transfer queued at barrier");
        FhXchgHook = NULL;
        CHECK(OrderHits == 1, "append executes one order barrier");
        if (Cox[1].Busy) {
            CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[0]), "mark predecessor");
            OrderElement = q->TdPhys[q->Chain[1]];
            OrderHits = 0;
            OrderCancel = 1;
            FhXchgHook = QueueOrder;
            UhciCancelMarked(&pipe);
            FhXchgHook = NULL;
            CHECK(OrderHits == 1, "cancel publishes the element with one order barrier");
            /* The hook runs in the unlink's repair hold, not in Work's
               unrelated interrupt or poll exchanges. */
            CHECK(q->Linked && q->Qh[1] == OrderElement, "linked to the surviving descriptor");
            QueueModel(&model, q);
            CHECK(QfakeUhciVisit(&model, 1) == 1, "survivor runs before the marked callback");
            CoDeferred();
            CHECK(CoDone[0] == 0 && CoDone[1] == 1 && CoStatus[1] == USB_OK,
                  "poll skips the detached mark while the hardware part owes its callback");
            UsbCtlWork(Hc, &nb);
            CoDeferred();
        }
    }
    QueueFinish(&pipe);
}

static USB_PIPE *MarkInWait;

static void QueueMarkWait(RDCU_HOST *host, void *context)
{
    if (MarkInWait != NULL) {
        CHECK(UsbDlXferCancelOne((RDCU_PIPE *)MarkInWait, &CoReq[1]),
              "second cancel can mark a transfer during the unlink wait");
        MarkInWait = NULL;
    }
    Hook(host, context);
}

static void TestQueueMarks(int all)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "several marks in a single hardware pass");
    QFAKE_UHCI model;
    RDCU_U32 nb = 0;
    int sleeps;

    if (q != NULL && CoSubmit(0, &pipe) == USB_OK && CoSubmit(1, &pipe) == USB_OK &&
        CoSubmit(2, &pipe) == USB_OK) {
        sleeps = Host.Sleeps;
        CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[0]) &&
              UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[2]), "mark both ends of the queue");
        if (all == 1)
            CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[1]), "mark the middle too");
        if (all == 2) {
            MarkInWait = &pipe;
            Host.WaitHook = QueueMarkWait;
        }
        UsbCtlWork(Hc, &nb);
        Host.WaitHook = Hook;
        CHECK(MarkInWait == NULL, "unlink wait hook ran when armed");
        MarkInWait = NULL;
        CoDeferred();
        CHECK(Host.Sleeps == sleeps + 1, "all current marks share one unlink wait");
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED &&
              CoDone[2] == 1 && CoStatus[2] == USB_ERR_ABORTED, "both marked ends aborted once");
        QueueModel(&model, q);
        CHECK(QfakeUhciVisit(&model, 3) == (all ? 0U : 1U), "only unmarked descriptors stay reachable");
        CoDeferred();
        CHECK(CoDone[1] == 1 && CoStatus[1] == (all ? USB_ERR_ABORTED : USB_OK),
              "middle ends once with its own result");
    } else {
        CHECK(0, "queued three requests before marking");
    }
    QueueFinish(&pipe);
}

static void TestQueueCapacity(USHORT packet)
{
    UCHAR ep[7] = { 7, 5, 0x01, 2, 0, 0, 0 };
    USB_PIPE pipe;
    USB_XFER x;
    UQH *q;
    QFAKE_UHCI model;
    ULONG i, filled;
    RDCU_DMA_NEED need;

    ep[4] = (UCHAR)packet;
    q = QueueStart(&pipe, ep, "maximum bulk batch with zero-length packet");
    if (q != NULL) {
        CHECK(q->NTd == (ULONG)UHCI_BULK_TDS(packet), "bulk allocation uses the queue pool formula");
        CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK &&
              need.PerBulkPipe >= 1 + UHCI_DMA_PAGES(q->NTd * TD_SIZE),
              "bulk allocation fits the published DMA need");
        Xfer(&x, &pipe, 0x00120000UL, UHCI_MAX_XFER);
        x.ZeroPacket = 1;
        CHECK(UsbSubmit(&x) == USB_OK, "maximum batch and its zero-length packet accepted");
        filled = UHCI_PACKET_TDS(packet);
        CHECK(q->Used == filled && q->FreeN == q->NTd - filled &&
              x.Hc[1] == filled, "batch accounts for exactly one slot per packet");
        for (i = 0; i < q->Used; ++i) {
            ULONG slot = q->Chain[i];
            ULONG *td = q->Td[slot];
            ULONG length = i + 1 < q->Used ? packet : 0;
            ULONG link = i + 1 < q->Used ? QueueLink(q, q->Chain[i + 1]) : LINK_T;

            CHECK(td[0] == link && (td[1] & TD_ACTIVE) && (td[2] & 0xff) == PID_OUT &&
                  (((td[2] >> 21) + 1) & 0x7ff) == length &&
                  td[3] == (length ? x.Phys + i * packet : 0), "each batch slot has four valid words");
        }
        QueueModel(&model, q);
        CHECK(QfakeUhciVisit(&model, q->NTd) == filled, "hardware completes the whole bounded batch");
        CoDeferred();
        CHECK(!x.Busy && x.Actual == UHCI_MAX_XFER && x.Status == USB_OK &&
              q->Used == 0 && q->FreeN == q->NTd, "poll retires the bounded batch and returns each slot");
        printf("   UHCI bulk packet %u: pool %lu TDs, batch %lu TDs, %lu descriptor words\n",
               packet, q->NTd, filled, 4 * filled);
    }
    QueueFinish(&pipe);
}

static void TestQueueSoloError(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "single request error clears the empty queue");
    QFAKE_UHCI model;

    if (q != NULL && CoSubmit(0, &pipe) == USB_OK) {
        QueueModel(&model, q);
        CHECK(QfakeUhciFetch(&model), "single request fetched");
        if (model.Fetched != NULL) {
            QfakeUhciStatus(&model, 0, TD_CRCTO);
            QfakeUhciElement(&model);
        }
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO && !q->Stopped,
              "single error leaves the pipe idle");
        CHECK(CoSubmit(1, &pipe) == USB_OK && QfakeUhciVisit(&model, 1) == 1,
              "single error lets the next request run");
        CoDeferred();
        CHECK(CoDone[1] == 1 && CoStatus[1] == USB_OK, "next request ends normally");
    }
    QueueFinish(&pipe);
}

static USB_PIPE *SleepCancelPipe;
static RDCU_BOOL SleepCancelMarked;

static void QueueSleepCancel(RDCU_HOST *host, void *context)
{
    if (SleepCancelPipe != NULL && Hc->Sleeping) {
        SleepCancelMarked = UsbDlXferCancelOne((RDCU_PIPE *)SleepCancelPipe, &CoReq[1]);
        SleepCancelPipe = NULL;
    }
    Hook(host, context);
}

static void TestQueueSleepCancel(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpBulkIn, "cancel marked during suspend");
    QFAKE_UHCI model;
    RDCU_U32 nb = 0;

    if (q != NULL && CoSubmit(0, &pipe) == USB_OK && CoSubmit(1, &pipe) == USB_OK) {
        SleepCancelPipe = &pipe;
        SleepCancelMarked = RDCU_FALSE;
        Host.WaitHook = QueueSleepCancel;
        CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK && SleepCancelMarked,
              "suspend parks with a queued cancellation marked");
        Host.WaitHook = Hook;
        SleepCancelPipe = NULL;
        CHECK(q->Used == 2 && !CoDone[0] && !CoDone[1],
              "suspend keeps the active queue until the cancel hardware pass");
        CHECK(CoSubmit(2, &pipe) == USB_OK && pipe.HeldHead == &Cox[2], "sleep holds the later request");
        UsbCtlWork(Hc, &nb);
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed after servicing the cancelled request");
        CoDeferred();
        QueueModel(&model, q);
        CHECK(QfakeUhciVisit(&model, 3) == 2, "resume runs the surviving and held requests");
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK &&
              CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED &&
              CoDone[2] == 1 && CoStatus[2] == USB_OK && CoOrder[0] < CoOrder[2],
              "suspend and cancel preserve survivors and deliver one result per request");
    }
    QueueFinish(&pipe);
}

static void TestQueueIntBurst(int windows)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpInt, windows ? "Windows multi-packet interrupt" :
                       "interrupt breadth at both TD boundaries");
    QFAKE_UHCI model;

    if (q != NULL && windows)
        Hc->QueueOk = 0; /* Windows hosts give the core one request per pipe. */
    if (q != NULL && CoSubmitBytes(0, &pipe, 16) == USB_OK &&
        (windows || CoSubmitBytes(1, &pipe, 8) == USB_OK)) {
        QueueModel(&model, q);
        CHECK(q->Depth == (windows ? 1UL : 2UL), "interrupt request depth matches host policy");
        CHECK(QfakeUhciVisit(&model, 3) == 1, "one TD per visit within an interrupt transfer");
        CoDeferred();
        CHECK(!CoDone[0], "a partially completed interrupt transfer stays queued");
        CHECK(QfakeUhciVisit(&model, 3) == 1, "one TD per visit across an interrupt transfer boundary");
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && Cox[0].Actual == 16,
              "two service intervals complete the two-packet request");
        if (!windows) {
            CHECK(!CoDone[1], "second interrupt transfer awaits the next service interval");
            CHECK(QfakeUhciVisit(&model, 3) == 1, "next service interval runs the successor");
            CoDeferred();
            CHECK(CoDone[1] == 1 && CoOrder[1] == 2, "interrupt successor ends second");
        }
    } else {
        CHECK(0, "interrupt queue takes a multipart packet sequence and a successor");
    }
    QueueFinish(&pipe);
}

/* Work context. One eligible frame, with enough room to expose a VF link. */
static unsigned PartsVisit(QFAKE_UHCI *model)
{
    FhAdvanceUs(1000);
    return QfakeUhciVisit(model, 3);
}

/* Completion context. A synchronously refused request has no callback. */
static void PartsUnexpectedDone(RDCU_XFER *req)
{
    (void)req;
    CHECK(0, "oversize interrupt never completes asynchronously");
}

/* Work context. All packets use the same fixture through the normal queue. */
static void TestInterruptParts(int in, int single, ULONG bytes, int zlp)
{
    UCHAR ep[7] = { 7, 5, 3, 3, 8, 0, 1 };
    USB_PIPE pipe;
    UQH *q;
    QFAKE_UHCI model;
    RDCU_DEV_INFO info;
    RDCU_XFER invalid;
    ULONG i, packets, offset;
    ULONG before[UHCI_INT_TDS][4];
    int r;

    ep[2] |= in ? 0x80 : 0;
    q = QueueStart(&pipe, ep, "interrupt parts across eligible frames");
    if (q != NULL) {
        Hc->QueueOk = (UCHAR)!single;
        CHECK(RdcuDevInfo((RDCU_DEV *)pipe.Dev, &info) == RDCU_OK &&
              info.MaxTransfer == UHCI_MAX_XFER, "device reports the interrupt request limit");
        if (bytes == UHCI_MAX_XFER)
            bytes = info.MaxTransfer;
        memset(&invalid, 0, sizeof(invalid));
        invalid.Pipe = (RDCU_PIPE *)&pipe;
        invalid.Buffer = CoLargeBuf[0];
        invalid.DevAddr = 0x00120000UL;
        invalid.Complete = PartsUnexpectedDone;
        invalid.Direction = in ? RDCU_DIR_IN : RDCU_DIR_OUT;
        invalid.Length = info.MaxTransfer + 1;
        for (i = 0; i < q->NTd; ++i)
            memcpy(before[i], q->Td[i], sizeof(before[i]));
        CHECK(RdcuXferSubmit((RDCU_PIPE *)&pipe, &invalid) == RDCU_E_PARAM, "maximum plus one is refused");
        for (i = 0; i < q->NTd; ++i)
            CHECK(!memcmp(before[i], q->Td[i], sizeof(before[i])), "oversize leaves TDs unchanged");

        pipe.Toggle = 1;
        if (zlp) {
            CoDone[0] = 0;
            Xfer(&Cox[0], &pipe, 0x00120000UL, bytes);
            Cox[0].ZeroPacket = 1;
            Cox[0].Complete = CoComplete;
            r = UsbSubmit(&Cox[0]);
        } else {
            r = CoSubmitBytes(0, &pipe, bytes);
        }
        CHECK(r == USB_OK, bytes == 72 ? "72-byte interrupt request accepted" :
              "interrupt request accepted up to reported maximum");
        if (r == USB_OK) {
            QueueModel(&model, q);
            packets = (bytes ? (bytes + 7) / 8 : 1) + zlp;
            for (i = 0, offset = 0; i < packets; ++i) {
                volatile RDCU_U32 *td = QueueMap(q, q->Qh[1]);
                ULONG len = bytes - offset;
                int visited;

                if (len > 8)
                    len = 8;
                visited = PartsVisit(&model);
                CHECK(visited == 1, zlp ? "interrupt ZLP has its own visit" :
                      "interrupt parts run one packet per expected visit");
                if (!visited || td == NULL)
                    break;
                CHECK(((td[2] >> 19) & 1) == (1 ^ (i & 1)),
                      "interrupt toggle follows DATA1 across parts");
                CHECK((((td[2] >> 21) + 1) & 0x7ff) == len &&
                      td[3] == (len ? Cox[0].Phys + offset : 0),
                      "interrupt part preserves packet length and buffer offset");
                CHECK(!!(td[1] & TD_SPD) == (in && i + 1 != packets),
                      i + 1 == packets ? "final logical TD clears SPD" :
                      "nonfinal interrupt TD keeps SPD");
                offset += len;
                CoDeferred();
                CHECK(q->Depth == (ULONG)(i + 1 != packets) && q->Peak == 1,
                      "interrupt depth counts the owner once");
            }
            CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && Cox[0].Actual == bytes,
                  "interrupt completes once with aggregate Actual");
        }
    }
    QueueFinish(&pipe);
}

/* Work context. The model can leave the element write pending at a part tail. */
static void TestInterruptPartEnding(int result, int packet)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpInt, "interrupt writeback and partial results");
    QFAKE_UHCI model;
    volatile RDCU_U32 *td;
    ULONG words[4], element, i;
    ULONG errors = result == USB_ERR_IO ? TD_CRCTO : result == USB_ERR_STALL ? TD_STALLED : 0;

    if (q != NULL && CoSubmitBytes(0, &pipe, packet == 7 ? 72 : 136) == USB_OK) {
        QueueModel(&model, q);
        for (i = 0; i < (ULONG)packet; ++i) {
            CHECK(PartsVisit(&model) == 1, "interrupt parts run one packet per expected visit");
            CoDeferred();
        }
        FhAdvanceUs(1000);
        CHECK(QfakeUhciFetch(&model), "target interrupt TD fetched");
        td = model.Fetched;
        if (td != NULL) {
            element = q->Qh[1];
            QfakeUhciStatus(&model, errors ? 0 : packet == 7 ? 8 : 3, errors);
            if (packet == 7) {
                for (i = 0; i < 4; ++i)
                    words[i] = td[i];
                CoDeferred();
                CoDeferred();
                CHECK(q->Qh[1] == element && !CoDone[0] && q->FreeN == 0 &&
                      td[0] == words[0] && td[1] == words[1] &&
                      td[2] == words[2] && td[3] == words[3],
                      "split interrupt writeback prevents premature TD reuse");
                CHECK(CoSubmitBytes(1, &pipe, 8) == USB_ERR_BUSY,
                      "solo owner refuses a fresh submit");
                QfakeUhciElement(&model);
                CoDeferred();
                CHECK(Cox[0].Hc[2] == 64 && q->Depth == 1, "split polls count the part once");
                CHECK(CoSubmitBytes(1, &pipe, 8) == USB_ERR_BUSY,
                      "final interrupt part still owns the queue");
                CHECK(PartsVisit(&model) == 1, "last interrupt TD receives its own visit");
                CoDeferred();
                CHECK(CoDone[0] == 1 && Cox[0].Actual == 72 &&
                      CoSubmitBytes(1, &pipe, 8) == USB_OK,
                      "fresh interrupt is accepted after the final part");
                QueueFinish(&pipe);
                return;
            }
            if (packet == 16) {
                CHECK(model.Advance, "final short advances the element");
                CoDeferred();
                CoDeferred();
                CHECK(q->Qh[1] == element && !CoDone[0] && q->Used == 1,
                      "final short waits for terminate writeback");
            }
            QfakeUhciElement(&model);
            CHECK(q->Qh[1] == (packet == 16 ? LINK_T : element),
                  packet == 16 ? "final short advances the element" :
                  "nonfinal interrupt result holds the element");
            CoDeferred();
            CHECK(CoDone[0] == 1 && CoStatus[0] == result &&
                  Cox[0].Actual == (ULONG)packet * 8 + (errors ? 0 : 3) &&
                  pipe.Toggle == (UCHAR)((packet + !errors) & 1) &&
                  !!pipe.Halted == (result == USB_ERR_STALL) &&
                  q->Used == 0 && q->Depth == 0 && q->Qh[1] == LINK_T,
                  "later interrupt result ends the logical request at the device toggle");
        }
    } else {
        CHECK(0, "interrupt request admitted for result injection");
    }
    QueueFinish(&pipe);
}


/* Work context. Suspend can harvest a complete part with its element idle. */
enum {
    PART_HELD, PART_ABORT, PART_CANCEL_ONE, PART_RESUME, PART_CANCEL_ASLEEP,
    PART_ABORT_ASLEEP, PART_FAIL_UNLINK, PART_STOP, PART_LOST, PART_MARK_DURING_SLEEP
};

/* Deferred context. A marked owner can reach the part boundary as suspend halts. */
static void PartsMarkDuringSleep(RDCU_HOST *host, void *context)
{
    USB_PIPE *pipe = context;

    if (Hc->Sleeping) {
        CHECK(UsbDlXferCancelOne((RDCU_PIPE *)pipe, &CoReq[0]),
              "cancel-one races interrupt suspend");
        host->WaitHook = Hook;
    }
    Hook(host, context);
}

/* Work context. */
static void TestInterruptPartLifetime(int action, int boundary)
{
    UCHAR ep[7] = { 7, 5, 0x83, 3, 8, 0, 1 };
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, ep, "interrupt part lifetime");
    QFAKE_UHCI model;
    RDCU_U32 nb = 0;
    int i;

    if (q != NULL) {
        CHECK(CoSubmitBytes(1, &pipe, 8) == USB_OK, "short interrupt precedes long admission");
        QueueModel(&model, q);
        CHECK(CoSubmitBytes(0, &pipe, 72) == USB_ERR_BUSY && q->Depth == 1 &&
              q->Used == 1 && q->Qh[1] == q->TdPhys[q->Chain[0]],
              "long interrupt behind a short request leaves its queue unchanged");
        CHECK(PartsVisit(&model) == 1, "short interrupt takes one frame");
        CoDeferred();
        if (CoSubmitBytes(0, &pipe, 72) != USB_OK) {
            CHECK(0, "72-byte interrupt request accepted");
            QueueFinish(&pipe);
            return;
        }
        CHECK(CoSubmitBytes(2, &pipe, 8) == USB_ERR_BUSY,
              "solo owner refuses a fresh submit");
        if (action == PART_HELD) {
            ++pipe.Gate;
            CHECK(CoSubmitBytes(2, &pipe, 8) == USB_OK, "gate holds a request behind interrupt parts");
            --pipe.Gate;
        }
        for (i = 0; i < (boundary ? 8 : 3); ++i) {
            CHECK(PartsVisit(&model) == 1, "interrupt parts run one packet per expected visit");
            if (i != 7)
                CoDeferred();
        }
        if (action == PART_HELD) {
            CoDeferred();
            {
                USB_XFER next;
                OS_IRQL irql;
                int stillHeld, result;

                stillHeld = pipe.HeldHead == &Cox[2] && !CoDone[2] && q->Depth == 1;
                CHECK(stillHeld, "held interrupt stays ordered through the final part");
                CHECK(q->Depth == 1, "interrupt depth counts the owner once");
                /* A caller reaching hardware admission must still see BUSY. */
                Xfer(&next, &pipe, 0x00124000UL, 8);
                irql = HsLock(Hc);
                result = UhciSubmit(&next);
                HsUnlock(Hc, irql);
                CHECK(result == USB_ERR_BUSY, "final part refuses a fresh hardware submit");
                if (!stillHeld || result != USB_ERR_BUSY)
                    exit(1);
            }
            CHECK(PartsVisit(&model) == 1, "final interrupt part runs");
            CoDeferred();
            CHECK(CoDone[0] == 1 && pipe.HeldHead == NULL && q->Depth == 1,
                  "owner completion gives the held interrupt");
            CHECK(PartsVisit(&model) == 1, "held interrupt runs after the owner");
            CoDeferred();
            CHECK(CoDone[2] == 1 && CoOrder[0] < CoOrder[2], "held interrupt ends in order");
        } else if (action == PART_ABORT || action == PART_CANCEL_ONE) {
            if (action == PART_ABORT) {
                UsbCancelPipe(&pipe);
            } else {
                CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[0]), "marked interrupt owner");
                UsbCtlWork(Hc, &nb);
            }
            CoDeferred();
            CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED && !Cox[0].Actual &&
                  q->Used == 0 && q->Depth == 0 && q->Qh[1] == LINK_T &&
                  Cox[0].Hc[2] == (boundary ? 64UL : 0UL) &&
                  (!boundary || Cox[0].Hc[1] == 0),
                  "interrupt cancel aborts once without a new part");
        } else {
            if (action == PART_MARK_DURING_SLEEP) {
                Host.WaitHook = PartsMarkDuringSleep;
                Host.WaitHookContext = &pipe;
            }
            CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspend keeps interrupt owner");
            CHECK(!CoDone[0] && q->Used == 0 && q->Depth == 1 &&
                  Cox[0].Hc[2] == 64 && Cox[0].Hc[1] == 0 && q->Qh[1] == LINK_T,
                  "sleep preserves an empty interrupt boundary");
            {
                USB_XFER next;
                OS_IRQL irql;
                int result;

                /* The shared sleep gate holds clients before core admission. */
                Xfer(&next, &pipe, 0x00124000UL, 8);
                irql = HsLock(Hc);
                result = UhciSubmit(&next);
                HsUnlock(Hc, irql);
                CHECK(result == USB_ERR_BUSY && !q->Used && q->Depth == 1 && q->Qh[1] == LINK_T,
                      "empty interrupt boundary still refuses a hardware submit");
            }
            if (action == PART_MARK_DURING_SLEEP) {
                CHECK(Cox[0].Marked, "interrupt owner was marked before suspend finished");
                Host.WaitHook = Hook;
                Host.WaitHookContext = NULL;
                UsbCtlWork(Hc, &nb);
            }
            if (action == PART_CANCEL_ASLEEP || action == PART_FAIL_UNLINK) {
                if (action == PART_FAIL_UNLINK) {
                    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "wake before failure in the unlink wait");
                    Host.WaitHook = QueueFailWait;
                    Host.WaitHookContext = q;
                }
                CHECK(UsbDlXferCancelOne((RDCU_PIPE *)&pipe, &CoReq[0]), "marked owner between parts");
                UsbCtlWork(Hc, &nb);
            } else if (action == PART_ABORT_ASLEEP) {
                UsbCancelPipe(&pipe);
            }
            if (action == PART_FAIL_UNLINK) {
                Host.WaitHook = Hook;
                Host.WaitHookContext = NULL;
                CoDeferred();
                CHECK(Hc->Failed && !q->Linked && !q->Depth && !q->Used &&
                      CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO && !Cox[0].Actual,
                      "unlink failure ends the empty interrupt owner once");
                QueueFinish(&pipe);
                return;
            }
            if (action == PART_STOP || action == PART_LOST) {
                if (action == PART_LOST) {
                    U.Dead = 1;
                    CHECK(RdcuCtlResume(Ctl) == RDCU_E_GONE, "lost interrupt resume observed");
                } else {
                    DoStop(RDCU_FALSE);
                }
                CoDeferred();
                CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED && !Cox[0].Actual &&
                      Cox[0].Hc[1] == 0 && Cox[0].Hc[2] == 64,
                      "retirement ends the boundary owner without issuing another part");
                Finish();
                NoViolation();
                return;
            }
            CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed interrupt controller");
            CoDeferred();
            if (action == PART_RESUME) {
                volatile RDCU_U32 *td = QueueMap(q, q->Qh[1]);

                CHECK(td != NULL && td[3] == Cox[0].Phys + 64 && ((td[2] >> 19) & 1),
                      "resumed interrupt starts at the carried offset and toggle");
                CHECK(PartsVisit(&model) == 1, "resumed interrupt runs its remaining packet");
                CoDeferred();
                CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && Cox[0].Actual == 72,
                      "resumed interrupt completes with prior bytes");
            } else {
                CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED && !Cox[0].Actual &&
                      q->Used == 0 && q->Depth == 0 && q->Qh[1] == LINK_T,
                      "cancel between parts prevents continuation after wake");
            }
        }
        if (action == PART_ABORT || action == PART_CANCEL_ONE ||
            action == PART_CANCEL_ASLEEP || action == PART_ABORT_ASLEEP) {
            volatile RDCU_U32 *td;

            CHECK(pipe.Toggle == boundary, "interrupt cancel preserves the next device toggle");
            CHECK(q->Depth == 0 && CoSubmitBytes(3, &pipe, 8) == USB_OK,
                  "new interrupt accepted once the owner leaves");
            td = QueueMap(q, q->Qh[1]);
            CHECK(td != NULL && ((td[2] >> 19) & 1) == (ULONG)boundary,
                  "first TD after interrupt cancel uses the next device toggle");
        } else {
            CHECK(q->Depth == 0 && CoSubmitBytes(3, &pipe, 8) == USB_OK,
                  "new interrupt accepted once the owner leaves");
        }
    }
    QueueFinish(&pipe);
}


/* The wait runs outside the controller lock. Submit once while unlinked. */
static void PartsSubmitDuringCancel(RDCU_HOST *host, void *context)
{
    USB_PIPE *pipe = context;
    UQH *q = pipe->HcPriv;

    (void)host;
    CHECK(q->Cancelling && !q->Linked, "cancel admission runs during the unlink wait");
    if (q->Depth == 0) {
        CHECK(CoSubmitBytes(1, pipe, 72) == USB_ERR_BUSY && q->Depth == 0 && !Cox[1].Busy,
              "cancel wait refuses a new multipart interrupt");
    } else {
        CHECK(CoSubmitBytes(1, pipe, 8) == USB_OK && q->Depth == 2 &&
              Cox[0].QNext == &Cox[1] && !CoDone[1],
              "cancel wait queues an interrupt that fits");
    }
    Host.WaitHook = Hook;
    Host.WaitHookContext = NULL;
}

/* Work context. An earlier completion can leave the core cancel with
   an empty queue. Exercise admission there without the shared early return. */
static void TestInterruptCancelAdmission(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpInt, "interrupt admission during cancel");

    if (q != NULL) {
        Host.WaitHook = PartsSubmitDuringCancel;
        Host.WaitHookContext = &pipe;
        UhciCancel(&pipe);
        CHECK(q->Depth == 0 && q->Used == 0 && pipe.Cur == NULL,
              "multipart refusal leaves the cancelled queue empty");

        CHECK(CoSubmitBytes(0, &pipe, 8) == USB_OK, "interrupt queued before whole-pipe cancel");
        Host.WaitHook = PartsSubmitDuringCancel;
        Host.WaitHookContext = &pipe;
        UsbCancelPipe(&pipe);
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED &&
              CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED && !Cox[1].Actual &&
              pipe.Cur == NULL && q->Depth == 0 && q->Used == 0,
              "whole-pipe cancel aborts the fitting interrupt once");
    }
    QueueFinish(&pipe);
}

/* Work context. Inspect the queue after retirement, before detach frees it. */
static void TestInterruptProvenRetire(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpInt, "proven interrupt retire");

    if (q != NULL) {
        CHECK(CoSubmitBytes(0, &pipe, 72) == USB_OK && q->Solo && q->Depth == 1,
              "proven retire starts with a live interrupt owner");
        UhciStop(Hc);
        CHECK(!Hc->DmaKept && U.Halted, "interrupt stop proves the halt");
        UsbCtlRetire(Hc, (BOOLEAN)!Hc->DmaKept);
        CHECK(q->Solo == 0 && q->Depth == 0, "proven retire clears interrupt owner and depth");
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED,
              "proven retire aborts the interrupt owner once");
    }
    QueueFinish(&pipe);
}

/* Report a fault at the call under test as a named fixture failure. */
static void DetachedInterruptFault(int sig)
{
    (void)sig;
    CHECK(0, "failure leaves the detached interrupt queue alone");
    exit(1);
}

/* Directly exercise the failure helper with the pipe state left by an
   unproven retire. The modeled halt is still available for cleanup. */
static void TestInterruptFailDetached(void)
{
    USB_PIPE pipe;
    UQH *q = QueueStart(&pipe, EpInt, "failure after unproven interrupt retire");
    volatile RDCU_U32 *td;
    RDCU_U32 status;
    OS_IRQL irql;

    if (q != NULL) {
        CHECK(CoSubmitBytes(0, &pipe, 72) == USB_OK, "detached interrupt owner queued");
        td = QueueMap(q, q->Qh[1]);
        CHECK(td != NULL, "detached interrupt first TD present");
        if (td != NULL) {
            void *ep0 = pipe.Dev->Ep0.HcPriv;

            status = td[1];
            UhciRetire(Hc, FALSE);
            CHECK(pipe.HcPriv == NULL && q->Linked && q->Solo && q->Depth == 1,
                  "unproven retire detaches the pipe and keeps its queue");
            FhSetContext(FH_CTX_DEFERRED);
            irql = HsLock(Hc);
            signal(SIGSEGV, DetachedInterruptFault);
            UhciFailPipe(&pipe);
            signal(SIGSEGV, SIG_DFL);
            HsUnlock(Hc, irql);
            FhSetContext(FH_CTX_WORK);
            CHECK(pipe.HcPriv == NULL && q->Linked && q->Solo && q->Depth == 1 &&
                  q->Used == 8 && td[1] == status,
                  "failure leaves the detached interrupt queue alone");
            /* Restore the fixture's links so its normal teardown can free both QHs. */
            pipe.Dev->Ep0.HcPriv = ep0;
            pipe.HcPriv = q;
            CoDeferred();
            CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO && pipe.Cur == NULL,
                  "failure ends the detached interrupt once with IO");
        }
    }
    QueueFinish(&pipe);
}

/* A deferred poll at every unlock of the controller lock, and in every wait,
   while a cancel runs: the interleavings a cancel must allow. */
static int StormIn;
static int StormPolls;

static void StormUnlock(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    if (!StormIn) {
        StormIn = 1;
        StormPolls++;
        UsbCtlDeferred(Hc);
        StormIn = 0;
    }
    FhCtlUnlockHook = StormUnlock;
}

static void StormWait(RDCU_HOST *host, void *context)
{
    U.Frnum = (USHORT)((U.Frnum + 100) & 0x7FF);
    StormUnlock(host, context);
}

/* A cancel of two queued isochronous requests with polls inside it. Ended:
   the first one retired in full (1) or short (2) before the cancel, not yet
   polled, and 3 and 4 the same with no poll inside the cancel at all. */
static void TestIsoCancelStorm(int in, int ended)
{
    int quiet = ended > 2;
    UCHAR ep[7];
    USB_ISO_PACKET packets[2][4];
    USB_XFER x[2];
    USB_PIPE pipe;
    USB_DEV *d;
    UISO *iso;
    ULONG i, k, want = 4 * 64;

    if (quiet) {
        ended -= 2;
    }
    Fresh("UHCI isochronous cancel with deferred polls inside it");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        DoStop(RDCU_FALSE);
        Finish();
        return;
    }
    memcpy(ep, EpIso, sizeof(ep));
    ep[2] = (UCHAR)(in ? 0x84 : 0x04);
    CHECK(UsbOpenPipe(d, &pipe, ep) == USB_OK, "opened isochronous pipe");
    iso = (UISO *)pipe.HcPriv;
    U.FrameFreeze = 1;
    U.Frnum = 100;
    for (i = 0; i < 2; i++) {
        Xfer(&x[i], &pipe, 0x180000 + i * 0x1000, 4 * 64);
        x[i].DirIn = (UCHAR)in;
        for (k = 0; k < 4; k++) {
            packets[i][k].Offset = k * 64;
            packets[i][k].Length = 64;
        }
        x[i].Iso = packets[i];
        x[i].IsoCount = 4;
        CHECK(UsbSubmit(&x[i]) == USB_OK, "queued");
    }
    if (ended) {
        for (k = 0; k < 4; k++) {
            ULONG got = (k == 3 && ended == 2) ? 48 : 64;

            iso->Td[k][1] = (iso->Td[k][1] & ~(TD_ACTIVE | 0x7FFUL)) | ActLen(got);
        }
        want -= ended == 2 ? 16 : 0;
        U.Frnum = (USHORT)((x[0].IsoFrame + 3 + 1) & 0x7FF);
    }
    Calls = 0;
    StormPolls = 0;
    if (!quiet) {
        Host.WaitHook = StormWait;
        FhCtlUnlockHook = StormUnlock;
    } else {
        Host.WaitHook = (FH_WAIT_HOOK)0;
    }
    UsbCancelPipe(&pipe);
    FhCtlUnlockHook = (FH_UNLOCK_HOOK)0;
    Host.WaitHook = Hook;
    CoDeferred();
    CHECK((StormPolls != 0) == !quiet && pipe.Cur == NULL && Calls == 2, "polls ran and each request ended once");
    if (ended) {
        CHECK(x[0].Status == USB_OK && x[0].Actual == want,
              "one that ended before the cancel keeps its status and length");
    } else {
        CHECK(x[0].Status == USB_ERR_ABORTED && x[0].Actual == 0, "a cancelled request is never reported as moved");
    }
    CHECK(x[1].Status == USB_ERR_ABORTED && x[1].Actual == 0, "nor is the one behind it");
    CHECK(UsbSubmit(&x[0]) == USB_OK, "the same request queued again");
    U.Frnum = (USHORT)((x[0].IsoFrame + 3 + 1) & 0x7FF);
    CoDeferred();
    CHECK(!x[0].Busy && x[0].Status == USB_OK, "ended by its frame");
    UsbClosePipe(&pipe);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block returned");
    NoViolation();
}

/* The same for a queue, none retired: two bulk or interrupt requests, or one
   control request. */
static void TestQueueCancelStorm(UCHAR type, int in)
{
    UCHAR ep[7] = { 7, 5, 0x81, 2, 64, 0, 8 };
    USB_PIPE pipe;
    USB_PIPE *p = &pipe;
    USB_DEV *d;
    int i;
    int n = type == USB_EP_CONTROL ? 1 : 2;

    Fresh("UHCI queue cancel with deferred polls inside it");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        DoStop(RDCU_FALSE);
        Finish();
        return;
    }
    ep[2] = (UCHAR)(in ? 0x81 : 0x01);
    ep[3] = type;
    if (type == USB_EP_CONTROL) {
        p = &d->Ep0;
        p->DirIn = (UCHAR)in;
    } else {
        CHECK(UsbOpenPipe(d, p, ep) == USB_OK, "opened pipe");
    }
    CoOrderN = 0;
    CoCancelFrom = CoCancelOf = -1;
    for (i = 0; i < n; i++) {
        CHECK(CoSubmit(i, p) == USB_OK, "queued");
    }
    StormPolls = 0;
    Host.WaitHook = StormWait;
    FhCtlUnlockHook = StormUnlock;
    UsbCancelPipe(p);
    FhCtlUnlockHook = (FH_UNLOCK_HOOK)0;
    Host.WaitHook = Hook;
    CoDeferred();
    for (i = 0; i < n; i++) {
        CHECK(CoDone[i] == 1 && Cox[i].Status == USB_ERR_ABORTED && Cox[i].Actual == 0,
              "a cancelled request is never reported as moved");
    }
    CHECK(StormPolls > 1, "polls ran");
    UsbClosePipe(p);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    NoViolation();
}

static void TestCancelStorms(void)
{
    int in, ended;

    for (in = 0; in < 2; in++) {
        for (ended = 0; ended < 5; ended++) {
            TestIsoCancelStorm(in, ended);
        }
        TestQueueCancelStorm(USB_EP_CONTROL, in);
        TestQueueCancelStorm(USB_EP_BULK, in);
        TestQueueCancelStorm(USB_EP_INTERRUPT, in);
    }
}

/* Design record 0122: every allocation of a pipe's open failed in turn (kind 0
   the plain memory, 1 the DMA pages): the open refused, nothing kept, the pages
   it took given back to the host; then the open succeeds. */
static int OpenArmed(USB_DEV *dev, const UCHAR *ep, int kind, int n)
{
    static USB_PIPE pipe;
    int mem = FhMemLive, dma = FhDmaLive, left, r;

    memset(&pipe, 0, sizeof(pipe));
    if (kind) {
        FhDmaFailAt = n;
    } else {
        FhMemFailAt = n;
    }
    r = UsbOpenPipe(dev, &pipe, ep);
    left = kind ? FhDmaFailAt : FhMemFailAt;
    FhDmaFailAt = FhMemFailAt = 0;
    if (r != USB_OK) {
        CHECK(left == 0, "refused only for the failed allocation");
        CHECK(FhMemLive == mem && FhDmaLive == dma, "nothing kept, its pages given back");
        return 1;
    }
    UsbClosePipe(&pipe);
    return left == 0;           /* 0: the open has fewer allocations than n */
}

static void TestAllocSweep(void)
{
    static const UCHAR *const eps[3] = { EpBulk, EpInt, EpIso };
    int e, kind, n;

    for (n = 1; n <= 64; n++) {
        int failed, dmaStart;
        dmaStart = 0;
        for (kind = 0; kind < 2; kind++) {
            Fresh("each allocation of the start failing");
            if (kind) {
                FhDmaFailAt = n;
            } else {
                FhMemFailAt = n;
            }
            failed = DoStart() != RDCU_OK;
            dmaStart += (kind ? FhDmaFailAt : FhMemFailAt) == 0;
            FhDmaFailAt = FhMemFailAt = 0;
            if (!failed) {
                (void)DoStop(RDCU_FALSE);
            }
            Finish();
            CHECK(FhMemLive == 0 && FhDmaLive == 0, "a start that failed left nothing");
        }
        if (dmaStart == 0) {
            break;
        }
    }
    CHECK(n > 1 && n <= 64, "the start's allocations were reached");
    for (e = 0; e < 3; e++) {
        for (kind = 0; kind < 2; kind++) {
            USB_DEV *dev;

            Fresh("each allocation of a pipe's open failing");
            CHECK(DoStart() == RDCU_OK, "started");
            dev = Attach();
            CHECK(dev != NULL, "attached");
            if (dev != NULL) {
                for (n = 1; n <= 1200 && OpenArmed(dev, eps[e], kind, n); n++) {
                }
                CHECK(n <= 1200, "the sweep ended");
            }
            (void)DoStop(RDCU_FALSE);
            Finish();
            CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every page back");
        }
    }
    NoViolation();
}

int main(void)
{
    TestAllocSweep();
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
    TestIrqPartialMaskPoll();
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
    TestBatchWait(2);
    TestBatchError(TD_STALLED | TD_CRCTO, USB_ERR_IO, "CRC/timeout in a later UHCI batch");
    TestBatchError(TD_STALLED, USB_ERR_STALL, "STALL in a later UHCI batch");
    TestLargeConfig(2048, 2048, 0);   /* 256 packets */
    TestLargeConfig(2056, 2056, 0);   /* 257 packets, one chain since record 0055, section 11 */
    TestLargeConfig(4096, 4096, 0);   /* 512 packets: the pipe's TDs whole */
    TestLargeConfig(4104, 4104, 1);   /* 513 packets: the enumerator's batches (record 0089) */
    TestLargeConfig(65535, 65535, 15);
    TestLargeConfig(65535, 2453, 1);
    TestControlChain(8, 0, 1, 0, 0, 0);
    TestControlChain(8, 1, 1, 0, 0, 0);
    TestControlChain(8, 2049, 1, 0, 0, 0);
    TestControlChain(8, 4096, 1, 0, 0, 0);
    TestControlChain(8, 4096, 0, 0, 0, 0);
    TestControlChain(64, 4096, 1, 1, 0, 0);
    TestControlChain(64, 4095, 0, 1, 0, 0);
    TestControlChain(16, 1000, 1, 1, 0, 0);
    TestControlChain(8, 4096, 1, 0, 300, 0);
    TestControlChain(8, 4096, 1, 0, 512, 0);
    TestControlChain(64, 129, 1, 0, 3, 0);
    TestControlChain(8, 4096, 1, 0, 0, 400);
    TestControlChain(64, 4096, 0, 0, 0, 64);
    /* the log's part: the identity, no notes (design record 0060, step 2a) */
    CHECK(RdcuCoreUhci.LogEntries == USB_LOGX_ENTRIES && RdcuCoreUhci.LogPart == UhciCtlLogPart &&
              RdcuCoreUhci.LogClear == UsbCtlLogClear,
          "the table names the part: identity, counters, ports, and the counting clear (record 0072)");
    TestFirmwareRecord();
    TestCreate();
    TestStart();
    TestHealthyStartReset(1000, 10);
    TestHealthyStartReset(3000, 16);
    TestHealthyStartReset(1000, 0);
    TestStartResetBound(0, 0);
    TestStartResetBound(10, 0);
    TestStartResetBound(10, 1);
    TestStartResetCancel(RDCU_CANCEL_STOPPING);
    TestStartResetCancel(RDCU_CANCEL_GONE);
    TestStartResetCleanup(0);
    TestStartResetCleanup(1);
    TestDmaNeed(0);
    TestDmaNeed(1);
    TestDmaNeedPipes();
    TestQueueDepth(EpBulkIn);
    TestQueueDepth(EpBulkOut);
    TestQueueDepth(EpInt);
    TestQueueIntBurst(0);
    TestQueueIntBurst(1);
    TestInterruptPartLifetime(PART_HELD, 1);
    TestInterruptParts(1, 0, 64, 0);
    TestInterruptParts(1, 0, 72, 0);
    TestInterruptParts(1, 0, 100, 0);
    TestInterruptParts(1, 0, UHCI_MAX_XFER, 0);
    TestInterruptParts(0, 0, 64, 0);
    TestInterruptParts(0, 0, 72, 0);
    TestInterruptParts(0, 0, 100, 0);
    TestInterruptParts(0, 0, UHCI_MAX_XFER, 0);
    TestInterruptParts(1, 1, 64, 0);
    TestInterruptParts(1, 1, 72, 0);
    TestInterruptParts(1, 1, 100, 0);
    TestInterruptParts(1, 1, UHCI_MAX_XFER, 0);
    TestInterruptParts(0, 1, 64, 0);
    TestInterruptParts(0, 1, 72, 0);
    TestInterruptParts(0, 1, 100, 0);
    TestInterruptParts(0, 1, UHCI_MAX_XFER, 0);
    TestInterruptParts(0, 0, 64, 1);
    TestInterruptParts(0, 1, 72, 1);
    TestInterruptParts(0, 0, 0, 0);
    TestInterruptPartEnding(USB_OK, 7);
    TestInterruptPartEnding(USB_OK, 9);
    TestInterruptPartEnding(USB_OK, 15);
    TestInterruptPartEnding(USB_OK, 16);
    TestInterruptPartEnding(USB_ERR_IO, 9);
    TestInterruptPartEnding(USB_ERR_STALL, 9);
    TestInterruptPartLifetime(PART_ABORT, 0);
    TestInterruptPartLifetime(PART_ABORT, 1);
    TestInterruptPartLifetime(PART_CANCEL_ONE, 0);
    TestInterruptPartLifetime(PART_CANCEL_ONE, 1);
    TestInterruptPartLifetime(PART_RESUME, 1);
    TestInterruptPartLifetime(PART_CANCEL_ASLEEP, 1);
    TestInterruptPartLifetime(PART_ABORT_ASLEEP, 1);
    TestInterruptPartLifetime(PART_FAIL_UNLINK, 1);
    TestInterruptPartLifetime(PART_STOP, 1);
    TestInterruptPartLifetime(PART_LOST, 1);
    TestInterruptPartLifetime(PART_MARK_DURING_SLEEP, 1);
    TestInterruptCancelAdmission();
    TestInterruptProvenRetire();
    TestInterruptFailDetached();
    TestQueueCapacity(8);
    TestQueueCapacity(16);
    TestQueueCapacity(64);
    TestQueueSoloError();
    TestQueueShort(0);
    TestQueueShort(1);
    TestQueueShort(2);
    TestQueueRestart();
    TestQueueOrder();
    TestQueueMarks(0);
    TestQueueMarks(1);
    TestQueueMarks(2);
    TestQueueFull();
    TestQueueUnlink(0, 0);
    TestQueueUnlink(1, 0);
    TestQueueUnlink(0, 1);
    TestQueueUnlink(1, 1);
    TestQueueEndsInCancel(EpInt, 0);
    TestQueueEndsInCancel(EpInt, 1);
    TestQueueEndsInCancel(EpBulkIn, 0);
    TestQueueFailDuringCancel(0);
    TestQueueFailDuringCancel(1);
    TestQueueStop();
    TestQueueSleepCancel();
    TestQueueCancel(0, 0);
    TestQueueCancel(0, 1);
    TestQueueCancel(1, 0);
    TestQueueCancel(1, 1);
    TestQueueCancel(2, 0);
    TestQueueCancel(2, 1);
    TestQueueCancel(2, 2);
    TestQueueError(TD_STALLED, USB_ERR_STALL, 1);
    TestQueueError(TD_CRCTO, USB_ERR_IO, 0);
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
    TestPowerFrame();
    TestPowerIsoPackets(0);
    TestPowerIsoPackets(1);
    TestPowerQueues();
    {
        int mode;

        for (mode = 0; mode < 9; mode++) TestPowerPublicRetire(mode);
    }
    {
        int fault;

        for (fault = 0; fault < 4; fault++) TestPowerFinalProof(fault);
    }
    TestPowerMessage(0);
    TestPowerMessage(1);
    TestPowerFailedWakeIrq();
    TestPowerPartialMaskIrq();
    TestPowerUnreadableStatus();
    TestPowerHaltDrainSleep();
    TestPowerHaltDrainDeadline();
    TestPowerResumeHalt();
    TestPowerLateResumeHalt();
    TestPowerHaltAfterStop();
    TestPowerHaltAdmission();
    TestPowerFailedSuspendIrq();
    TestPowerDevReset(RDCU_RESET_PORT);
    TestPowerDevReset(RDCU_RESET_CYCLE);
    TestPowerDeviceEntries();
    TestPowerRetained(0, 0, 0);
    TestPowerRetained(1, 1, 0);
    TestPowerRetained(0, 0, 1);
    TestPowerPolledPirq(0);
    TestPowerPolledPirq(1);
    TestPowerPolledPirq(2);
    TestPowerPolledPirq(3);
    {
        int fault;
        for (fault = 0; fault < 9; fault++) TestPowerFailure(fault);
    }
    TestIsoSlice();
    TestCancelStorms();
    TestCancelOne();
    TestFrozenReset();
    if (Fails == 0) {
        printf("test_uhci_ct: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_uhci_ct: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
