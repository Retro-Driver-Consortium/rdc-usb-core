/*
 * test_ohci_ct.c - the OHCI core on the host contract (design record 0056,
 * step 5c; section 9): src/ohci/hcohci.c built with RDCU_ON_CONTRACT and
 * included here, its table RdcuCoreOhci reached through the front
 * (src/common/rdcufront.c, the image's list below) over the shared layer's
 * contract build (src/common/rdcuctl.c and the units it serves), on the
 * fake host of the contract (fakehost.c).
 *
 * The register model is the fake's FhRegRead and FhRegWrite: HcControl's
 * functional state and InterruptRouting, HcCommandStatus's
 * HostControllerReset (USBSUSPEND after it, OpenHCI 1.0a, section 7.1.2)
 * and OwnershipChangeRequest (an SMM driver that owns the controller
 * clears InterruptRouting at it, and sets it at a hand-back's request),
 * the interrupt status and enables, HcFmInterval as after a reset, and a
 * root hub of two ports, no power switching, nothing connected. A
 * controller that ignores the halt ignores every write of HcControl; one
 * that lags ignores the first writes of USBRESET; a dead one reads all
 * ones and ignores writes.
 *
 * Cases: the create through the front (the state made, no register read,
 * a create whose state cannot be made); the start (the host's two steps in
 * their order, the reset between them, every cause masked at the second,
 * what the core states back; an interrupt mode's switch inside the start,
 * and its failure; a start refused before its bring-up, a short
 * structure and a second start, touching nothing); a step's failure at
 * each step (the host's
 * status answered, the controller stopped, bus mastering off, the rest of
 * the stop order freeing the start's memory); the pending word (a fatal
 * error the handler publishes, taken by the deferred run's exchange); the
 * stop proven, proven after the state lags, and not proven (a controller
 * that ignores the halt, its 500 stalls counted, one that reads all
 * ones); the halt at the host's request ignored, and HcControl's turns
 * (no turn, a turn ending within the bound,
 * a turn that does not end, the halt inside a list unlink's turn, a turn
 * begun after the mark writing nothing, the halt with the controller lock
 * held); the core's retirement, a pipe open on the core, the halt
 * proven and not proven; two starts of one controller, its state
 * poisoned after the release, no plain memory taken by a start; the
 * destroy; a failed start, the controller gone (HcRevision reading all
 * ones, and every register so); the hand-back to the firmware; the table's
 * members of the device layer, the shared layer's (src/common/rdcudev.c;
 * step 7, whose cases are test_ctdev.c's), and the entries not yet
 * supplied.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"

static unsigned DmaFrees;
static int ReleaseFreeKeptDone; /* kept end notices at the first private DMA free */
static void CountDmaFree(USB_HC *Hc, void *Ptr, ULONG Size);
#define HsDmaFree(hc, p, size) CountDmaFree((hc), (p), (size))
#include "../../src/ohci/hcohci.c"
#undef HsDmaFree

/* Work context, as the backend returns private DMA blocks to its pool. */
static void CountDmaFree(USB_HC *Hc, void *Ptr, ULONG Size)
{
    DmaFrees++;
    if (ReleaseFreeKeptDone < 0) {
        ReleaseFreeKeptDone = Hc->Host->KeptDoneCount;
    }
    HsDmaFree(Hc, Ptr, Size);
}

/* A word of a snapshot image (design record 0072) */
static RDCU_U32 SnapW(const unsigned char *b, RDCU_U32 off)
{
    return (RDCU_U32)b[off] | ((RDCU_U32)b[off + 1] << 8) | ((RDCU_U32)b[off + 2] << 16) |
           ((RDCU_U32)b[off + 3] << 24);
}

/* The body's head word i */
#define SNAPB(b, i) SnapW((b), RDCU_SNAP_HEADER_BYTES + 4UL * (i))

/* the image's list (rdcuhost.h): this core's table alone */
const RDCU_CORE *const RdcuCoreList[] = { &RdcuCoreOhci, RDCU_NULL };

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The register model ------------------------------------------------ */

static UCHAR Space[0x100];      /* the window's address; never read as memory */

static struct Regs {
    int     FrameFreeze;
    ULONG   FrameAt;
    ULONG   Control;
    ULONG   Status;
    ULONG   Enable;
    ULONG   Reg[0x40];
    int     Smm;                /* an SMM driver answers OwnershipChangeRequest */
    int     HaltNever;          /* HcControl's writes ignored */
    int     HaltLag;            /* writes of USBRESET still to be ignored */
    int     Dead;               /* all ones read, writes ignored */
    int     DeadRevision;       /* HcRevision alone reads all ones */
    int     Reads, Writes, ControlWrites;
    int     HcrStep;            /* the host's steps seen when the reset was written */
    int     OperStep;           /* when USBOPERATIONAL was written */
    int     RhStep;             /* at the first read of HcRhDescriptorA */
    ULONG   RhEnable;           /* the enables then */
    int     RhSeen;
    int     IrqMaskWrite, HaltWrite;
    int     IrqStatusMiss, IrqMaskStuck, IrqReadback;
    ULONG   IrqMaskKeep;
    int     MieStep;            /* the host's steps seen when MasterInterruptEnable was enabled */
    int     StatusDead;         /* HcInterruptStatus alone reads all ones */
    void  (*OnControlRead)(void);   /* run once at a read of HcControl, then cleared */
} R;

static struct RdcuHost Host;
static RDCU_CTL *Ctl;
static int PollUeInterrupt, UeAcks;
static RDCU_BOOL PollUeClaimed;

/* Advance only elapsed running time; explicit register readings can be frozen. */
static void FrameTick(void)
{
    ULONG now = RdcuSvcClockMs();
    if (!R.FrameFreeze && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_OPER) {
        R.Reg[OR_FMNUMBER / 4] = (R.Reg[OR_FMNUMBER / 4] + now - R.FrameAt) & 0xFFFF;
    }
    R.FrameAt = now;
}

/* Register model, any context, including interrupt exclusion. */
static RDCU_U32 ModelRead(volatile void *base, RDCU_U32 offset, int width)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    (void)width;
    FrameTick();
    R.Reads++;
    if (R.Dead || (R.DeadRevision && off == OR_REVISION)) {
        return 0xFFFFFFFFUL;
    }
    switch (off) {
    case OR_REVISION:
        return 0x10;
    case OR_CONTROL:
        if (R.OnControlRead != NULL) {
            void (*f)(void) = R.OnControlRead;
            R.OnControlRead = NULL;
            f();
        }
        return R.Control;
    case OR_CMDSTATUS:
        return 0;                           /* a reset ends at once */
    case OR_INTSTATUS:
        if (PollUeInterrupt && FhContext() == FH_CTX_DEFERRED && !FhIrqSyncDepth) {
            RDCU_U32 snapshot = R.Status;

            PollUeInterrupt = 0;
            FhSetContext(FH_CTX_INTERRUPT);
            PollUeClaimed = RdcuCtlInterrupt(Ctl);
            FhSetContext(FH_CTX_DEFERRED);
            return snapshot;
        }
        if (FhIrqSyncDepth && R.IrqStatusMiss) {
            R.IrqStatusMiss--;
            return 0xFFFFFFFFUL;
        }
        return R.StatusDead ? 0xFFFFFFFFUL : R.Status;
    case OR_INTENABLE:
        R.IrqReadback += FhIrqSyncDepth && FhCtlHeld();
        return R.Enable;
    case OR_INTDISABLE:
        return R.Enable;
    case OR_RHDESCA:
        if (!R.RhSeen) {
            R.RhSeen = 1;
            R.RhStep = Host.StepCount;
            R.RhEnable = R.Enable;
        }
        return 0x00000202UL;                /* two ports, no power switching */
    case 0x54:
    case 0x58:
        return 0x00000100UL;                /* powered, nothing connected */
    default:
        return R.Reg[(off / 4) & 0x3F];
    }
}

/* Register model, any context, including interrupt exclusion. */
static void ModelWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    (void)width;
    FrameTick();
    R.Writes++;
    if (R.Dead) {
        return;
    }
    switch (off) {
    case OR_CONTROL:
        if ((value & CTL_HCFS_MASK) == CTL_HCFS_RESET) {
            R.HaltWrite = R.Writes;
        }
        R.ControlWrites++;
        if (R.HaltNever) {
            return;
        }
        if (R.HaltLag > 0 && (value & CTL_HCFS_MASK) == CTL_HCFS_RESET) {
            R.HaltLag--;
            return;
        }
        R.Control = value;
        if ((value & CTL_HCFS_MASK) == CTL_HCFS_OPER) {
            R.OperStep = Host.StepCount;
        }
        break;
    case OR_CMDSTATUS:
        if (value & CS_HCR) {
            R.HcrStep = Host.StepCount;
            R.Control = (R.Control & CTL_IR) | 0xC0;    /* USBSUSPEND */
            R.Enable = 0;
            R.Status = 0;
        }
        if ((value & CS_OCR) && R.Smm) {
            R.Control ^= CTL_IR;            /* taken from the firmware, or given back */
        }
        break;
    case OR_INTSTATUS:
        if (value & INT_UE) {
            UeAcks++;
        }
        R.Status &= ~value;
        break;
    case OR_INTENABLE:
        if (value & INT_MIE) {
            R.MieStep = Host.StepCount;
        }
        R.Enable |= value;
        break;
    case OR_INTDISABLE:
        if (value == 0xC000007F && FhIrqSyncDepth && FhCtlHeld()) {
            R.IrqMaskWrite = R.Writes;
            if (R.IrqMaskStuck) {
                return;
            }
            value &= ~R.IrqMaskKeep;
        }
        R.Enable &= ~value;
        break;
    default:
        R.Reg[(off / 4) & 0x3F] = value;
        break;
    }
}

/* ---- Set-up ------------------------------------------------------------ */

/* the stalls a case counts, in microseconds */
static RDCU_U32 StallUs;

static void CountStall(RDCU_U32 us, void *c)
{
    (void)c;
    StallUs += us;
}

static RDCU_SETTING Settings[RDCU_SET_COUNT];
static RDCU_START Start;
static RDCU_STARTED Started;
static USB_HC *Hc;

static void FillStart(void)
{
    RDCU_U32 i;

    memset(&Start, 0, sizeof(Start));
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
    Start.Settings = Settings;
    Start.SettingCount = RDCU_SET_COUNT;
    Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    Start.Windows[0].Base = Space;
    Start.Windows[0].Length = sizeof(Space);
    Start.Windows[0].Kind = RDCU_WINDOW_MEMORY;
    Start.IrqMode = RDCU_IRQ_NONE;
    Start.PciCommand = 0x0006;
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

static USHORT PciCommand(void)
{
    return (USHORT)(Host.Pci[4] | (Host.Pci[5] << 8));
}

/* The runner: the deferred run at each virtual millisecond of a wait,
   once the case has started the controller */
static int Run;

static void Hook(RDCU_HOST *h, void *c)
{
    (void)h;
    (void)c;
    if (Run) {
        RdcuCtlDeferred(Ctl);
    }
}

/* A fresh fake and model, the controller created through the front; work
   context. */
static void Fresh(const char *name)
{
    RDCU_PCI_ID id;

    Case = name;
    FhReset();
    memset(&R, 0, sizeof(R));
    R.Reg[OR_FMINTERVAL / 4] = 0x27782EDFUL;
    FhHostInit(&Host);
    Host.PciIntxReserved = RDCU_TRUE;
    Host.WaitHook = Hook;
    Host.Pci[4] = 0x06;                     /* memory decoding, bus mastering */
    FhRegRead = ModelRead;
    FhRegWrite = ModelWrite;
    FhStallHook = NULL;
    FhXchgHook = NULL;
    Run = 0;
    FillStart();
    FhSetContext(FH_CTX_WORK);
    memset(&id, 0, sizeof(id));
    id.Vendor = 0x1045;
    id.Device = 0xC861;
    id.Class = RDCU_PCI_CLASS_OHCI;
    Ctl = RDCU_NULL;
    CHECK(RdcuCtlCreate(&Host, &id, &Ctl) == RDCU_OK && Ctl != RDCU_NULL, "created");
    Hc = (USB_HC *)(void *)Ctl;
}

static RDCU_STATUS DoStart(void)
{
    RDCU_STATUS s;

    memset(&Started, 0, sizeof(Started));
    FhSetContext(FH_CTX_WORK);
    s = RdcuCtlStart(Ctl, &Start, &Started);
    if (s == RDCU_OK) {
        Run = 1;
    }
    return s;
}

/* The stop order's rest after a stop or a failed start. */
static void Finish(void)
{
    Run = 0;
    FhSetContext(FH_CTX_WORK);
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
}

static void Destroy(void)
{
    FhSetContext(FH_CTX_WORK);
    RdcuCtlDestroy(Ctl);
}

static RDCU_BOOL Stop(void)
{
    Host.Cancel = RDCU_CANCEL_STOPPING;
    FhSetContext(FH_CTX_WORK);
    return RdcuCtlStop(Ctl, RDCU_FALSE);
}

/* A device of the root port's, its default pipe opened on the core alone */
static USB_DEV Dev;

static void OpenEp0(void)
{
    memset(&Dev, 0, sizeof(Dev));
    Dev.Hc = Hc;
    Dev.Speed = USB_SPEED_FULL;
    Dev.Address = 1;
    Dev.Ep0.Dev = &Dev;
    Dev.Ep0.Type = USB_EP_CONTROL;
    Dev.Ep0.MaxPacket = 8;
    CHECK(Hc->Ops->PipeOpen(&Dev.Ep0) == USB_OK && Dev.Ep0.HcPriv != NULL, "the default pipe opened on the core");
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
    RdcuCtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
}

/* the transfer the core has, retired by the model as the controller would
   write it: its one TD done with the whole 64 bytes, then a deferred run */
static void CoRetire(OED *qb)
{
    USB_XFER *X;
    int k;

    if (qb == NULL || qb->Used == 0) {
        CoDeferred();
        return;
    }
    X = qb->Pipe->Cur;
    if (X == NULL) {
        CoDeferred();
        return;
    }
    k = qb->Order[0];
    qb->Td[k][0] &= ~0xF0000000UL;  /* CC_NOERROR */
    qb->Td[k][1] = 0;               /* the whole TD transferred */
    qb->Td[k][TD_OWN] = 0;          /* returned from the done queue */
    qb->Ed[2] = X->Hc[0];           /* HeadP past it (the dummy TD) */
    CoDeferred();
}

/* ---- Cases ------------------------------------------------------------- */

static void TestCreate(void)
{
    RDCU_PCI_ID id;
    OHC *o;
    int mem;

    Fresh("the create through the front");
    CHECK(RDCU_CTL_CORE(Ctl) == &RdcuCoreOhci, "the head names the core's table");
    o = (OHC *)Hc->Priv;
    CHECK(o != NULL && o->Hc == Hc && !o->Started && OHCP(Hc) == NULL, "OHC made, not started");
    CHECK(R.Reads == 0 && R.Writes == 0, "no register touched");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_BUSY, "OHCI NONE before start is busy");
    CHECK(R.Reads == 0 && R.Writes == 0 && Host.PciReads == 0 && Host.PciWrites == 0 &&
          Host.IrqSyncCalls == 0, "OHCI NONE before start makes no register, PCI or IRQ sync access");
    mem = FhMemLive;
    CHECK(mem > 0, "plain memory taken");
    Destroy();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "the destroy gave every block back");
    NoViolation();

    Fresh("a create whose state cannot be made");
    Destroy();
    FhMemFailAt = mem;                      /* the last of the create's, OHC */
    memset(&id, 0, sizeof(id));
    id.Class = RDCU_PCI_CLASS_OHCI;
    Ctl = (RDCU_CTL *)&id;
    CHECK(RdcuCtlCreate(&Host, &id, &Ctl) == RDCU_E_NOMEM, "RDCU_E_NOMEM");
    CHECK(FhMemLive == 0, "nothing kept");
    FhMemFailAt = 0;
    NoViolation();
}

static void TestStart(void)
{
    OHC *o;
    int mem;

    Fresh("the start");
    mem = FhMemLive;
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    CHECK(o != NULL && o->Started && Hc->Running && Hc->NumPorts == 2, "running, two ports");
    CHECK(Host.StepCount == 2 && Host.StepSeen[0] == RDCU_STEP_BEFORE_RESET &&
          Host.StepSeen[1] == RDCU_STEP_BEFORE_ENABLE, "the two steps in their order");
    CHECK(R.HcrStep == 1, "the reset written after the first step");
    CHECK(R.OperStep == 1, "the operational state before the second");
    CHECK(R.RhSeen && R.RhStep == 2 && (R.RhEnable & INT_MIE) == 0, "every cause masked at the second step");
    CHECK((PciCommand() & 0x0004) != 0, "bus mastering on");
    CHECK(Started.DeferredPeriodMs == 10 && Started.WorkPeriodMs == 100 && Started.TimerCount == 0,
          "what the core states back");
    CHECK(o != NULL && !o->IrqBuilt, "polled: no interrupt bits built");
    CHECK(FhMemLive == mem, "no plain memory taken by the start");
    CHECK(Stop() == RDCU_TRUE, "the stop proven");
    CHECK((R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET, "USBRESET");
    CHECK(Host.StepCount == 3 && Host.StepSeen[2] == RDCU_STEP_HALTED, "the stop's step");
    Finish();
    CHECK(FhDmaLive == 0 && !o->Started && OHCP(Hc) == NULL, "the release gave the start's memory back");
    Destroy();
    CHECK(FhMemLive == 0, "the destroy gave the rest back");
    NoViolation();

    Fresh("a start with interrupts");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(OHCP(Hc) != NULL && OHCP(Hc)->IrqBuilt && OHCP(Hc)->IrqCauses && Hc->Irq.Live, "interrupt bits built, live");
    CHECK((R.Enable & (INT_MIE | INT_WDH | INT_UE)) == (INT_MIE | INT_WDH | INT_UE), "the causes enabled");
    CHECK(R.MieStep == 2, "enabled after the second step");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();

    Fresh("a start whose interrupt switch fails");
    Start.IrqMode = RDCU_IRQ_LINE;
    R.StatusDead = 1;
    CHECK(DoStart() == RDCU_E_IO, "the switch's answer");
    CHECK(Host.StepCount == 2 && R.MieStep == 0, "both steps, nothing enabled");
    CHECK(!Hc->Running && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET, "the controller stopped");
    CHECK((PciCommand() & 0x0004) == 0, "bus mastering off");
    Finish();
    CHECK(FhDmaLive == 0, "the release gave the start's memory back");
    Destroy();
    CHECK(FhMemLive == 0, "the destroy gave the rest back");
    NoViolation();

    Fresh("a start refused before its bring-up");
    Start.Size = sizeof(RDCU_START) - 4;
    CHECK(DoStart() == RDCU_E_PARAM, "a short structure: RDCU_E_PARAM");
    CHECK(R.Reads == 0 && R.Writes == 0 && Host.StepCount == 0, "nothing touched");
    Start.Size = sizeof(RDCU_START);
    CHECK(DoStart() == RDCU_OK, "started");
    R.Reads = R.Writes = 0;
    CHECK(DoStart() == RDCU_E_BUSY, "a second start: RDCU_E_BUSY");
    CHECK(R.Reads == 0 && R.Writes == 0 && Host.StepCount == 2, "nothing touched");
    CHECK(Hc->Running && OHCP(Hc) != NULL && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_OPER, "still running");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

static void TestStepFail(RDCU_U32 step)
{
    OHC *o;

    Fresh(step == RDCU_STEP_BEFORE_RESET ? "the first step failed" : "the second step failed");
    Host.StepAnswer[step] = RDCU_E_REFUSED;
    CHECK(DoStart() == RDCU_E_REFUSED, "the host's own status answered");
    o = (OHC *)Hc->Priv;
    CHECK(Host.StepCount == (int)step, "no step after the failed one");
    CHECK(step != RDCU_STEP_BEFORE_RESET || R.HcrStep == 0, "no reset after the first step's failure");
    CHECK(!Hc->Running && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET, "the controller stopped");
    CHECK((PciCommand() & 0x0004) == 0, "bus mastering off");
    CHECK(!Hc->DmaKept && Host.DmaKept == 0, "the halt proven, nothing kept");
    Finish();
    CHECK(FhDmaLive == 0 && !o->Started, "the release gave the start's memory back");
    Destroy();
    CHECK(FhMemLive == 0, "the destroy gave the rest back");
    NoViolation();
}

/* Work context, with simulated interrupt and deferred calls. */
static void TestPending(void)
{
    OHC *o;

    Fresh("the pending word");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    R.Status = INT_UE;
    Run = 0;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE, "the interrupt the controller's");
    CHECK(o->FatalWord == 1 && Host.Kicks > 0, "the word published, a kick");
    CHECK(!o->CoreHalt && !Hc->Failed, "nothing failed in the handler");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    CHECK(o->FatalWord == 0, "the word taken");
    CHECK(o->CoreHalt && Hc->Failed, "the controller failed by the deferred run");
    CHECK((R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET, "USBRESET written");
    CHECK(Host.Failed == 1, "the failure told once");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

static void TestStop(int kind)
{
    static const char *const names[] = {
        "the stop proven after the state lags",
        "the stop not proven: the halt ignored",
        "the stop not proven: all ones"
    };
    int mem, dma;

    Fresh(names[kind]);
    CHECK(DoStart() == RDCU_OK, "started");
    if (kind == 0) {
        R.HaltLag = 3;
    } else if (kind == 1) {
        R.HaltNever = 1;
    } else {
        R.Dead = 1;
    }
    R.ControlWrites = 0;
    StallUs = 0;
    FhStallHook = CountStall;
    if (kind == 0) {
        CHECK(Stop() == RDCU_TRUE, "proven");
        CHECK(R.ControlWrites == 4, "USBRESET written again at each read of another state");
        CHECK(!Hc->DmaKept && Host.DmaKept == 0, "nothing kept");
        Finish();
        CHECK(FhDmaLive == 0, "the start's memory given back");
        Destroy();
        CHECK(FhMemLive == 0, "the rest given back");
    } else {
        CHECK(Stop() == RDCU_FALSE, "not proven");
        CHECK(Hc->DmaKept && Host.DmaKept == 1, "the memory kept, told once");
        CHECK(kind != 1 || (R.ControlWrites == 501 && StallUs == 50000UL),
              "USBRESET written again within the bound: 500 stalls of 100 us");
        dma = FhDmaLive;
        Finish();
        CHECK(FhDmaLive == dma, "the release gave nothing back");
        mem = FhMemLive;
        Destroy();
        CHECK(FhMemLive == mem, "the destroy freed nothing of a controller whose halt was not proven");
        FhStallHook = NULL;
        CHECK(Host.DmaKept == 1, "told once");
    }
    NoViolation();
}

/* The other party's end of a turn: the stall hook ends it after a count */
static int TurnEndsAfter;

static void TurnEnds(RDCU_U32 us, void *c)
{
    OHC *o = (OHC *)c;

    (void)us;
    if (TurnEndsAfter > 0 && --TurnEndsAfter == 0) {
        o->CtlWriters--;
    }
}

static int HaltAnswer;

/* another processor's halt while this turn has counted itself. The core's
   halt itself, not the entry: the fake tracks one holder of the lock, and
   the entry's notice, made with no lock held on the other processor, would
   be counted as made under this turn's lock (the entry's notice is the
   case of a turn that does not end) */
static void HaltNow(void)
{
    OHC *o = OHCP(Hc);

    CHECK(o->CtlWriters == 1, "inside a turn");
    HaltAnswer = OhciHalt(Hc);
}

/* the exchanges seen, by the word each was made on */
static volatile RDCU_U32 *XchgSeen;

static void SeeXchg(volatile RDCU_U32 *p, RDCU_U32 value, void *c)
{
    (void)c;
    if (value == 1 && p == &OHCP(Hc)->HostHalt) {
        XchgSeen = p;
    }
}

static void TestHalt(void)
{
    OHC *o;
    OS_IRQL irql;
    int w;

    Fresh("the halt with no turn");
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    XchgSeen = NULL;
    FhXchgHook = SeeXchg;
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE, "seen");
    FhXchgHook = NULL;
    CHECK(XchgSeen == &o->HostHalt, "the mark set by an exchange");
    CHECK(o->HostHalt == 1 && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET, "marked, USBRESET");
    CHECK(Stop() == RDCU_TRUE, "the stop proven after it");
    Finish();
    Destroy();
    NoViolation();

    Fresh("the halt ignored");
    CHECK(DoStart() == RDCU_OK, "started");
    R.HaltNever = 1;
    R.ControlWrites = 0;
    StallUs = 0;
    FhStallHook = CountStall;
    CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE, "not seen");
    FhStallHook = NULL;
    CHECK(R.ControlWrites == 500 && StallUs == 50000UL, "USBRESET written within the bound: 500 stalls of 100 us");
    CHECK(Hc->DmaKept && Host.DmaKept == 1, "the memory kept, told");
    Run = 0;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(RdcuCtlStop(Ctl, RDCU_FALSE) == RDCU_FALSE && Host.DmaKept == 1, "the stop not proven, told once");
    Finish();
    Destroy();
    NoViolation();

    Fresh("a turn ending within the halt's bound");
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    o->CtlWriters = 1;
    TurnEndsAfter = 5;
    FhStallHook = TurnEnds;
    FhStallHookContext = o;
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE, "seen");
    CHECK(TurnEndsAfter == 0 && o->CtlWriters == 0, "waited for the turn");
    FhStallHook = NULL;
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();

    Fresh("a turn that does not end");
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    o->CtlWriters = 1;
    w = R.ControlWrites;
    CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE, "not seen");
    CHECK(R.ControlWrites == w, "HcControl not written");
    CHECK(Hc->DmaKept && Host.DmaKept == 1, "the memory kept, told");
    o->CtlWriters = 0;
    Run = 0;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(RdcuCtlStop(Ctl, RDCU_FALSE) == RDCU_FALSE, "the stop after it not proven either");
    CHECK(Host.DmaKept == 1, "told once");
    Finish();
    Destroy();
    NoViolation();

    Fresh("the halt inside a list unlink's turn");
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    OpenEp0();
    HaltAnswer = USB_OK;
    R.OnControlRead = HaltNow;
    w = R.ControlWrites;
    Hc->Ops->PipeClose(&Dev.Ep0);
    CHECK(HaltAnswer == USB_ERR_DMAKEPT, "the halt not proven while the turn runs");
    CHECK(Hc->DmaKept, "kept");
    CHECK(o->CtlWriters == 0, "the turns ended");
    CHECK(R.ControlWrites == w + 1, "the turn's own write only; the second half wrote nothing");
    Run = 0;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(RdcuCtlStop(Ctl, RDCU_FALSE) == RDCU_FALSE && Host.DmaKept == 1, "the stop not proven, the memory told kept");
    Finish();
    Destroy();
    NoViolation();

    Fresh("a turn begun after the mark");
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    OpenEp0();
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE, "seen");
    w = R.ControlWrites;
    Hc->Ops->PipeClose(&Dev.Ep0);
    CHECK(R.ControlWrites == w, "the unlink wrote no HcControl");
    CHECK((R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET, "still USBRESET");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    CHECK(FhDmaLive == 0, "the release gave every block back");
    Destroy();
    NoViolation();

    Fresh("the halt with the controller lock held");
    CHECK(DoStart() == RDCU_OK, "started");
    irql = HsLock(Hc);
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE, "seen, no lock taken");
    HsUnlock(Hc, irql);
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

/* The core's retirement (OhciRetire), a device's default pipe open on the
   core at the stop: proven, the ED still its pipe's, the client's close
   giving it back; not proven, the ED no longer named by its pipe, so that
   no close frees it */
static void TestRetire(void)
{
    int dma;

    Fresh("the retirement after a halt proven");
    CHECK(DoStart() == RDCU_OK, "started");
    OpenEp0();
    CHECK(Stop() == RDCU_TRUE, "proven");
    CHECK(Dev.Ep0.HcPriv != NULL, "the ED still the pipe's");
    FhSetContext(FH_CTX_WORK);
    Hc->Ops->PipeClose(&Dev.Ep0);
    Finish();
    CHECK(FhDmaLive == 0, "every block given back");
    Destroy();
    NoViolation();

    Fresh("the retirement after a halt not proven");
    CHECK(DoStart() == RDCU_OK, "started");
    OpenEp0();
    R.HaltNever = 1;
    CHECK(Stop() == RDCU_FALSE, "not proven");
    CHECK(Dev.Ep0.HcPriv == NULL, "the ED no longer named by its pipe");
    dma = FhDmaLive;
    FhSetContext(FH_CTX_WORK);
    Hc->Ops->PipeClose(&Dev.Ep0);
    Finish();
    CHECK(FhDmaLive == dma, "nothing given back");
    Destroy();
    NoViolation();
}

static void TestTwoStarts(void)
{
    OHC *o;
    int mem;
    int dma;

    Fresh("two starts, the state poisoned between");
    CHECK(DoStart() == RDCU_OK, "the first start");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    dma = FhDmaLive;
    CHECK(dma == 0, "the release gave every block back");
    o = (OHC *)Hc->Priv;
    /* every field poisoned but those kept across starts (Hc) and the
       started word the release cleared (design record 0056, section 5.6) */
    memset(o, 0xA5, sizeof(OHC));
    o->Hc = Hc;
    o->Started = 0;
    mem = FhMemLive;
    Host.Cancel = RDCU_CANCEL_NONE;
    Host.StepCount = 0;
    R.HcrStep = R.OperStep = 0;
    R.RhSeen = 0;
    CHECK(DoStart() == RDCU_OK, "the second start");
    CHECK(o->Hc == Hc, "Hc kept");
    CHECK(o->Started && !o->HostHalt && !o->CoreHalt && o->CtlWriters == 0 && o->FatalWord == 0 &&
          o->Regs == Space && !o->IrqCauses && !o->IrqBuilt && o->WdhSeen == 0 && o->PollTook == 0 &&
          o->PollSeen == 0 && o->IsoList == NULL && o->Zombie == NULL && o->IsoZombie == NULL &&
          o->DoneBad == 0 && o->DoneWait == 0 && o->OutPackets == 0 && o->Head[0].Next == NULL &&
          o->TreeFirst[0] == NULL && o->Load[0] == 0, "every field the start resets read afresh");
    CHECK(Host.StepCount == 2 && R.HcrStep == 1 && R.RhStep == 2, "the same steps");
    CHECK(FhMemLive == mem, "no plain memory taken");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    CHECK(FhDmaLive == 0, "the release gave every block back");
    Destroy();
    CHECK(FhMemLive == 0, "the destroy gave the rest back");
    NoViolation();
}

static void TestGoneStart(void)
{
    Fresh("a failed start, the controller gone");
    R.DeadRevision = 1;
    CHECK(DoStart() == RDCU_E_GONE, "RDCU_E_GONE");
    CHECK(Host.StepCount == 0, "no step");
    CHECK(!Hc->Running, "not running");
    CHECK(!Hc->DmaKept && Host.DmaKept == 0, "its halt read: nothing kept");
    Finish();
    Destroy();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block given back");
    NoViolation();

    Fresh("a failed start, the controller reading all ones");
    R.Dead = 1;
    CHECK(DoStart() == RDCU_E_GONE, "RDCU_E_GONE");
    CHECK(Host.StepCount == 0, "no step");
    CHECK(Hc->DmaKept && Host.DmaKept == 1, "its halt not proven: kept, told");
    Finish();
    Destroy();
    CHECK(FhMemLive > 0, "the destroy freed nothing");
    NoViolation();
}

static void TestBios(void)
{
    RDCU_U32 outcome = 0;

    Fresh("the hand-back of a controller taken from the firmware");
    R.Smm = 1;
    R.Control = CTL_IR;
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(Hc->Bios.Acquired && Hc->Bios.Owed && (R.Control & CTL_IR) == 0, "taken from the firmware");
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_BUSY && outcome == RDCU_BIOS_REFUSED, "refused while running");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN, "given back");
    CHECK((R.Control & CTL_IR) != 0 && !Hc->Bios.Owed, "the firmware's again");
    Destroy();
    NoViolation();

    Fresh("the hand-back with nothing owed");
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED, "nothing to give back");
    CHECK(RdcuCtlBiosReturn(Ctl, RDCU_NULL) == RDCU_E_PARAM, "no outcome: RDCU_E_PARAM");
    Destroy();
    NoViolation();

    Fresh("the hand-back after a halt not proven");
    R.Smm = 1;
    R.Control = CTL_IR;
    CHECK(DoStart() == RDCU_OK, "started");
    R.HaltNever = 1;
    CHECK(Stop() == RDCU_FALSE, "not proven");
    Finish();
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_FAILED && outcome == RDCU_BIOS_REFUSED, "refused");
    Destroy();
    NoViolation();
}

static void TestStubs(void)
{
    RDCU_U32 bytes = 7;
    RDCU_SIZE size = 7;
    RDCU_U8 setup[8];
    UCHAR buf[8];

    Fresh("the entries not yet supplied");
    CHECK(DoStart() == RDCU_OK, "started");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_NOT_SUPPLIED && RdcuCtlResume(Ctl) == RDCU_E_NOT_SUPPLIED,
          "no suspend with the devices kept");
    CHECK(RdcuCtlShutdown(Ctl) == RDCU_FALSE, "no shutdown of its own");
    /* the snapshot (design record 0072, section 2) */
    {
        static unsigned char img[2048];
        USB_HC *hc = (USB_HC *)(void *)Ctl;
        OHC *o = OHCP(hc);
        RDCU_SIZE n = 0;
        RDCU_U32 ra, pa, sa, r;
        int k = 0;
        int ok = 1;

        ULONG keep80 = o != NULL ? o->Hcca[0x20] : 0;
        ULONG keep84 = o != NULL ? o->Hcca[0x21] : 0;

        /* the HCCA's two words told apart */
        if (o != NULL) {
            o->Hcca[0x20] = 0x1234;
            o->Hcca[0x21] = 0x5678;
        }
        memset(img, 0xEE, sizeof(img));
        CHECK(RdcuCtlSnapshot(Ctl, buf, sizeof(buf), &size) == RDCU_E_PARAM && size == 0,
              "a buffer below the header refused");
        CHECK(RdcuCtlSnapshot(Ctl, img, sizeof(img), &n) == RDCU_OK && n == SnapW(img, 16),
              "the snapshot whole");
        CHECK(SnapW(img, 20) == RDCU_LOG_CORE_OHCI && SnapW(img, 28) == 0, "OHCI's image, its registers read");
        ra = SNAPB(img, RDCU_SNAPB_REGS_AT);
        pa = SNAPB(img, RDCU_SNAPB_PORTS_AT);
        sa = SNAPB(img, RDCU_SNAPB_SCHED_AT);
        CHECK(SNAPB(img, RDCU_SNAPB_REG_WORDS) == 20 && SNAPB(img, RDCU_SNAPB_SCHED_WORDS) == 6,
              "twenty registers, six schedule words");
        for (r = OR_REVISION; r <= OR_RHSTATUS; r += 4) {
            if (r == OR_INTDISABLE) {
                continue;
            }
            if (SnapW(img, ra + 4 * (RDCU_U32)k) != Rd(o, r)) {
                ok = 0;
            }
            k++;
        }
        CHECK(o != NULL && ok && k == 20, "00h to 50h but HcInterruptDisable, in order");
        CHECK(SnapW(img, pa) == Rd(o, OR_RHPORT(1)) && SnapW(img, pa + 12) == Rd(o, OR_RHPORT(2)),
              "each HcRhPortStatus");
        CHECK(SnapW(img, sa) == o->HccaPhys && SnapW(img, sa + 4) == o->Hcca[0x20] &&
                  SnapW(img, sa + 8) == o->Hcca[0x21] && SnapW(img, sa + 12) == o->Head[1].EdPhys &&
                  SnapW(img, sa + 16) == o->Head[2].EdPhys && SnapW(img, sa + 20) == o->Head[3].EdPhys,
              "the HCCA and the list heads");
        if (o != NULL) {
            o->Hcca[0x20] = keep80;
            o->Hcca[0x21] = keep84;
        }
    }
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_PARAM, "a switch on of a controller started polled refused");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "polled: already so");
    memset(setup, 0, sizeof(setup));
    CHECK(RdcuCoreOhci.XferSubmit == UsbDlXferSubmit && RdcuCoreOhci.XferCancelRequest == UsbDlXferCancelRequest &&
          RdcuCoreOhci.XferCancel == UsbDlXferCancel && RdcuCoreOhci.DevControl == UsbDlDevControl &&
          RdcuCoreOhci.DevControlData == UsbDlDevControlData && RdcuCoreOhci.DevInfo == UsbDlDevInfo &&
          RdcuCoreOhci.DevPipe0 == UsbDlDevPipe0, "the device layer's entries the shared layer's (step 7)");
    CHECK(RdcuCoreOhci.XferCancelOne == UsbDlXferCancelOne, "the one-transfer cancel the shared layer's (record 0065)");
    CHECK(RdcuCoreOhci.DevSelectConfig == UsbDlDevSelectConfig,
          "RdcuDevSelectConfig the shared layer's since record 0071, section 10");
    CHECK(RdcuCoreOhci.PipeOpen == UsbDlPipeOpen && RdcuCoreOhci.PipeClose == UsbDlPipeClose &&
          RdcuCoreOhci.PipeReset == UsbDlPipeReset, "a pipe's open, close and reset the shared layer's");
    CHECK(RdcuCoreOhci.DevSelectAlt == UsbDlDevSelectAlt && RdcuCoreOhci.DevReset == UsbDlDevReset,
          "RdcuDevSelectAlt and RdcuDevReset the shared layer's since step 7's rest (question 1234)");
    CHECK(RdcuCoreOhci.CtlFrame == UsbDlCtlFrame && RdcuCoreOhci.PipeIsoInfo == UsbDlPipeIsoInfo,
          "RdcuCtlFrame and RdcuPipeIsoInfo the shared layer's (record 0063, step 3o)");
    CHECK(RdcuCoreOhci.XferSubmit(RDCU_NULL, RDCU_NULL) == RDCU_E_PARAM, "XferSubmit: no pipe, refused");
    CHECK(RdcuCoreOhci.XferCancelRequest(RDCU_NULL) == 0, "XferCancelRequest: no pipe, none marked");
    CHECK(RdcuCoreOhci.XferCancel(RDCU_NULL) == RDCU_E_PARAM, "XferCancel: no pipe, refused");
    CHECK(RdcuCoreOhci.DevControl(RDCU_NULL, setup, 0, 0, &bytes) == RDCU_CTL_NOT_SENT && bytes == 0,
          "DevControl: no device, not sent");
    CHECK(RdcuCoreOhci.DevControlData(RDCU_NULL, buf, sizeof(buf)) == 0, "DevControlData: no device, nothing");
    CHECK(RdcuCoreOhci.DevInfo(RDCU_NULL, RDCU_NULL) == RDCU_E_PARAM, "DevInfo: no device, refused");
    CHECK(RdcuCoreOhci.DevPipe0(RDCU_NULL) == RDCU_NULL, "DevPipe0: no device, none");
    CHECK(RdcuCoreOhci.Version == RDCU_CONTRACT_VERSION && RdcuCoreOhci.Class == RDCU_PCI_CLASS_OHCI,
          "the table's version and class");
    CHECK(RdcuCtlStart(Ctl, RDCU_NULL, &Started) == RDCU_E_PARAM, "a start with no structure: RDCU_E_PARAM");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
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
    Destroy();
    NoViolation();
}

/* the isochronous slice's part of the core (design record 0063, step 3o):
   the frame counter read through the table, its 16-bit mask and no
   microframe, FALSE for a controller reading all ones, and the pipe's
   capacity stated at the start */
static void TestIso(void)
{
    ULONG raw;
    ULONG mask;
    ULONG uf;
    OS_IRQL irql;

    Fresh("the frame counter and the pipe's capacity");
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(Hc->Ops->FrameRead != NULL, "the table reads the counter");
    CHECK(Hc->IsoMaxPackets == 63, "the pipe's capacity: 63 packets, OISO_TDS less the ring's dummy");
    irql = HsLock(Hc);
    R.FrameFreeze = 1;
    R.Reg[OR_FMNUMBER / 4] = 0x2EDC;
    CHECK(Hc->Ops->FrameRead(Hc, &raw, &mask, &uf) && raw == 0x2EDC && mask == 0xFFFF &&
          uf == USB_NO_UFRAME, "FMNUMBER's 16 bits, no microframe");
    R.Dead = 1;
    CHECK(!Hc->Ops->FrameRead(Hc, &raw, &mask, &uf), "a controller reading all ones: FALSE");
    R.Dead = 0;
    HsUnlock(Hc, irql);
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

static void TestCancelOne(void)
{
    USB_PIPE pb;
    OED *qb;
    RDCU_U32 nb = 0;
    int reads;
    int writes;
    int wakes;
    int kicks;

    Fresh("the one-transfer cancel: the one the core has, marked alone");
    CHECK(DoStart() == RDCU_OK, "started");
    memset(&Dev, 0, sizeof(Dev));
    Dev.Hc = Hc;
    Dev.Speed = USB_SPEED_FULL;
    Dev.Address = 1;
    CHECK(UsbOpenPipe(&Dev, &pb, EpBulkIn) == USB_OK, "bulk pipe opened");
    qb = (OED *)pb.HcPriv;
    CHECK(qb != NULL, "the core's endpoint descriptor");
    if (qb == NULL) {
        Finish();
        Destroy();
        return;
    }
    CoOrderN = 0;
    CoCancelFrom = -1;
    CoCancelOf = -1;
    CHECK(CoSubmit(0, &pb) == USB_OK, "one in flight");
    CHECK(qb->Used == 1 && (qb->Td[qb->Order[0]][0] >> 28) == 0xF, "its TD the controller's");
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE, "marked");
    CHECK(pb.Gate == 1 && Hc->AskHead == &pb && Host.Wakes == wakes + 1 && Host.Kicks == kicks,
          "the gate closed, the hardware part owed to the work entry, a deferred run asked, not made");
    CHECK(qb->Used == 1 && (qb->Td[qb->Order[0]][0] >> 28) == 0xF, "the core not asked yet: its TD still active");
    CHECK(CoSubmit(1, &pb) == USB_OK && CoSubmit(2, &pb) == USB_OK, "two more accepted behind the gate");
    CHECK(pb.HeldHead != NULL && pb.HeldHead->Req == &CoReq[1] && !pb.HeldHead->Marked &&
          pb.HeldTail != NULL && pb.HeldTail->Req == &CoReq[2] && !pb.HeldTail->Marked,
          "both held, neither marked");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE && pb.Gate == 2,
          "the one the core has again: marked alone, the held ones not");

    Case = "the one-transfer cancel: the hardware part";
    {
        int sleeps = Host.Sleeps;
        FhSetContext(FH_CTX_WORK);
        (void)RdcuCtlWork(Ctl, &nb);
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
    CHECK(qb->Used == 0, "no TD left on the endpoint descriptor");

    Case = "the one-transfer cancel: nothing to mark";
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    reads = R.Reads;
    writes = R.Writes;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_FALSE, "its callback done: not marked");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[3]) == RDCU_FALSE, "never submitted: not marked");
    CHECK(UsbDlXferCancelOne(RDCU_NULL, &CoReq[1]) == RDCU_FALSE &&
          UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, RDCU_NULL) == RDCU_FALSE,
          "no pipe, no transfer: not marked");
    CHECK(Host.Wakes == wakes && Host.Kicks == kicks && R.Reads == reads && R.Writes == writes && pb.Gate == 0,
          "nothing asked, no register touched");

    UsbClosePipe(&pb);
    CHECK(Stop() == RDCU_TRUE, "stopped, proven");
    Finish();
    Destroy();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();

    Fresh("the one-transfer cancel: the middle held one ended from inside another's callback");
    CHECK(DoStart() == RDCU_OK, "started");
    memset(&Dev, 0, sizeof(Dev));
    Dev.Hc = Hc;
    Dev.Speed = USB_SPEED_FULL;
    Dev.Address = 1;
    CHECK(UsbOpenPipe(&Dev, &pb, EpBulkIn) == USB_OK, "bulk pipe opened");
    qb = (OED *)pb.HcPriv;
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
    FhSetContext(FH_CTX_WORK);
    (void)RdcuCtlWork(Ctl, &nb);
    CHECK(pb.Gate == 0 && Hc->AskHead == NULL && pb.Cur != NULL && pb.Cur->Req == &CoReq[2],
          "nothing marked left, so the core was not asked; the gate open, the last one given");
    CoRetire(qb);
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK, "the last one completes normally");
    CHECK(CoOrder[0] == 1 && CoOrder[1] == 2 && CoOrder[2] == 3,
          "the three called back in their order, the middle cancelled between two successes");

    UsbClosePipe(&pb);
    CHECK(Stop() == RDCU_TRUE, "stopped, proven");
    Finish();
    Destroy();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}


#define R73OfferCheck(out) ((out).Offered == 0 && R73Outstanding == 1)
#define R73_BAD_COUNT 12
#define R73Fresh() Fresh("record 0073: firmware record")
#define R73Start() DoStart()
#define R73Accesses() R.Reads
static void R73NewModel(void) { Run = 0; }
static void R73Firmware(int smi) { (void)smi; R.Smm = 1; R.Control = CTL_IR; }
static void R73Return(int mode, const RDCU_BIOS_RECORD *rec)
{
    RDCU_U32 outcome;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
          outcome == (mode == 0 ? RDCU_BIOS_NOT_ACQUIRED : RDCU_BIOS_TAKEN),
          "0073: second owner's hand-back outcome");
    if (mode != 0) {
        CHECK((R.Control & CTL_IR) != 0 && (Host.Pci[4] & 6UL) == (rec->PciCmd & 6),
              "0073: firmware re-entry and original PCI Command restored");
    }
}
#include "firmware_record_cases.h"

/* Test driver, work context except for the simulated interrupt. */
static void TestIrqQuiesce(void)
{
    int accesses, writes;

    Fresh("0109 OHCI live stop");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK && Hc->Irq.Live, "started on the line");
    CHECK(Stop() == RDCU_TRUE, "stop proven");
    CHECK(R.IrqMaskWrite > 0 && R.HaltWrite > R.IrqMaskWrite && R.Enable == 0 &&
          !Hc->Irq.Armed, "all causes masked inside IRQ sync before halt");
    Finish();
    Destroy();
    NoViolation();

    Fresh("0109 OHCI pending cause after NONE");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started on the line");
    R.Status |= INT_WDH;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "masked");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && (R.Status & INT_WDH),
          "declined, done cause left pending");
    CHECK(Stop() == RDCU_TRUE, "stop proven");
    Finish();
    Destroy();
    NoViolation();

    Fresh("0109 OHCI fully inaccessible window");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started on the line");
    R.Dead = 1;
    accesses = R.Reads;
    writes = R.Writes;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && !Hc->Removed &&
          Hc->Irq.Armed && R.Reads == accesses + 1 && R.Writes == writes,
          "inaccessible OFF skips the register write and keeps the mask owed");
    CHECK(Stop() == RDCU_FALSE && Hc->DmaKept && !Hc->Removed &&
          R.Reads > accesses + 1, "the independently unreadable halt keeps DMA");
    accesses = R.Reads;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && Hc->Irq.Armed && R.Reads == accesses + 1,
          "inaccessible stopped source still owes mask proof");
    Finish();
    Destroy();
    NoViolation();
}


/* Test driver in work context, with explicit interrupt and deferred calls. */
static void TestIrqOwedMask(void)
{
    int stopOnly;
    unsigned sync;

    for (stopOnly = 0; stopOnly < 2; stopOnly++) {
        Fresh(stopOnly ? "0109 OHCI poll failure then stop alone" : "0109 OHCI poll failure then NONE");
        Start.IrqMode = RDCU_IRQ_LINE;
        CHECK(DoStart() == RDCU_OK, "started on the line");
        R.Status |= INT_UE;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE, "UE delivered");
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        CHECK(Hc->Failed && (R.Enable & INT_UE) && Hc->Irq.Armed, "poll failed with cause enables still set");
        FhSetContext(FH_CTX_WORK);
        if (!stopOnly) {
            CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && R.Enable == 0 &&
                  R.IrqReadback == 1 && !Hc->Irq.Armed, "NONE verified the failed controller's mask");
        }
        CHECK(Stop() == RDCU_TRUE && R.Enable == 0 && R.IrqReadback == (stopOnly ? 1 : 2) &&
              !Hc->Irq.Armed, "stop verified the failed controller's mask");
        Finish();
        Destroy();
        NoViolation();
    }

    Fresh("0109 OHCI INTENABLE mask read-back mismatch");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started on the line");
    R.IrqMaskStuck = 1;
    R.Status |= INT_UE;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          (R.Enable & INT_UE) && R.IrqReadback == 1 && Hc->Irq.Armed && OHCP(Hc)->IrqCauses,
          "mismatch observed in exclusion and the handler still serves the source");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(R.Status & INT_UE), "unmasked UE was acknowledged");
    FhSetContext(FH_CTX_WORK);
    R.IrqMaskStuck = 0;
    R.Status |= INT_UE;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed && !OHCP(Hc)->IrqCauses,
          "retry proved mask");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && (R.Status & INT_UE), "only proof makes the handler decline");
    CHECK(Stop() == RDCU_TRUE, "halt proven");
    Finish();
    Destroy();
    NoViolation();

    Fresh("0109 OHCI start retries an unreadable unwind");
    Start.IrqMode = RDCU_IRQ_LINE;
    R.IrqStatusMiss = 2;
    CHECK(DoStart() == RDCU_E_IO && R.IrqStatusMiss == 0 && R.IrqReadback == 1 &&
          !Hc->Irq.Armed && !Hc->DmaKept, "failed ON and first OFF precede a verified direct-stop mask");
    sync = Host.IrqSyncCalls;
    Host.StopStep = 4;
    Finish();
    Destroy();
    CHECK(Host.IrqSyncCalls == sync, "failed-start disconnect and release need no further IRQ sync");
    NoViolation();
}

/* Work, interrupt and deferred contexts on a shared line. */
static void TestIrqPartialMask(void)
{
    int mie;
    ULONG keep;

    for (mie = 0; mie < 2; mie++) {
        Fresh(mie ? "0109 OHCI cause enable cleared" : "0109 OHCI MIE cleared");
        Start.IrqMode = RDCU_IRQ_LINE;
        CHECK(DoStart() == RDCU_OK, "started on the line");
        keep = mie ? INT_MIE | INT_UE : INT_WDH;
        R.IrqMaskKeep = keep;
        R.Status |= INT_WDH;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              R.Enable == keep && Hc->Irq.Armed && !Hc->Irq.Live,
              "partial read-back still owes a mask");
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && (R.Status & INT_WDH) &&
              R.Enable == keep, "shared interrupt with only disabled WDH pending is declined");
        if (mie) {
            FhSetContext(FH_CTX_DEFERRED);
            RdcuCtlDeferred(Ctl);
            CHECK(!(R.Status & INT_WDH) && R.Enable == keep,
                  "DoneWalk drains WDH without reopening it during an owed mask");
        }
        FhSetContext(FH_CTX_WORK);
        R.IrqMaskKeep = 0;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !R.Enable && !Hc->Irq.Armed,
              "retry verifies the complete mask");
        CHECK(Stop() == RDCU_TRUE, "halt proven");
        Finish();
        Destroy();
        NoViolation();
    }
}

/* Work context. The register window ends at release. */
static void TestIrqReleased(void)
{
    unsigned sync;
    int reads, writes;

    Fresh("0109 OHCI NONE after release");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started on the line");
    R.IrqMaskStuck = 1;
    CHECK(Stop() == RDCU_TRUE && Hc->Irq.Armed, "halt proven with mask owed");
    Host.StopStep = 4;
    Finish();
    CHECK(OHCP(Hc) == NULL, "register run released");
    sync = Host.IrqSyncCalls;
    reads = R.Reads;
    writes = R.Writes;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_BUSY && Hc->Irq.Armed &&
          Host.IrqSyncCalls == sync && R.Reads == reads && R.Writes == writes,
          "released NONE preserves the mask debt without register access or synchronization");
    Destroy();
    NoViolation();
}

/* Interrupt context inside HsIrqSync, controller lock held. */
static RDCU_U32 WatchPendingLook(void *Context)
{
    return OhciIrqStep((USB_HC *)Context, USB_IRQ_PENDING);
}

/* Work and interrupt contexts. OwnershipChange is serviceable after a partial mask. */
static void TestIrqOwnershipChange(void)
{
    OS_IRQL irql;

    Fresh("0109 OHCI partial OwnershipChange mask");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started on the line");
    R.Enable |= INT_OC;
    R.Status |= INT_OC;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && (R.Status & INT_OC),
          "the normal live handler leaves OwnershipChange alone");
    FhSetContext(FH_CTX_WORK);
    irql = HsLock(Hc);
    CHECK(HsIrqSync(Hc, WatchPendingLook, Hc) == 0, "pending look ignores disabled OwnershipChange");
    HsUnlock(Hc, irql);
    R.IrqMaskKeep = INT_MIE | INT_OC;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          Hc->Irq.Armed && R.Enable == (INT_MIE | INT_OC), "partial OFF leaves OwnershipChange owed");
    irql = HsLock(Hc);
    CHECK(HsIrqSync(Hc, WatchPendingLook, Hc) == 1 && (R.Status & INT_OC),
          "pending look sees enabled OwnershipChange without acknowledging it");
    HsUnlock(Hc, irql);
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(R.Status & INT_OC),
          "the ISR acknowledges enabled OwnershipChange after partial OFF");
    FhSetContext(FH_CTX_WORK);
    R.IrqMaskKeep = INT_OC;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          Hc->Irq.Armed && R.Enable == INT_OC, "OwnershipChange alone still leaves the mask owed");
    R.Status |= INT_OC;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && (R.Status & INT_OC),
          "OwnershipChange with MIE off is declined");
    FhSetContext(FH_CTX_WORK);
    R.IrqMaskKeep = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed && !R.Enable,
          "retry verifies the complete mask");
    CHECK(Stop() == RDCU_TRUE, "halt proven");
    Finish();
    Destroy();
    NoViolation();
}

/* Work context, with the model's line connected before start. */
static void WatchStart(const char *Name)
{
    Fresh(Name);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK && Hc->Irq.Live, "started on the line");
}

/* Work context after the model's IRQ scenario. */
static void WatchFinish(void)
{
    CHECK(Stop() == RDCU_TRUE, "watch case stopped");
    Finish();
    Destroy();
    NoViolation();
}

/* Model injection in work or simulated interrupt context. */
static void WatchPending(void)
{
    R.Status |= INT_WDH;
}

/* Model injection in work or simulated interrupt context. */
static void WatchCause(void)
{
    R.Status |= INT_UE;
}

/* Work context, after a look or a deferred pass. */
static int WatchPendingSet(void)
{
    return (R.Status & INT_WDH) != 0;
}

/* Work context, after a delivery attempt. */
static int WatchMasked(void)
{
    return !R.Enable && !OHCP(Hc)->IrqCauses;
}

/* Work context, reads only the model's OFF trace. */
static unsigned WatchMaskWrites(void)
{
    return (unsigned)R.IrqMaskWrite;
}

#include "irq_watch_cases.h"

/* Work context, release after successful stop and close. */
static void TestReleaseProof(void)
{
    int mode;
    int dma;
    unsigned frees;
    struct _HUB *hub;

    for (mode = 0; mode < 3; mode++) {
        WatchStart(mode == 0 ? "0109 release with halt proof" :
                   mode == 1 ? "0109 release loses halt proof" :
                               "0109 release has a nonempty schedule");
        CHECK(Stop() == RDCU_TRUE && !Hc->DmaKept, "stop proved the halt");
        RdcuCtlClose(Ctl);
        hub = FhSpentHub(Hc);
        CHECK(hub != NULL, "detached hub queued for reaping");
        dma = FhDmaLive;
        frees = DmaFrees;
        if (mode == 1) {
            R.Control = CTL_HCFS_OPER;
        } else if (mode == 2) {
            OHCP(Hc)->Head[0].Next = &OHCP(Hc)->Head[1];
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
        Destroy();
        NoViolation();
    }
}

/* Work context, with the real deferred poll run at each model time. */
static void TestWatchPollTook(void)
{
    OHC *o;
    unsigned i;

    WatchStart("0109 watchdog OHCI aged done evidence alone");
    o = OHCP(Hc);
    WatchLook(0);
    for (i = 1; i <= 3; i++) {
        FhSetClock(i * 100 - 36);
        WatchPending();
        CoDeferred();
        CHECK(WatchPendingSet() && o->PollTook == i - 1,
              "first deferred look leaves enabled WDH pending");
        FhSetClock(i * 100);
        CoDeferred();
        CHECK(R.Status == 0 && o->PollTook == i && Hc->IrqClaims == 0,
              "aged deferred walk acknowledged WDH without an ISR claim");
        WatchLook(i * 100);
        CHECK(o->PollSeen == i, "pending look consumes only the aged poll evidence");
    }
    CHECK(Hc->Irq.Fallback == USB_IRQ_UNROUTED && WatchMasked() &&
          Host.DeliveryPolled == 1, "three PollTook-only looks switch OHCI to polling");
    WatchFinish();
}

/* Work, interrupt and deferred contexts on an implemented INTx gate. */
static void TestIntxCommand(void)
{
    Fresh("0109 OHCI Command contains OwnershipChange");
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    Host.Pci[5] = 4;
    CHECK(DoStart() == RDCU_OK && Host.Pci[5] == 0, "OHCI enables INTx at PCI_ON");
    R.IrqMaskStuck = 1;
    R.Enable = INT_MIE | INT_OC;
    R.Status = INT_OC;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          Host.Pci[5] == 4 && Hc->Irq.Armed, "OHCI NONE reports the owed source with bit 10 applied");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(R.Status & INT_OC),
          "Command proof keeps OHCI OwnershipChange claimable");
    R.IrqMaskStuck = 0;
    CHECK(Stop() == RDCU_TRUE, "OHCI stopped");
    Finish();
    CHECK(Host.Pci[5] == 4, "OHCI release restores the initial set bit");
    Destroy();
    NoViolation();
}


/* Work and interrupt contexts with the Command gate owned by the host. */
static void TestIntxHostOwned(void)
{
    Fresh("0109 OHCI host-owned Command");
    Start.IrqMode = RDCU_IRQ_LINE;
    Host.PciIntxReserved = RDCU_FALSE;
    Host.Pci[5] = 4;
    CHECK(DoStart() == RDCU_OK && Host.Pci[5] == 4 &&
          Host.PciCommandHighWrites == 0, "no-cap OHCI start leaves the host gate untouched");
    R.IrqMaskStuck = 1;
    R.Enable = INT_MIE | INT_OC;
    R.Status = INT_OC;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && Hc->Irq.Armed &&
          Host.PciCommandHighWrites == 0, "no-cap OHCI needs register proof for NONE");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE, "no-cap OHCI handler claims owed causes");
    R.IrqMaskStuck = 0;
    CHECK(Stop() == RDCU_TRUE, "no-cap OHCI stopped");
    Finish();
    CHECK(Host.Pci[5] == 4 && Host.PciCommandHighWrites == 0,
          "no-cap OHCI stop and release leave the host gate untouched");
    Destroy();
    NoViolation();
}

/* Work context after disconnect with a supplied firmware value. */
static void TestPolledBiosCommand(void)
{
    RDCU_BIOS_RECORD firmware;
    RDCU_U32 outcome;
    unsigned writes;
    int regs;

    Fresh("0109 OHCI supplied Command after a polled start");
    memset(&firmware, 0, sizeof(firmware));
    firmware.Size = sizeof(firmware);
    firmware.Version = RDCU_CONTRACT_VERSION;
    firmware.Id = Hc->Id;
    firmware.Owed = 1;
    firmware.CmdValid = 1;
    firmware.PciCmd = 0x0406;
    Start.Firmware = &firmware;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK && Stop() == RDCU_TRUE &&
          Hc->Bios.Owed && Hc->Bios.GivenCmd && Hc->IrqCommand.Initial &&
          !Hc->IrqCommand.StartedLine && !Hc->IrqCommand.Changed &&
          Host.PciCommandHighWrites == 0, "polled run imports the firmware bit without a Command high-byte write");
    Finish();
    CHECK(Host.PciCommandHighWrites == 0 && Host.Pci[5] == 0,
          "release alone leaves bit 10 clear");
    R.Control |= CTL_IR;
    writes = Host.PciCommandWrites;
    regs = R.Writes;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN &&
          Host.Pci[5] == 4 && Host.PciCommandWrites == writes + 1 &&
          FhPciCommandAt(&Host, writes, 5, 1, 4) && R.Writes == regs,
          "owed polled hand-back restores the supplied bit without touching OHCI registers");
    Destroy();
    NoViolation();
}

/* Work context after disconnect. Firmware may already own OHCI. */
static void TestIntxBiosRetry(void)
{
    RDCU_U32 outcome;
    unsigned writes;
    int offered, regs;

    for (offered = 0; offered <= 1; offered++) {
        Fresh(offered ? "0109 OHCI Command on offer retry" : "0109 OHCI Command after late routing");
        R.Smm = 1;
        R.Control = CTL_IR;
        Start.IrqMode = RDCU_IRQ_LINE;
        Start.Caps |= RDCU_CAP_INTX_OWNED;
        Start.PciCommand = 2;
        Host.PciIntxReserved = RDCU_FALSE;
        Host.Pci[5] = 1;
        CHECK(DoStart() == RDCU_OK && Stop() == RDCU_TRUE, "OHCI started and stopped");
        Finish();
        R.Smm = 0;
        if (offered) {
            Host.Pci[5] = 5;
            writes = Host.PciCommandWrites;
            CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_TIMEOUT &&
                  outcome == RDCU_BIOS_NO_ANSWER && Hc->Bios.Offered,
                  "OHCI leaves an unanswered request issued");
            CHECK(Host.PciCommandWrites == writes + 2 &&
                  FhPciCommandAt(&Host, writes, 4, 1, 2) &&
                  FhPciCommandAt(&Host, writes + 1, 5, 1, 1),
                  "OHCI hand-back writes the low byte before restoring bit 10");
            R.Smm = 1;
        } else {
            R.Control |= CTL_IR;
        }
        Host.Pci[5] = 5;
        regs = R.Writes;
        writes = Host.PciCommandWrites;
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN &&
              Host.PciCommandWrites == writes + 1 && FhPciCommandAt(&Host, writes, 5, 1, 1),
              "OHCI restores bit 10 on the early hand-back path");
        CHECK(R.Writes == regs + offered, "early OHCI hand-back only reissues an outstanding offer");
        Destroy();
        NoViolation();
    }
}

/* Work context. Setting a saved set bit is safe with a source mask owed. */
static void TestIntxBiosMask(void)
{
    RDCU_U32 outcome;
    unsigned writes;

    Fresh("0109 OHCI saved set bit with the source mask owed");
    R.Smm = 1;
    R.Control = CTL_IR;
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    Host.Pci[5] = 4;
    CHECK(DoStart() == RDCU_OK && Host.Pci[5] == 0, "OHCI opened INTx");
    R.IrqMaskStuck = 1;
    Host.PciIntxWriteFail = RDCU_E_IO;
    CHECK(Stop() == RDCU_TRUE && Hc->Irq.Armed && Host.Pci[5] == 0,
          "OHCI halted without Command or register mask proof");
    Finish();
    R.Control |= CTL_IR;
    Host.PciIntxWriteFail = RDCU_OK;
    writes = Host.PciCommandWrites;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN &&
          Host.Pci[5] == 4 && FhPciCommandAt(&Host, writes, 5, 1, 4),
          "OHCI restores the saved set bit while the source mask is owed");
    Destroy();
    NoViolation();
}

/* Work context. Match the pre-grant PCI Command trace with the host's gate set. */
static void TestLegacyCommandTrace(void)
{
    RDCU_U32 outcome;

    Fresh("0109 OHCI legacy Command write sequence");
    R.Smm = 1;
    R.Control = CTL_IR;
    Start.IrqMode = RDCU_IRQ_LINE;
    Host.PciIntxReserved = RDCU_FALSE;
    Start.PciCommand = 2;
    Host.Pci[4] = 0x46;
    Host.Pci[5] = 5;
    CHECK(DoStart() == RDCU_OK && Host.PciCommandWrites == 2 &&
          FhPciCommandAt(&Host, 0, 4, 2, 0x0542) &&
          FhPciCommandAt(&Host, 1, 4, 2, 0x0546),
          "OHCI legacy start writes the two original Command words");
    CHECK(Stop() == RDCU_TRUE && Host.PciCommandWrites == 2,
          "OHCI legacy stop leaves Command alone");
    Finish();
    CHECK(Host.PciCommandWrites == 2, "OHCI legacy release leaves Command alone");
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN &&
          Host.PciCommandWrites == 3 && FhPciCommandAt(&Host, 2, 4, 2, 0x0542),
          "OHCI legacy hand-back writes the original decode and BME word");
    Destroy();
    NoViolation();
}

/* Work context. The legacy bus-master entry reports an actual write failure. */
static void TestBusMasterWriteFailure(void)
{
    Fresh("0109 OHCI bus-master write failure");
    Host.PciWriteNext = RDCU_E_IO;
    OhciBusMaster(Hc, FALSE);
    CHECK(Host.Pci[4] == 6 && strstr(FhLogLast, "bus-master disable write failed"),
          "OHCI logs a failed Command write");
    Destroy();
    NoViolation();
}

/* Work, deferred and interrupt contexts with a residual fatal source. */
static void TestFatalPollRace(void)
{
    int inject;
    int logs;

    for (inject = 0; inject <= 1; inject++) {
        Fresh("0109 fatal acknowledgement ownership");
        Start.IrqMode = RDCU_IRQ_LINE;
        CHECK(DoStart() == RDCU_OK, "started on LINE");
        R.IrqMaskKeep = INT_MIE | INT_UE;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && !Hc->Irq.Live &&
              (R.Enable & (INT_MIE | INT_UE)) == (INT_MIE | INT_UE),
              "ISR can still claim UE with the source mask owed");
        R.Status |= INT_UE;
        UeAcks = 0;
        PollUeClaimed = RDCU_FALSE;
        PollUeInterrupt = inject;
        logs = FhLogLines;
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCtlDeferred(Ctl);
        RdcuCtlDeferred(Ctl);
        CHECK(!PollUeInterrupt && PollUeClaimed == (RDCU_BOOL)inject,
              "injected ISR claims fatal cause after the poll snapshot");
        CHECK(UeAcks == 1 && !(R.Status & INT_UE) && Hc->Failed &&
              FhLogLines == logs + 1 && strstr(FhLogLast, "controller failed"),
              "UE acknowledged once and controller failed once");
        R.IrqMaskKeep = 0;
        CHECK(Stop() == RDCU_TRUE, "OHCI halted");
        Finish();
        Destroy();
        NoViolation();
    }
}

int main(void)
{
    TestIntxCommand();
    TestIntxBiosRetry();
    TestPolledBiosCommand();
    TestFatalPollRace();
    TestIntxBiosMask();
    TestLegacyCommandTrace();
    TestBusMasterWriteFailure();
    TestIntxHostOwned();
    TestContractWatch();
    TestWatchPollTook();
    TestReleaseProof();
    TestIrqReleased();
    TestIrqOwnershipChange();
    TestIrqQuiesce();
    TestIrqOwedMask();
    TestIrqPartialMask();
    TestFirmwareRecord();
    /* the log's part: the identity, no notes (design record 0060, step 2a) */
    CHECK(RdcuCoreOhci.LogEntries == USB_LOGX_ENTRIES && RdcuCoreOhci.LogPart == OhciCtlLogPart &&
              RdcuCoreOhci.LogClear == UsbCtlLogClear,
          "the table names the part: identity, counters, ports, and the counting clear (record 0072)");
    TestCreate();
    TestStart();
    TestStepFail(RDCU_STEP_BEFORE_RESET);
    TestStepFail(RDCU_STEP_BEFORE_ENABLE);
    TestPending();
    TestStop(0);
    TestStop(1);
    TestStop(2);
    TestHalt();
    TestRetire();
    TestTwoStarts();
    TestGoneStart();
    TestBios();
    TestStubs();
    TestIso();
    TestCancelOne();
    if (Fails == 0) {
        printf("test_ohci_ct: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ohci_ct: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
