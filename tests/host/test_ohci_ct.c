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
#include <stdlib.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"
#include "qfake_ohci.h"

static QFAKE_OHCI QueueModel;
static RDCU_U32 QueueTailAtOrder;
static unsigned QueueOrders;
static int QueueReadyAtOrder;

static void QueueOrder(void)
{
    if (QueueModel.Ed != NULL) {
        volatile RDCU_U32 *td;

        QueueTailAtOrder = QueueModel.Ed[1];
        td = QueueModel.Map(QueueModel.Context, QueueTailAtOrder);
        QueueReadyAtOrder = td != NULL && td[2] != 0 && (td[0] >> 28) >= 0xE;
        QueueOrders++;
    }
    HsOrder();
}

static int MeasureStartDma;
static void *MeasureDmaAlloc(USB_HC *hc, ULONG size, ULONG *phys)
{
    void *block = HsDmaAlloc(hc, size, phys);

    if (block != NULL && MeasureStartDma)
        FhRecordStartWork(size, 0);
    return block;
}
#define HsDmaAlloc(hc, size, phys) MeasureDmaAlloc((hc), (size), (phys))

static ULONG IsoOpenBytes;
static void *MeasureOhciAlloc(RDCU_SIZE size)
{
    IsoOpenBytes = (ULONG)size;
    return RdcuSvcMemAlloc(size);
}
#define RdcuSvcMemAlloc(size) MeasureOhciAlloc(size)

static unsigned DmaFrees;
static int ReleaseFreeKeptDone; /* kept end notices at the first private DMA free */
static void CountDmaFree(USB_HC *Hc, void *Ptr, ULONG Size);
#define HsDmaFree(hc, p, size) CountDmaFree((hc), (p), (size))
static void (*BeforeWakeDevices)(void);
static void WakeDevices(USB_HC *Hc);

#define UsbCtlWakeDevices WakeDevices
#define HsOrder QueueOrder
#include "../../src/ohci/hcohci.c"
#undef HsOrder
#undef UsbCtlWakeDevices
#undef HsDmaAlloc
#undef RdcuSvcMemAlloc

/* Run the competing halt before the shared layer clears the sleep marks. */
static void WakeDevices(USB_HC *Hc)
{
    if (BeforeWakeDevices != NULL) {
        BeforeWakeDevices();
    }
    UsbCtlWakeDevices(Hc);
}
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
    int     HcrBusyReads, HcrStuck, StartTrace;
    RDCU_U32 OwnershipDelayUs, OwnershipStarted, OwnershipElapsed;
    int     OwnershipPending, OwnershipSleeps;
    ULONG   RegCostUs;
    ULONG   PowerDescriptor;
    int     HcrStep;            /* the host's steps seen when the reset was written */
    int     OperStep;           /* when USBOPERATIONAL was written */
    int     RhStep;             /* at the first read of HcRhDescriptorA */
    ULONG   RhEnable;           /* the enables then */
    int     RhSeen;
    int     IrqMaskWrite, HaltWrite;
    int     IrqStatusMiss, IrqEnableMiss, IrqMaskStuck, IrqReadback;
    int     PowerTest, MaskWritten, MaskProven, MaskAfterMarks;
    int     SelectiveResume, UnplugAtPortResume, PortResumeWrites;
    int     FreezeFit, DoneHandoffs, EarlySuspendWithDone;
    UCHAR  *DoneIsoOwner;
    ULONG   PortResumeAt, PortResumeDone, ActiveInterval, DoneAt, DoneHandoffAt;
    ULONG   ResumeStarted, ResumeEnded, GlobalResumeMs, FirstScheduleMs;
    ULONG   CurrentAtRestart;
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
    ULONG now;

    if (R.StartTrace) {
        FhAdvanceUs(R.RegCostUs);
        return;
    }
    now = RdcuSvcClockMs();
    if (!R.FrameFreeze && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_OPER) {
        ULONG interval = R.Reg[OR_FMINTERVAL / 4];

        R.Reg[OR_FMNUMBER / 4] = (R.Reg[OR_FMNUMBER / 4] + now - R.FrameAt) & 0xFFFF;
        if (now != R.FrameAt && !R.FreezeFit &&
            ((interval ^ R.Reg[OR_FMREMAINING / 4]) & FMI_FIT)) {
            R.ActiveInterval = interval;
            R.Reg[OR_FMREMAINING / 4] = interval & FMI_FIT;
        }
        if (R.DoneAt && now >= R.DoneAt && !(R.Status & INT_WDH) &&
            R.Reg[OR_DONEHEAD / 4] != 0) {
            OHC *o = OHCP(CTL_HC(Ctl));

            o->Hcca[33] = R.Reg[OR_DONEHEAD / 4];
            R.Reg[OR_DONEHEAD / 4] = 0;
            R.Status |= INT_WDH;
            R.DoneHandoffs++;
            R.DoneHandoffAt = now;
        }
    }
    if (R.PortResumeAt && now >= R.PortResumeAt) {
        ULONG *sc = &R.Reg[OR_RHPORT(1) / 4];

        *sc = (*sc & ~RH_PSS) | RH_PSSC;
        if (R.UnplugAtPortResume) {
            *sc = (*sc & ~(RH_CCS | RH_PES)) | RH_CSC;
        }
        R.PortResumeDone = R.PortResumeAt;
        R.PortResumeAt = 0;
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
        if (R.OwnershipPending && FhWallUs() - R.OwnershipStarted >= R.OwnershipDelayUs) {
            R.Control &= ~CTL_IR;
            R.OwnershipPending = 0;
            R.OwnershipElapsed = FhWallUs() - R.OwnershipStarted;
            R.OwnershipSleeps = Host.Sleeps - R.OwnershipSleeps;
        }
        if (R.OnControlRead != NULL) {
            void (*f)(void) = R.OnControlRead;
            R.OnControlRead = NULL;
            f();
        }
        return R.Control;
    case OR_CMDSTATUS:
        if (R.HcrStep && (R.HcrStuck || R.HcrBusyReads > 0)) {
            R.HcrBusyReads--;
            return CS_HCR;
        }
        return 0;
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
        if (R.PowerTest && R.MaskWritten && R.Enable == 0 && FhIrqSyncDepth && FhCtlHeld()) {
            R.MaskWritten = 0;
            if (CTL_HC(Ctl)->Sleeping) {
                R.MaskAfterMarks++;
            } else {
                R.MaskProven++;
            }
        }
        R.IrqReadback += FhIrqSyncDepth && FhCtlHeld();
        return FhIrqSyncDepth && R.IrqEnableMiss ? 0xFFFFFFFFUL : R.Enable;
    case OR_INTDISABLE:
        return R.Enable;
    case OR_RHDESCA:
        if (!R.RhSeen) {
            R.RhSeen = 1;
            R.RhStep = Host.StepCount;
            R.RhEnable = R.Enable;
        }
        return R.PowerDescriptor;
    case 0x54:
    case 0x58:
        return R.Reg[off / 4] | RH_PPS;    /* powered */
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
    if (off == OR_CMDSTATUS && QueueModel.Ed != NULL)
        QfakeOhciCommand(&QueueModel, value);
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
        if ((value & CTL_HCFS_MASK) == CTL_HCFS_SUSP &&
            (R.Reg[OR_DONEHEAD / 4] || (R.Status & INT_WDH) ||
             (R.DoneIsoOwner != NULL && *R.DoneIsoOwner))) {
            R.EarlySuspendWithDone++;
        }
        if (R.PowerTest && (value & CTL_HCFS_MASK) == CTL_HCFS_RESUME) {
            R.ResumeStarted = RdcuSvcClockMs();
            if (!R.SelectiveResume) {
                R.Reg[OR_RHPORT(1) / 4] &= ~RH_PSS;
                R.Reg[OR_RHPORT(1) / 4] |= RH_PSSC;
            }
        }
        if (R.PowerTest && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESUME &&
            (value & CTL_HCFS_MASK) == CTL_HCFS_OPER) {
            R.ResumeEnded = RdcuSvcClockMs();
            R.GlobalResumeMs = R.ResumeEnded - R.ResumeStarted;
        }
        if (R.PowerTest && R.ResumeEnded && (value & CTL_LISTS) && !R.FirstScheduleMs) {
            R.FirstScheduleMs = RdcuSvcClockMs();
            R.CurrentAtRestart = R.Reg[OR_CTRLCUR / 4] | R.Reg[OR_BULKCUR / 4];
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
        if ((value & CS_OCR) && R.OwnershipDelayUs) {
            R.OwnershipPending = 1;
            R.OwnershipStarted = FhWallUs();
            R.OwnershipSleeps = Host.Sleeps;
        } else if ((value & CS_OCR) && R.Smm) {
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
        if (R.PowerTest) R.MaskWritten = 1;
        if (value == 0xC000007F && FhIrqSyncDepth && FhCtlHeld()) {
            R.IrqMaskWrite = R.Writes;
            if (R.IrqMaskStuck) {
                return;
            }
            value &= ~R.IrqMaskKeep;
        }
        R.Enable &= ~value;
        break;
    case OR_RHPORT(1):
    case OR_RHPORT(2):
        if (R.PowerTest) {
            ULONG *sc = &R.Reg[off / 4];

            *sc &= ~(value & RH_CHANGES);
            if (value & RH_PSS) *sc |= RH_PSS;
            if (value & RH_POCI) {
                R.PortResumeWrites++;
                R.PortResumeAt = RdcuSvcClockMs() + 24;
            }
        }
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
    Settings[RDCU_SET_XHCI_EXTENDED_TBC].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT;
    Settings[RDCU_SET_ISO_QUEUE_MS].Value = RDCU_SET_ISO_QUEUE_MS_DEFAULT;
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
    R.PowerDescriptor = 0x00000202UL;     /* two ports, no power switching */
    FhHostInit(&Host);
    Host.PciIntxReserved = RDCU_TRUE;
    Host.WaitHook = Hook;
    Host.Pci[4] = 0x06;                     /* memory decoding, bus mastering */
    FhRegRead = ModelRead;
    FhRegWrite = ModelWrite;
    FhStallHook = NULL;
    FhXchgHook = NULL;
    Run = 0;
    MeasureStartDma = 0;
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

#define CO_MAX (OHCI_QUEUE_TDS + 2)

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

static int CoSubmitWithZlp(int I, USB_PIPE *P, ULONG length, UCHAR zlp)
{
    memset(&CoReq[I], 0, sizeof(CoReq[I]));
    CoReq[I].Pipe = (RDCU_PIPE *)(void *)P;
    CoReq[I].Buffer = CoBuf[I];
    CoReq[I].Length = length;
    CoReq[I].Direction = P->DirIn ? RDCU_DIR_IN : RDCU_DIR_OUT;
    CoDone[I] = 0;
    CoStatus[I] = 0;
    CoOrder[I] = 0;
    memset(&Cox[I], 0, sizeof(Cox[I]));
    Cox[I].Pipe = P;
    Cox[I].Buf = CoBuf[I];
    Cox[I].Phys = 0x00120000UL + (ULONG)I * 0x1000UL;
    Cox[I].Length = length;
    Cox[I].DirIn = P->DirIn;
    Cox[I].ZeroPacket = zlp;
    Cox[I].Complete = CoComplete;
    Cox[I].Req = &CoReq[I];
    return UsbSubmit(&Cox[I]);
}

static int CoSubmitSized(int I, USB_PIPE *P, ULONG length)
{
    return CoSubmitWithZlp(I, P, length, 0);
}

static int CoSubmit(int I, USB_PIPE *P)
{
    return CoSubmitSized(I, P, 64);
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
    k = qb->Chain[0];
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
    CHECK(Hc->IsoMaxPackets == 63, "the controller default is 63 packets");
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
    CHECK(qb->Used == 1 && (qb->Td[qb->Chain[0]][0] >> 28) == 0xF, "its TD the controller's");
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE, "marked");
    CHECK(pb.Gate == 1 && Hc->AskHead == &pb && Host.Wakes == wakes + 1 && Host.Kicks == kicks,
          "the gate closed, the hardware part owed to the work entry, a deferred run asked, not made");
    CHECK(qb->Used == 1 && (qb->Td[qb->Chain[0]][0] >> 28) == 0xF, "the core not asked yet: its TD still active");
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
          pb.HeldHead == NULL && pb.Tail != NULL && pb.Tail->Req == &CoReq[2],
          "the gate open and both held transfers given in order");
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

USB_XFER *FhArmHub(USB_DEV *Dev, struct _HUB **Hub);
int FhHubNeedsPoll(const struct _HUB *Hub);

/* Interrupt entry immediately before the synchronized sleep snapshot. */
static void PowerClaimWdh(RDCU_HOST *host)
{
    (void)host;
    FhBeforeIrqSync = NULL;
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(R.Enable & INT_WDH) && (R.Status & INT_WDH),
          "ISR masks WDH just before the snapshot without polling it");
}

static USB_XFER PowerFromCallback;
static UCHAR PowerData[64];
static int PowerCallbacks;
static LONG PowerCallbackStatus;

/* Deferred completion during the final suspend wait. */
static void PowerSubmitFromDone(USB_XFER *x)
{
    int accesses = R.Reads + R.Writes;

    PowerCallbacks++;
    PowerCallbackStatus = x->Status;
    CHECK(Hc->Sleeping && UsbSubmit(&PowerFromCallback) == USB_OK &&
          PowerFromCallback.Gated && R.Reads + R.Writes == accesses,
          "completion callback submit stays in software during sleep");
}

static void PowerIsoRequest(USB_XFER *x, USB_PIPE *p, USB_ISO_PACKET *packet)
{
    memset(x, 0, sizeof(*x));
    x->Pipe = p;
    x->Phys = 0x180000;
    x->Iso = packet;
    x->IsoCount = 1;
    x->IsoPolicy = USB_ISO_ASAP;
    packet->Offset = 0;
    packet->Length = 64;
}

/* The controller retires the first ITDs of a request late: DataOverrun in
   the ITD, its packet status words as queued (OHCI 1.0a, section
   4.3.2.3.5.3), onto HcDoneHead. */
static void IsoRetireLate(OISO *iso, USB_XFER *x)
{
    ULONG k;

    for (k = 0; k < x->Hc[3]; k++) {
        ULONG *t = OISO_TD(iso)[(x->Hc[1] + k) % iso->Tds];

        t[0] = (t[0] & 0x0FFFFFFFUL) | (8UL << 28);
        iso->Q.Ed[2] = t[2];
        t[2] = R.Reg[OR_DONEHEAD / 4];
        R.Reg[OR_DONEHEAD / 4] = OISO_PHYS(iso)[(x->Hc[1] + k) % iso->Tds];
    }
}

/* The controller hands its done queue over; a poll walks it. */
static void IsoHandOver(void)
{
    OHCP(Hc)->Hcca[33] = R.Reg[OR_DONEHEAD / 4];
    R.Reg[OR_DONEHEAD / 4] = 0;
    R.Status |= INT_WDH;
    CoDeferred();
}

static OISO *CancelIso;

/* Deferred level during the cancel's wait. The controller was inside the
   first request when SKIP was set and still retires it. */
static void CancelRetirePoll(RDCU_HOST *host, void *context)
{
    host->WaitHook = NULL;
    CHECK((CancelIso->Q.Ed[0] & ED_SKIP) != 0, "the cancel skips the ED");
    IsoRetireLate(CancelIso, (USB_XFER *)context);
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    CHECK((CancelIso->Q.Ed[0] & ED_SKIP) != 0, "a poll in the wait leaves the skip set");
}

/* Work context. An ED the controller does not serve, with two requests of
   two ITDs on it, until how: 0 the controller serves it late, 1 a cancel,
   2 a cancel in whose wait the first request retires, 3 a close. */
static void TestIsoUnserved(int how)
{
    static const UCHAR epIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    static USB_XFER requests[OISO_DEFAULT_PACKETS + 1];
    static USB_ISO_PACKET packets[OISO_DEFAULT_PACKETS + 1];
    USB_ISO_PACKET multi[2][9];
    USB_XFER x[2];
    USB_PIPE pipe;
    USB_DEV *dev;
    OISO *iso;
    ULONG saved[8], head;
    ULONG i;
    int j;

    Fresh(how == 0 ? "OHCI unserved isochronous ED, served late" :
          how == 1 ? "OHCI unserved isochronous ED, cancelled" :
          how == 2 ? "OHCI unserved isochronous ED, retired in the cancel's wait" :
          "OHCI unserved isochronous ED, closed");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    CHECK(UsbOpenPipe(dev, &pipe, epIso) == USB_OK, "opened isochronous pipe");
    iso = (OISO *)pipe.HcPriv;
    R.FrameFreeze = 1;
    R.Reg[OR_FMNUMBER / 4] = 100;
    for (i = 0; i < 2; i++) {
        PowerIsoRequest(&x[i], &pipe, multi[i]);
        x[i].IsoCount = 9;
        for (j = 1; j < 9; j++) {
            multi[i][j].Offset = j * 64;
            multi[i][j].Length = 64;
        }
        CHECK(UsbSubmit(&x[i]) == USB_OK && x[i].Hc[3] == 2, "a request of two ITDs on the ED");
    }
    head = iso->Q.Ed[2];
    for (i = 0; i < 3; i++) {
        R.Reg[OR_FMNUMBER / 4] = 0xFFFFFFFFUL;
        for (j = 0; j < 40; j++) {
            CoDeferred();
        }
        R.Reg[OR_FMNUMBER / 4] = x[1].IsoFrame + (i == 0 ? 8 : i == 1 ? 18 : 1000);
        CoDeferred();
        R.Reg[OR_FMNUMBER / 4] += 2;
        CoDeferred();
    }
    CHECK(x[0].Busy && x[1].Busy && iso->Q.Ed[2] == head && !(iso->Q.Ed[0] & ED_SKIP),
          "no poll touches the ED or ends its requests");
    CHECK(OISO_OWN(iso)[0] && OISO_OWN(iso)[1] && OISO_OWN(iso)[2] && OISO_OWN(iso)[3], "the ITDs stay the controller's");
    for (i = 0; i < iso->Tds - 5UL; i++) {
        PowerIsoRequest(&requests[i], &pipe, &packets[i]);
        CHECK(UsbSubmit(&requests[i]) == USB_OK, "the rest of the ring is accepted");
    }
    PowerIsoRequest(&requests[iso->Tds - 1UL], &pipe, &packets[iso->Tds - 1UL]);
    memcpy(saved, OISO_TD(iso)[iso->Tds - 1UL], sizeof(saved));
    CHECK(UsbSubmit(&requests[iso->Tds - 1UL]) == USB_ERR_BUSY && iso->Head == iso->Tds - 1UL &&
          memcmp(saved, OISO_TD(iso)[iso->Tds - 1UL], sizeof(saved)) == 0, "a full ring answers busy and writes nothing");
    CancelIso = iso;
    if (how == 0) {
        IsoRetireLate(iso, &x[0]);
        IsoRetireLate(iso, &x[1]);
        CoDeferred();
        CHECK(!x[0].Busy && !x[1].Busy && x[0].Actual == 0 && multi[0][0].Status == USB_ERR_IO &&
              multi[1][8].Status == USB_ERR_IO && requests[0].Busy,
              "the requests retired late end with failed packets, the next ones stay");
        CHECK(OISO_OWN(iso)[0] && OISO_OWN(iso)[3], "the done queue still holds their slots");
        IsoHandOver();
        CHECK(!OISO_OWN(iso)[0] && !OISO_OWN(iso)[1] && !OISO_OWN(iso)[2] && !OISO_OWN(iso)[3] && OISO_OWN(iso)[4],
              "the hand-over returns them and no other");
        CHECK(UsbSubmit(&requests[iso->Tds - 1UL]) == USB_OK && UsbSubmit(&x[0]) == USB_OK && x[0].Hc[1] == 0,
              "the ring goes on");
        UsbCancelPipe(&pipe);
    } else if (how < 3) {
        if (how == 2) {
            Host.WaitHook = CancelRetirePoll;
            Host.WaitHookContext = &x[0];
        }
        UsbCancelPipe(&pipe);
        CHECK((how != 2 || Host.WaitHook == NULL) && pipe.Cur == NULL && !x[0].Busy && !x[1].Busy &&
              !requests[iso->Tds - 6UL].Busy && iso->Used == 0, "the cancel ends every request");
        CHECK(!(iso->Q.Ed[0] & ED_SKIP), "the ED is served again");
        CHECK((OISO_OWN(iso)[0] != 0) == (how == 2) && (OISO_OWN(iso)[1] != 0) == (how == 2) && !OISO_OWN(iso)[2],
              "only an ITD the controller retired stays owned");
        CHECK(x[1].Status == USB_ERR_ABORTED && requests[0].Status == USB_ERR_ABORTED &&
              requests[iso->Tds - 6UL].Status == USB_ERR_ABORTED, "the requests taken back end as cancelled");
        if (how == 1) {
            CHECK(x[0].Status == USB_ERR_ABORTED, "the first one too");
        } else {
            CHECK(x[0].Status == USB_OK && x[0].Actual == 0 && multi[0][8].Status == USB_ERR_IO,
                  "the one retired in the wait ends with its own status");
            IsoHandOver();
            CHECK(!OISO_OWN(iso)[0] && !OISO_OWN(iso)[1], "the hand-over returns it");
        }
        for (i = 0; i < iso->Tds - 1UL; i++) {
            PowerIsoRequest(&requests[i], &pipe, &packets[i]);
            CHECK(UsbSubmit(&requests[i]) == USB_OK, "the ring fills again after cancel");
        }
        UsbCancelPipe(&pipe);
    } else {
        UsbCancelPipe(&pipe);
        UsbClosePipe(&pipe);
        CHECK(!x[0].Busy && !x[1].Busy && OHCP(Hc)->IsoZombie == NULL, "the close frees a ring with nothing retired");
        CHECK(UsbOpenPipe(dev, &pipe, epIso) == USB_OK && UsbSubmit(&x[0]) == USB_OK && x[0].Hc[1] == 0,
              "the pipe opens again and runs");
        iso = (OISO *)pipe.HcPriv;
        IsoRetireLate(iso, &x[0]);
        UsbCancelPipe(&pipe);
        UsbClosePipe(&pipe);
        CHECK(OHCP(Hc)->IsoZombie == iso, "a ring on the done queue is kept at its close");
        IsoHandOver();
        CHECK(UsbOpenPipe(dev, &pipe, epIso) == USB_OK, "opened once more");
        UsbClosePipe(&pipe);
        CHECK(OHCP(Hc)->IsoZombie == NULL, "the next isochronous close frees it");
        CHECK(UsbOpenPipe(dev, &pipe, epIso) == USB_OK, "opened for the end");
    }
    CoDeferred();
    UsbClosePipe(&pipe);
    R.Reg[OR_DONEHEAD / 4] = 0;
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

/* Work context. The first slot of a request free and its second owned. */
static void TestIsoSecondSlot(void)
{
    static const UCHAR epIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    static USB_XFER requests[OISO_DEFAULT_PACKETS + 1];
    static USB_ISO_PACKET packets[OISO_DEFAULT_PACKETS + 1];
    USB_ISO_PACKET multi[9];
    USB_XFER x;
    USB_PIPE pipe;
    USB_DEV *dev;
    OISO *iso;
    ULONG saved[8];
    ULONG i;
    int j;

    Fresh("OHCI ring with the second slot owned");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    CHECK(UsbOpenPipe(dev, &pipe, epIso) == USB_OK, "opened isochronous pipe");
    iso = (OISO *)pipe.HcPriv;
    R.FrameFreeze = 1;
    R.Reg[OR_FMNUMBER / 4] = 100;
    PowerIsoRequest(&x, &pipe, multi);
    x.IsoCount = 9;
    for (j = 1; j < 9; j++) {
        multi[j].Offset = j * 64;
        multi[j].Length = 64;
    }
    for (i = 0; i < iso->Tds - 1UL; i++) {
        PowerIsoRequest(&requests[i], &pipe, &packets[i]);
        CHECK(UsbSubmit(&requests[i]) == USB_OK, "filling the ring");
    }
    for (i = 0; i < 3; i++) {
        OISO_TD(iso)[i][0] &= ~ITD_CC_NOTACC;
        OISO_TD(iso)[i][4] = 64;
    }
    iso->Q.Ed[2] = OISO_PHYS(iso)[3];
    OISO_TD(iso)[0][2] = 0;
    OHCP(Hc)->Hcca[33] = OISO_PHYS(iso)[0];
    R.Status |= INT_WDH;
    OISO_TD(iso)[1][2] = 0;
    OISO_TD(iso)[2][2] = OISO_PHYS(iso)[1];
    R.Reg[OR_DONEHEAD / 4] = OISO_PHYS(iso)[2];
    R.Reg[OR_FMNUMBER / 4] = requests[2].IsoFrame + 1;
    CoDeferred();
    CHECK(!OISO_OWN(iso)[0] && OISO_OWN(iso)[1] && OISO_OWN(iso)[2], "only the first slot is back");
    PowerIsoRequest(&requests[iso->Tds - 1UL], &pipe, &packets[iso->Tds - 1UL]);
    CHECK(UsbSubmit(&requests[iso->Tds - 1UL]) == USB_OK && iso->Head == 0, "the ring wraps");
    memcpy(saved, OISO_TD(iso)[0], sizeof(saved));
    CHECK(UsbSubmit(&x) == USB_ERR_BUSY && !OISO_OWN(iso)[0] && iso->Head == 0 &&
          memcmp(saved, OISO_TD(iso)[0], sizeof(saved)) == 0,
          "an owned second slot refuses the request before the free first one is written");
    IsoHandOver();
    UsbCancelPipe(&pipe);
    CoDeferred();
    UsbClosePipe(&pipe);
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

/* Work context with the frame clock held at the test's observations. */
static void TestIsoRing(int takeBack)
{
    static const UCHAR epIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    static USB_XFER requests[OISO_DEFAULT_PACKETS + 2];
    static USB_ISO_PACKET packets[OISO_DEFAULT_PACKETS + 2];
    USB_ISO_PACKET multi[9];
    USB_XFER rejected;
    USB_PIPE pipe;
    USB_DEV *dev;
    OISO *iso;
    ULONG saved[8];
    ULONG i;
    int j;

    Fresh(takeBack ? "OHCI cancel returns unretired ITDs" :
          "OHCI ring capacity and delayed done handoff");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    if (UsbOpenPipe(dev, &pipe, epIso) != USB_OK) {
        CHECK(0, "opened isochronous pipe");
        (void)Stop();
        Finish();
        Destroy();
        return;
    }
    iso = (OISO *)pipe.HcPriv;
    CHECK(IsoOpenBytes == sizeof(OED) + 64 * (sizeof(ULONG *) +
          sizeof(ULONG) + 3 * sizeof(UCHAR)) + 3 * sizeof(ULONG) +
          2 * sizeof(void *), "default pipe uses the fixed 64-ITD allocation size");
    R.FrameFreeze = 1;
    R.Reg[OR_FMNUMBER / 4] = 100;
    PowerIsoRequest(&rejected, &pipe, multi);
    rejected.IsoCount = sizeof(multi) / sizeof(multi[0]);
    for (j = 1; j < (int)rejected.IsoCount; j++) {
        multi[j].Offset = j * 64;
        multi[j].Length = 64;
    }
    if (takeBack) {
        CHECK(UsbSubmit(&rejected) == USB_OK && OISO_OWN(iso)[0] && OISO_OWN(iso)[1], "two ITDs on the ED");
        UsbCancelPipe(&pipe);
        CoDeferred();
        CHECK(!rejected.Busy && !iso->Used && !OISO_OWN(iso)[0] && !OISO_OWN(iso)[1],
              "taking back the ITDs returns their ownership");
        CHECK(!(iso->Q.Ed[0] & ED_SKIP), "the ED is served again");
    }
    for (i = 0; i < iso->Tds - 1UL; i++) {
        if (i == iso->Tds - 2UL && !takeBack) {
            memcpy(saved, OISO_TD(iso)[i], sizeof(saved));
            CHECK(UsbSubmit(&rejected) == USB_ERR_BUSY && iso->Used == (ULONG)i && iso->Head == (ULONG)i &&
                  !OISO_OWN(iso)[i], "a two-ITD refusal leaves neither slot owned");
            CHECK(memcmp(saved, OISO_TD(iso)[i], sizeof(saved)) == 0,
                  "a two-ITD refusal leaves the available descriptor intact");
        }
        PowerIsoRequest(&requests[i], &pipe, &packets[i]);
        CHECK(UsbSubmit(&requests[i]) == USB_OK && requests[i].Hc[3] == 1,
              "one-packet request accepted");
    }
    CHECK(iso->Used == 63 && iso->Tds == 64, "63 requests fill the default ring");
    {
        RDCU_ISO_INFO info;

        CHECK(RdcuPipeIsoInfo((RDCU_PIPE *)(void *)&pipe, &info) == RDCU_OK &&
              info.MaxPackets == 63, "the contract reports 63 packets for the default pipe");
    }
    PowerIsoRequest(&requests[63], &pipe, &packets[63]);
    CHECK(UsbSubmit(&requests[63]) == USB_ERR_BUSY && !requests[63].Busy,
          "the default ring refuses the 64th packet");
    if (!takeBack) {
        OHC *o = OHCP(Hc);
        ULONG head;

        /* Model the HC's LIFO done list before it writes the HCCA. */
        for (i = 0; i < 2; i++) {
            OISO_TD(iso)[i][0] &= ~ITD_CC_NOTACC;
            OISO_TD(iso)[i][4] = 64;
            iso->Q.Ed[2] = OISO_TD(iso)[i][2];
            OISO_TD(iso)[i][2] = R.Reg[OR_DONEHEAD / 4];
            R.Reg[OR_DONEHEAD / 4] = OISO_PHYS(iso)[i];
        }
        R.Reg[OR_FMNUMBER / 4] = requests[1].IsoFrame + 1;
        CoDeferred();
        CHECK(!requests[0].Busy && !requests[1].Busy && requests[0].Actual == 64 &&
              requests[1].Actual == 64 && iso->Used == iso->Tds - 3UL &&
              OISO_OWN(iso)[0] && OISO_OWN(iso)[1], "poll completes both requests before ownership returns");
        PowerIsoRequest(&requests[iso->Tds - 1UL], &pipe, &packets[iso->Tds - 1UL]);
        CHECK(UsbSubmit(&requests[iso->Tds - 1UL]) == USB_OK && requests[iso->Tds - 1UL].Hc[1] == iso->Tds - 1UL,
              "the last slot can be submitted before the handoff");
        PowerIsoRequest(&requests[iso->Tds], &pipe, &packets[iso->Tds]);
        packets[iso->Tds].Status = USB_ERR_ABORTED;
        packets[iso->Tds].Actual = 17;
        memcpy(saved, OISO_TD(iso)[0], sizeof(saved));
        CHECK(UsbSubmit(&requests[iso->Tds]) == USB_ERR_BUSY && iso->Head == 0 && OISO_OWN(iso)[0] &&
              iso->Q.Ed[1] == OISO_PHYS(iso)[0] && iso->Used == iso->Tds - 2UL,
              "the wrapped submission waits for slot zero");
        CHECK(memcmp(saved, OISO_TD(iso)[0], sizeof(saved)) == 0 &&
              packets[iso->Tds].Status == USB_ERR_ABORTED && packets[iso->Tds].Actual == 17,
              "refusal preserves the done link and packet results");
        head = R.Reg[OR_DONEHEAD / 4];
        R.Reg[OR_DONEHEAD / 4] = 0;
        o->Hcca[33] = head;
        R.Status |= INT_WDH;
        CoDeferred();
        CHECK(!OISO_OWN(iso)[0] && !OISO_OWN(iso)[1], "the done walk returns both ITDs");
        CHECK(!requests[iso->Tds].Busy && UsbSubmit(&requests[iso->Tds]) == USB_OK &&
              requests[iso->Tds].Hc[1] == 0 && OISO_OWN(iso)[0], "slot zero is accepted after the handoff");
    }
    UsbCancelPipe(&pipe);
    CoDeferred();
    UsbClosePipe(&pipe);
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

static void IsoQueueDone(RDCU_XFER *req)
{
    ULONG *calls = (ULONG *)req->Context;

    (*calls)++;
}

static void IsoQueueAlloc(void *context)
{
    *(int *)context = 1;
}

/* Work context with the frame clock held. Submit through the contract. */
static RDCU_STATUS IsoQueueSubmit(USB_PIPE *pipe, RDCU_XFER *req,
                                  RDCU_ISO_PACKET *packets, ULONG count,
                                  ULONG bytes, ULONG *calls)
{
    ULONG i;
    RDCU_STATUS status;

    memset(req, 0, sizeof(*req));
    memset(packets, 0, count * sizeof(*packets));
    for (i = 0; i < count; i++) {
        packets[i].Offset = i * 2 * bytes;
        packets[i].Length = bytes;
    }
    req->Pipe = (RDCU_PIPE *)(void *)pipe;
    req->DevAddr = 0x180000;
    req->Length = count * 2 * bytes;
    req->Direction = RDCU_DIR_IN;
    req->StartPolicy = RDCU_ISO_ASAP;
    req->Packets = packets;
    req->PacketCount = count;
    req->Complete = IsoQueueDone;
    req->Context = calls;
    FhSetContext(FH_CTX_DEFERRED);
    status = RdcuXferSubmit(req->Pipe, req);
    FhSetContext(FH_CTX_WORK);
    return status;
}

/* Work context, with the frame clock held until the model retires the ITDs. */
static void TestIsoQueue(ULONG queueMs)
{
    static const UCHAR epIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    enum { AudioTransfers = 20, AudioPackets = 16 };
    static USB_XFER audio[AudioTransfers];
    static USB_ISO_PACKET audioPackets[AudioTransfers][AudioPackets];
    static RDCU_ISO_PACKET packets[OISO_MAX_PACKETS];
    static RDCU_ISO_PACKET excess[OISO_MAX_PACKETS + 1];
    RDCU_XFER full, rejected;
    RDCU_DMA_NEED need;
    USB_XFER *active;
    ULONG calls = 0;
    USB_PIPE *pipe, slower;
    RDCU_ISO_INFO info, slowerInfo;
    static const UCHAR epSlower[7] = { 7, 5, 0x85, 1, 64, 0, 2 };
    ULONG load[USB_SCHED_FRAMES];
    void *padding[USB_PAGE_SIZE / TD_SIZE - OHCI_HEAD_EDS - USB_SCHED_NODES];
    ULONG paddingCount = 0;
    int mem, dma, beforeOpen;
    int rejectedAllocated = 0;
    unsigned frees;
    USB_DEV *dev;
    OISO *iso;
    ULONG saved[8], tail, next, total = 0;
    ULONG i, j;

    Fresh(queueMs == 320 ? "OHCI 320 ms queue reservation" : "OHCI clamped queue");
    Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_FOUND;
    Settings[RDCU_SET_ISO_QUEUE_MS].Value = queueMs;
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && need.Exact &&
          need.PerIntPipe == 5, "513 ITDs and the ED share five pages");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    mem = FhMemLive;
    memcpy(load, OHCP(Hc)->Load, sizeof(load));
    if (queueMs == 320) {
        ULONG phys;
        void *itd = HsDmaAlloc(Hc, TD_SIZE, &phys);

        CHECK(itd != NULL, "seeded the ITD pool to fail after some ITDs are allocated");
        if (itd != NULL) {
            HsDmaFree(Hc, itd, TD_SIZE);
            dma = FhDmaLive;
            frees = DmaFrees;
            FhDmaFailAt = 1;
            CHECK(UsbOpenPipe(dev, &slower, epIso) == USB_ERR_NOMEM && FhDmaFailAt == 0 &&
                  !slower.Opened && slower.HcPriv == NULL, "a partial ITD allocation fails the open");
            CHECK(FhMemLive == mem && FhDmaLive == dma && DmaFrees > frees + 1 &&
                  memcmp(load, OHCP(Hc)->Load, sizeof(load)) == 0,
                  "failed open returns the descriptors and leaves the schedule uncharged");
        }
    }
    if (queueMs != 320) {
        ULONG phys;

        /* Occupy the free blocks on the schedule's 32-byte page so the
           maximum ring starts with a fresh page in that class. */
        while (paddingCount < sizeof(padding) / sizeof(padding[0])) {
            void *block = HsDmaAlloc(Hc, TD_SIZE, &phys);
            CHECK(block != NULL, "fill the existing descriptor page");
            if (block == NULL) {
                break;
            }
            padding[paddingCount++] = block;
        }
    }
    beforeOpen = FhDmaLive;
    pipe = (USB_PIPE *)OsAlloc(sizeof(*pipe));
    if (pipe == NULL || UsbOpenPipe(dev, pipe, epIso) != USB_OK) {
        if (pipe != NULL) OsFree(pipe);
        CHECK(0, "opened isochronous pipe");
        goto stop;
    }
    pipe->Client = 1;
    iso = (OISO *)pipe->HcPriv;
    if (queueMs != 320) {
        CHECK(iso->Tds == 513 && (ULONG)(FhDmaLive - beforeOpen) == need.PerIntPipe,
              "the contract matches the pages allocated for 513 ITDs and their ED");
    }
    R.FrameFreeze = 1;
    R.Reg[OR_FMNUMBER / 4] = 100;
    CHECK(RdcuPipeIsoInfo((RDCU_PIPE *)(void *)pipe, &info) == RDCU_OK &&
          info.IntervalUframes == 8 && info.MaxPackets == (queueMs == 320 ? 328UL : 512UL),
          "the contract reports the granted queue for the 1 ms pipe");
    if (queueMs != 320) {
        goto fullRing;
    }
    CHECK(info.MaxPackets >= AudioTransfers * AudioPackets, "advertised capacity covers 320 audio packets");
    if (UsbOpenPipe(dev, &slower, epSlower) == USB_OK) {
        CHECK(RdcuPipeIsoInfo((RDCU_PIPE *)(void *)&slower, &slowerInfo) == RDCU_OK &&
              slowerInfo.IntervalUframes == 16 && slowerInfo.MaxPackets == 168 &&
              slowerInfo.MaxPackets != info.MaxPackets, "the 2 ms pipe gets a different grant");
        CHECK(RdcuPipeIsoInfo((RDCU_PIPE *)(void *)pipe, &info) == RDCU_OK &&
              info.MaxPackets == 328 && Hc->IsoMaxPackets == 63,
              "the two open pipes keep separate grants and the controller keeps its default");
        UsbClosePipe(&slower);
    } else {
        CHECK(0, "opened the 2 ms pipe");
    }
    for (i = 0; i < AudioTransfers; i++) {
        PowerIsoRequest(&audio[i], pipe, audioPackets[i]);
        audio[i].Phys += i * AudioPackets * 64;
        audio[i].IsoCount = AudioPackets;
        for (j = 1; j < AudioPackets; j++) {
            audioPackets[i][j].Offset = j * 64;
            audioPackets[i][j].Length = 64;
        }
        CHECK(UsbSubmit(&audio[i]) == USB_OK && audio[i].Busy && audio[i].Hc[3] == 2,
              "each 16-frame audio request queues in two ITDs");
        if (i != 0) {
            CHECK(audio[i].IsoFrame == audio[i - 1].IsoFrame + AudioPackets,
                  "the queued audio requests span consecutive frames");
        }
    }
    CHECK(iso->Used == 2 * AudioTransfers, "all 320 audio packets remain queued");
    UsbCancelPipe(pipe);
    goto close;

fullRing:
    if (IsoQueueSubmit(pipe, &full, packets, OISO_MAX_PACKETS, 64, &calls) != RDCU_OK) {
        CHECK(0, "contract accepts a single 512-packet transfer");
        goto close;
    }
    active = pipe->Cur;
    CHECK(active != NULL && active->Hc[3] == OISO_MAX_PACKETS &&
          iso->Used == OISO_MAX_PACKETS, "512 spaced packets fill the ring at one per ITD");
    if (active == NULL) {
        goto close;
    }
    tail = iso->Head;
    next = pipe->IsoNext;
    memcpy(saved, OISO_TD(iso)[tail], sizeof(saved));
    FhMemHook = IsoQueueAlloc;
    FhMemHookContext = &rejectedAllocated;
    CHECK(IsoQueueSubmit(pipe, &rejected, excess, OISO_MAX_PACKETS + 1, 32,
                         &calls) == RDCU_E_PARAM && !rejectedAllocated &&
          iso->Used == OISO_MAX_PACKETS &&
          iso->Head == tail && iso->Q.Ed[1] == OISO_PHYS(iso)[tail] && pipe->IsoNext == next &&
          !OISO_OWN(iso)[tail] && memcmp(saved, OISO_TD(iso)[tail], sizeof(saved)) == 0,
          "the contract rejects one 513-packet request before allocating or queuing it");
    FhMemHook = NULL;
    FhMemHookContext = NULL;

    IsoRetireLate(iso, active);
    for (i = 0; i < active->Hc[3]; i++) {
        ULONG *t = OISO_TD(iso)[(active->Hc[1] + i) % iso->Tds];
        ULONG cc = (i >= 256 && (i & 1)) ? CC_STALL : CC_NOERROR;
        ULONG actual = 1 + i % 64;

        t[0] = (t[0] & 0x0FFFFFFFUL) | (cc << 28);
        t[4] = (cc << 12) | actual;
        total += actual;
    }
    R.Reg[OR_FMNUMBER / 4] = active->IsoFrame + active->IsoCount;
    IsoHandOver();
    CHECK(calls == 1 && full.Status == RDCU_OK && full.Actual == total && !iso->Used,
          "the full transfer completes and releases its capacity");
    for (i = 0; i < OISO_MAX_PACKETS; i++) {
        CHECK(packets[i].Actual == 1 + i % 64 &&
              packets[i].Status == ((i >= 256 && (i & 1)) ? RDCU_E_STALL : RDCU_OK),
              "each result reaches its own packet, including indices 256 through 511");
    }
close:
    frees = DmaFrees;
    tail = iso->Tds;
    CHECK(RdcuPipeClose((RDCU_PIPE *)(void *)pipe) == RDCU_OK, "closed through the contract");
    CHECK(FhMemLive == mem && DmaFrees - frees == tail + 1 &&
          memcmp(load, OHCP(Hc)->Load, sizeof(load)) == 0,
          "closing returns the pipe allocation, ITDs, ED and schedule bandwidth");
stop:
    while (paddingCount != 0) {
        HsDmaFree(Hc, padding[--paddingCount], TD_SIZE);
    }
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "controller teardown returns the DMA pool pages");
    NoViolation();
}

/* Model one WDH handoff from nine independently scheduled pipes. */
static void TestIsoLargeDone(void)
{
    enum { Pipes = 9 };
    USB_PIPE *pipe[Pipes];
    static RDCU_XFER request[Pipes];
    static RDCU_ISO_PACKET packets[Pipes][OISO_MAX_PACKETS];
    UCHAR ep[7] = { 7, 5, 0x81, 1, 1, 0, 1 };
    USB_DEV *dev;
    USB_XFER *active;
    OISO *iso;
    ULONG i, j, opened, calls = 0;

    Fresh("OHCI done handoff with 4608 ITDs");
    Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_FOUND;
    Settings[RDCU_SET_ISO_QUEUE_MS].Value = 2000;
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    R.FrameFreeze = 1;
    R.Reg[OR_FMNUMBER / 4] = 100;
    opened = 0;
    for (i = 0; i < Pipes; i++, ep[2]++) {
        pipe[i] = (USB_PIPE *)OsAlloc(sizeof(*pipe[i]));
        if (pipe[i] == NULL || UsbOpenPipe(dev, pipe[i], ep) != USB_OK) {
            if (pipe[i] != NULL) OsFree(pipe[i]);
            CHECK(0, "opened the periodic pipe");
            break;
        }
        pipe[i]->Client = 1;
        opened++;
        if (IsoQueueSubmit(pipe[i], &request[i], packets[i], OISO_MAX_PACKETS,
                           1, &calls) != RDCU_OK) {
            CHECK(0, "submitted the full ring");
            break;
        }
        active = pipe[i]->Cur;
        if (active == NULL || active->Hc[3] != OISO_MAX_PACKETS) {
            CHECK(0, "512 separate ITDs are owned on each pipe");
            break;
        }
        IsoRetireLate((OISO *)pipe[i]->HcPriv, active);
    }
    if (opened == Pipes) {
        /* The first pipe's completions are the suffix of the LIFO handoff.
           Close it before WDH so the walk must include both ownership lists. */
        iso = (OISO *)pipe[0]->HcPriv;
        CHECK(RdcuPipeClose((RDCU_PIPE *)(void *)pipe[0]) == RDCU_OK &&
              OHCP(Hc)->IsoZombie == iso, "closed pipe still owns done ITDs");
        pipe[0] = NULL;
    }
    R.Reg[OR_FMNUMBER / 4] += OISO_MAX_PACKETS + 8;
    IsoHandOver();
    CHECK(calls == Pipes && !(R.Status & INT_WDH) && OHCP(Hc)->Hcca[33] == 0,
          "all nine requests complete in the acknowledged handoff");
    iso = OHCP(Hc)->IsoZombie;
    CHECK(iso != NULL, "zombie storage remains available for verification");
    if (iso != NULL) {
        for (j = 0; j < iso->Tds; j++) {
            CHECK(!OISO_OWN(iso)[j], "the handoff returns the closed pipe's ITDs");
        }
    }
    for (i = 0; i < opened; i++) {
        if (pipe[i] == NULL) {
            continue;
        }
        iso = (OISO *)pipe[i]->HcPriv;
        for (j = 0; j < iso->Tds; j++) {
            CHECK(!OISO_OWN(iso)[j], "the handoff returns every ITD, including the suffix");
        }
        CHECK(RdcuPipeClose((RDCU_PIPE *)(void *)pipe[i]) == RDCU_OK, "closed pipe");
    }
    CHECK(OHCP(Hc)->IsoZombie == NULL, "no ring retained waiting for writeback");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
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
    /* Model a cancel gate during admission. These backends normally
       accept one ordinary request per pipe outside that gate. */
    pipe->Gate++;
    CHECK(PowerPublicSubmit(pipe, 0, NULL) == RDCU_OK &&
          PowerPublicSubmit(pipe, 1, NULL) == RDCU_OK &&
          PowerPublicSubmit(pipe, 2, NULL) == RDCU_OK, "three public requests accepted in sleep");
    pipe->Gate--;
    PowerCancelHeld(pipe);
}

/* Work context. A completed ITD retires even if its DI requests no handoff. */
static void TestPowerFrame(void)
{
    RDCU_FRAME fr;

    Fresh("OHCI frame axis across sleep");
    CHECK(DoStart() == RDCU_OK, "started");
    R.Reg[OR_FMNUMBER / 4] = 100;
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 100, "first frame");
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    RdcuSvcStall(40000000UL);
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    R.Reg[OR_FMNUMBER / 4] = 117;
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 117 &&
          fr.Microframe == RDCU_NO_MICROFRAME, "wake advances only to the next matching frame");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

static void TestPowerIsoPackets(void)
{
    static const UCHAR epIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    RDCU_XFER *req = &CoReq[0];
    RDCU_ISO_PACKET packets[18];
    UCHAR data[18 * 64];
    USB_DEV *dev;
    USB_PIPE *pipe;
    USB_XFER *x;
    OISO *iso;
    ULONG first, second, i;

    Fresh("OHCI partial iso at suspend");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    pipe = (USB_PIPE *)OsAlloc(sizeof(*pipe));
    CHECK(pipe != NULL, "allocated pipe");
    if (pipe == NULL) {
        CHECK(Stop() == RDCU_TRUE, "stopped");
        Finish();
        Destroy();
        return;
    }
    if (UsbOpenPipe(dev, pipe, epIso) != USB_OK) {
        CHECK(0, "opened isochronous pipe");
        OsFree(pipe);
        CHECK(Stop() == RDCU_TRUE, "stopped");
        Finish();
        Destroy();
        return;
    }
    pipe->Client = 1;
    iso = (OISO *)pipe->HcPriv;

    R.Reg[OR_FMNUMBER / 4] = 100;
    memset(req, 0, sizeof(*req));
    memset(packets, 0, sizeof(packets));
    CoDone[0] = 0;
    for (i = 0; i < 18; i++) {
        packets[i].Offset = i * 64;
        packets[i].Length = 64;
    }
    req->Pipe = (RDCU_PIPE *)(void *)pipe;
    req->Buffer = data;
    req->DevAddr = 0x180000;
    req->Length = sizeof(data);
    req->Direction = RDCU_DIR_IN;
    req->Packets = packets;
    req->PacketCount = 18;
    req->StartPolicy = RDCU_ISO_AT_FRAME;
    req->StartFrame = 101;
    req->Complete = PowerPublicDone;
    CHECK(RdcuXferSubmit(req->Pipe, req) == RDCU_OK && pipe->Cur != NULL, "request on the ring");
    x = pipe->Cur;
    if (x != NULL) {
        first = x->Hc[1];
        second = (first + 1) % iso->Tds;
        CHECK(x->Hc[3] == 3 && IsoFirst(iso, first) == 1 && OISO_COUNT(iso)[first] == 8 &&
              IsoFirst(iso, second) == 9 && OISO_COUNT(iso)[second] == 8, "one late packet and three ITDs");
        /* Return the first ITD with one missed packet, but leave the second at the ED head. */
        OISO_TD(iso)[first][0] &= ~0xF0000000UL;
        for (i = 4; i < 7; i++) {
            OISO_TD(iso)[first][i] = 64 | (64UL << 16);
        }
        OISO_TD(iso)[first][7] = (OISO_TD(iso)[first][7] & 0xFFFF0000UL) | 64;
        iso->Q.Ed[2] = OISO_TD(iso)[first][2];
        OISO_TD(iso)[first][2] = 0;
        R.Reg[OR_DONEHEAD / 4] = OISO_PHYS(iso)[first];
        R.DoneAt = RdcuSvcClockMs() + 4;
        R.DoneIsoOwner = &OISO_OWN(iso)[first];
        OISO_TD(iso)[second][4] = ((ULONG)CC_DATAUNDERRUN << 12) | 21 |
                             ((((ULONG)CC_CRC << 12) | 3) << 16);
        R.Reg[OR_FMNUMBER / 4] = (x->IsoFrame + 10) & 0xFFFF;
        CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK && R.DoneHandoffs == 1 && !R.EarlySuspendWithDone,
              "suspend drains the first ITD's handoff");
        R.DoneIsoOwner = NULL;
        CoDeferred();
        CHECK(req->Status == RDCU_E_CANCELLED && req->Actual == 472, "request reports bytes from both ITDs");
        CHECK(packets[0].Status == RDCU_E_FRAME && packets[0].Actual == 0, "late packet keeps its result");
        for (i = 1; i < 8; i++) {
            CHECK(packets[i].Status == RDCU_OK && packets[i].Actual == 64, "returned ITD keeps received bytes");
        }
        CHECK(packets[8].Status == RDCU_E_IO && packets[8].Actual == 0, "missed packet on returned ITD is an error");
        CHECK(packets[9].Status == RDCU_OK && packets[9].Actual == 21, "owned ITD keeps short IN result");
        CHECK(packets[10].Status == RDCU_E_IO && packets[10].Actual == 3, "owned ITD keeps error and length");
        for (i = 11; i < 18; i++) {
            CHECK(packets[i].Status == RDCU_E_CANCELLED && packets[i].Actual == 0, "untouched packet cancelled");
        }
        CoDeferred();
        CHECK(CoDone[0] == 1, "exactly one completion callback");
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    }
    CHECK(RdcuPipeClose((RDCU_PIPE *)(void *)pipe) == RDCU_OK, "closed the pipe");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block returned");
    NoViolation();
}

static void TestPowerCancelledIso(int polled)
{
    static const UCHAR epIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    USB_DEV *d;
    USB_PIPE pipe;
    USB_XFER x;
    USB_ISO_PACKET packets[9];
    OISO *iso;
    ULONG first, last, delay;
    int i;
    RDCU_STATUS r;

    Fresh(polled ? "0110 OHCI cancelled polled iso stream" : "0110 OHCI cancelled IRQ iso stream");
    Start.IrqMode = polled ? RDCU_IRQ_NONE : RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started");
    d = HsDev(Hc, 0);
    d->Hc = Hc;
    d->InUse = 1;
    d->Ep0.Dev = d;
    d->Speed = USB_SPEED_FULL;
    CHECK(UsbOpenPipe(d, &pipe, epIso) == USB_OK, "opened isochronous pipe");
    iso = (OISO *)pipe.HcPriv;
    PowerIsoRequest(&x, &pipe, packets);
    x.IsoCount = sizeof(packets) / sizeof(packets[0]);
    for (i = 1; i < (int)x.IsoCount; i++) {
        packets[i].Offset = i * 64;
        packets[i].Length = 64;
    }
    CHECK(UsbSubmit(&x) == USB_OK && x.Hc[3] == 2, "submitted two ITDs");
    first = x.Hc[1];
    last = (first + 1) % iso->Tds;
    CHECK(((OISO_TD(iso)[last][0] & TD_NOINT) >> 21) == (polled ? 6UL : 0UL),
          "final ITD requests the delivery mode's handoff delay");

    /* Retire only the first ITD. The remaining one is still on the ED. */
    R.Reg[OR_FMNUMBER / 4] = (x.IsoFrame + 7) & 0xFFFF;
    delay = (OISO_TD(iso)[first][0] & TD_NOINT) >> 21;
    OISO_TD(iso)[first][0] &= ~0xF0000000UL;
    for (i = 4; i < 8; i++) {
        OISO_TD(iso)[first][i] = 64 | (64UL << 16);
    }
    iso->Q.Ed[2] = OISO_TD(iso)[first][2];
    OISO_TD(iso)[first][2] = R.Reg[OR_DONEHEAD / 4];
    R.Reg[OR_DONEHEAD / 4] = OISO_PHYS(iso)[first];
    if (delay < 7) {
        R.DoneAt = RdcuSvcClockMs() + delay + 1;
    }
    UsbCancelPipe(&pipe);
    CHECK(!x.Busy && x.Status == USB_ERR_ABORTED && OISO_OWN(iso)[first] &&
          R.Reg[OR_DONEHEAD / 4] == OISO_PHYS(iso)[first] && !(R.Status & INT_WDH),
          "cancel leaves the retired ITD on the controller's done queue");
    r = RdcuCtlSuspend(Ctl);
    CHECK(r == RDCU_OK && R.DoneHandoffs == 1 && !R.EarlySuspendWithDone &&
          !OISO_OWN(iso)[first] && !R.Reg[OR_DONEHEAD / 4] && !(R.Status & INT_WDH),
          "suspend drains the cancelled stream and returns OK");
    if (r == RDCU_OK) {
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK && Stop() == RDCU_TRUE, "resumed and stopped");
    }
    Finish();
    Destroy();
    NoViolation();
}

static void TestPowerDone(int mode)
{
    static const UCHAR epIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    USB_DEV *d;
    USB_PIPE bulk, isoPipe, nextBulk;
    OHC *o;
    OED *q;
    OISO *iso;
    USB_XFER a, b, pending;
    USB_ISO_PACKET packet, packet2;
    OS_IRQL irql;
    int k, accesses, kicks, haltWrite;
    ULONG first, second, cancelAt;
    RDCU_STATUS r;

    Fresh("0110 OHCI done handoffs and sleep queues");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started");
    d = HsDev(Hc, 0);
    d->Hc = Hc;
    d->InUse = 1;
    d->Ep0.Dev = d;
    d->Speed = USB_SPEED_FULL;
    CHECK(UsbOpenPipe(d, &bulk, EpBulkIn) == USB_OK &&
          UsbOpenPipe(d, &nextBulk, EpBulkIn) == USB_OK &&
          UsbOpenPipe(d, &isoPipe, epIso) == USB_OK, "opened bulk and isochronous pipes");
    o = OHCP(Hc);
    q = (OED *)bulk.HcPriv;
    iso = (OISO *)isoPipe.HcPriv;
    memset(&PowerFromCallback, 0, sizeof(PowerFromCallback));
    PowerFromCallback.Pipe = &nextBulk;
    PowerFromCallback.Buf = PowerData;
    PowerFromCallback.Phys = 0x181000;
    PowerFromCallback.Length = sizeof(PowerData);
    PowerFromCallback.DirIn = 1;
    PowerCallbacks = 0;
    memset(&a, 0, sizeof(a));
    a.Pipe = &bulk;
    a.Buf = PowerData;
    a.Phys = 0x182000;
    a.Length = sizeof(PowerData);
    a.DirIn = 1;
    a.Complete = (mode == 0 || mode == 2) ? PowerSubmitFromDone : NULL;
    CHECK(UsbSubmit(&a) == USB_OK, "bulk TD given to hardware");
    PowerIsoRequest(&b, &isoPipe, &packet);
    PowerIsoRequest(&pending, &isoPipe, &packet2);
    CHECK(UsbSubmit(&b) == USB_OK, "first isochronous reservation given to hardware");
    pending.IsoPolicy = USB_ISO_AT_FRAME;
    pending.IsoStart = b.IsoFrame + 40;
    CHECK(UsbSubmit(&pending) == USB_OK, "later isochronous reservation given to hardware");
    R.Reg[OR_FMNUMBER / 4] = (b.IsoFrame + 1) & 0xFFFF;
    first = b.Hc[1];
    second = pending.Hc[1];
    k = q->Chain[0];
    q->Td[k][0] &= ~0xF0000000UL;
    q->Td[k][1] = 0;
    q->Td[k][2] = 0;
    q->Ed[2] = a.Hc[0];
    o->Hcca[33] = q->TdPhys[k];
    R.Status |= INT_WDH;
    OISO_TD(iso)[first][0] &= ~0xF0000000UL;
    OISO_TD(iso)[first][2] = 0;
    OISO_TD(iso)[first][4] = 64;
    iso->Q.Ed[2] = OISO_PHYS(iso)[second];
    R.Reg[OR_DONEHEAD / 4] = OISO_PHYS(iso)[first];
    if (mode == 3) {
        haltWrite = R.HaltWrite;
        FhMemFailAt = 1;
        r = RdcuCtlSuspend(Ctl);
        CHECK(r == RDCU_E_FAILED && FhMemFailAt == 0 && !Hc->Running &&
              !o->Asleep && !Hc->DmaKept && R.HaltWrite > haltWrite && !R.EarlySuspendWithDone,
              "index allocation refusal takes the powered failure stop");
        Finish();
        Destroy();
        NoViolation();
        return;
    }
    if (mode == 1) {
        OISO_TD(iso)[first][0] |= TD_NOINT;
        r = RdcuCtlSuspend(Ctl);
        CHECK(r == RDCU_E_FAILED && !Hc->Running && !o->Asleep &&
              !R.DoneHandoffs && !R.EarlySuspendWithDone,
              "a DI=7 head without a handoff takes failure stop");
        Finish();
        Destroy();
        NoViolation();
        return;
    }
    R.DoneAt = RdcuSvcClockMs() + (mode == 2 ? 18 : 4);
    R.DoneIsoOwner = &OISO_OWN(iso)[first];
    FhBeforeIrqSync = PowerClaimWdh;
    r = RdcuCtlSuspend(Ctl);
    CHECK(r == RDCU_OK && R.DoneHandoffs == 1 && !R.EarlySuspendWithDone &&
          !R.Reg[OR_DONEHEAD / 4] && !o->Hcca[33] && !(R.Status & INT_WDH),
          "both done queues drained and ITD ownership returned before USBSUSPEND");
    if (mode == 2) {
        CHECK(R.DoneHandoffAt == R.DoneAt, "handoff was published on the final drain observation");
    }
    R.DoneIsoOwner = NULL;
    if (r != RDCU_OK) {
        Finish();
        Destroy();
        NoViolation();
        return;
    }
    CHECK(PowerCallbacks == 1 && PowerCallbackStatus == USB_OK && !a.Busy,
          "first done handoff returns the completed general TD");
    CHECK(!OISO_OWN(iso)[first] && !OISO_OWN(iso)[second] && !iso->Used && !iso->Started &&
          !b.Busy && b.Status == USB_OK && packet.Status == USB_OK && packet.Actual == 64 &&
          !pending.Busy && pending.Status == USB_ERR_ABORTED,
          "suspend retires isochronous reservations before ring reuse");
    /* Put an ITD back on the fake ED so a no-op cancel leaves a live chain. */
    OISO_TD(iso)[second][2] = OISO_PHYS(iso)[iso->Head];
    iso->Q.Ed[2] = OISO_PHYS(iso)[second];
    iso->Used = 1;
    iso->Started = TRUE;
    CHECK(iso->Q.Ed[2] != iso->Q.Ed[1], "cancel fixture has a live ITD");
    accesses = R.Reads + R.Writes;
    cancelAt = RdcuSvcClockMs();
    R.Dead = 1;
    Hc->Ops->Cancel(&isoPipe);
    CHECK(RdcuSvcClockMs() == cancelAt && R.Reads + R.Writes == accesses &&
          !iso->Used && !iso->Started && !(iso->Q.Ed[0] & ED_SKIP) &&
          iso->Q.Ed[1] == OISO_PHYS(iso)[iso->Head] && iso->Q.Ed[2] == iso->Q.Ed[1],
          "asleep isochronous cancel reclaims the ring without a frame wait");
    R.Dead = 0;
    PowerQueuePublic(&bulk);
    CHECK(bulk.HeldHead != NULL && bulk.HeldHead->Req == &CoReq[0] && bulk.Cur == NULL,
          "first public request stays in software during sleep");
    irql = HsLock(Hc);
    (void)UsbDlFeed(&bulk);
    (void)UsbDlFeed(&nextBulk);
    HsUnlock(Hc, irql);
    CHECK(bulk.Cur == NULL && PowerFromCallback.Gated && R.Reads + R.Writes == accesses,
          "held feed during sleep makes no register accesses");
    kicks = Host.Kicks;
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed after draining both batches");
    CHECK(Host.Kicks > kicks, "resume requests a deferred pass");
    if (Host.Kicks > kicks) {
        CoDeferred();
    }
    CHECK(bulk.Cur != NULL && bulk.Cur->Req == &CoReq[0] && !PowerFromCallback.Gated &&
          nextBulk.Cur == &PowerFromCallback, "request and callback transfers fed after resume");
    CoRetire(q);
    CHECK(CoDone[0] == 1 && bulk.Cur != NULL && bulk.Cur->Req == &CoReq[2] && !CoDone[2],
          "first public request completes before the last is given to hardware");
    CoRetire(q);
    CHECK(CoDone[0] == 1 && CoDone[1] == 1 && CoDone[2] == 1 &&
          CoReq[0].Status == RDCU_OK && CoReq[2].Status == RDCU_OK && CoOrder[0] < CoOrder[2],
          "public requests finish once and in same-pipe order after wake");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && (R.Enable & INT_WDH),
          "delivery ON restores WDH masked by the ISR before the snapshot");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}


/* Work context. Exercise client-page retention at register-free stop. */
static void TestPowerPublicRetire(int mode)
{
    static const RDCU_DEVADDR page = 0x186000;
    USB_DEV *dev;
    USB_PIPE *bulk;
    int dma, accesses;
    unsigned pciReads, pciWrites;
    RDCU_STATUS suspended;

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
    R.PowerTest = 1;
    R.Reg[OR_RHPORT(1) / 4] = RH_PPS | RH_CCS | RH_PES;
    bulk = (USB_PIPE *)OsAlloc(sizeof(*bulk));
    CHECK(bulk != NULL, "client pipe allocated");
    CHECK(UsbOpenPipe(dev, bulk, EpBulkIn) == USB_OK, "bulk pipe opened");
    bulk->Client = 1;
    if (mode == 0) {
        Hc->SgMax = RDCU_PAGE_SIZE;   /* fixture-only page-list admission */
    }
    CHECK(PowerPublicSubmit(bulk, 3, mode == 0 ? &page : NULL) == RDCU_OK && bulk->Cur != NULL && bulk->Cur->Req == &CoReq[3],
          "public request given to hardware before sleep");
    suspended = RdcuCtlSuspend(Ctl);
    CHECK(suspended == RDCU_OK, "suspended with active DMA");
    if (suspended != RDCU_OK) {
        Finish();
        Destroy();
        NoViolation();
        return;
    }
    PowerQueuePublic(bulk);
    dma = FhDmaLive;
    accesses = R.Reads + R.Writes;
    pciReads = Host.PciReads;
    pciWrites = Host.PciWrites;
    if (mode == 0) {
        R.Dead = 1;
        CHECK(Stop() == RDCU_FALSE && !Hc->Running &&
              Hc->DmaKept && Host.DmaKept, "asleep stop keeps DMA and retires software");
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              R.Reads + R.Writes == accesses &&
              Host.PciReads == pciReads && Host.PciWrites == pciWrites,
              "NONE leaves the mask owed without touching PCI or registers");
    } else if (mode == 1) {
        R.Dead = 1;
        CHECK(RdcuCtlResume(Ctl) == RDCU_E_GONE && !Hc->Running && Hc->DmaKept,
              "failed resume retires requests while keeping DMA");
        accesses = R.Reads + R.Writes;
        pciReads = Host.PciReads;
        pciWrites = Host.PciWrites;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_GONE &&
              R.Reads + R.Writes == accesses && Host.PciReads == pciReads && Host.PciWrites == pciWrites,
              "final NONE reports removal without accessing the controller");
    } else if (mode == 2) {
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
        CHECK(Stop() == RDCU_TRUE && !Hc->DmaKept,
              "powered stop proves halt");
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK,
              "powered stop provides a current mask proof");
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
    Destroy();
    NoViolation();
}

/* Work context. Test both entry points against an unavailable window. */
static void TestPowerCancelActive(int deferred)
{
    USB_DEV *dev;
    USB_PIPE bulk;
    OED *q;
    RDCU_U32 next = 0;
    ULONG started;
    int accesses;

    Fresh("0110 OHCI active cancel during retained sleep");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    CHECK(UsbOpenPipe(dev, &bulk, EpBulkIn) == USB_OK &&
          PowerPublicSubmit(&bulk, 0, NULL) == RDCU_OK && bulk.Cur != NULL,
          "public request given to hardware");
    q = (OED *)bulk.HcPriv;
    CHECK(EdOut(q) && RdcuCtlSuspend(Ctl) == RDCU_OK && EdOut(q), "sleep retains active TDs");
    R.Dead = 1;
    started = RdcuSvcClockMs();
    accesses = R.Reads + R.Writes;
    if (deferred) {
        FhSetContext(FH_CTX_DEFERRED);
        CHECK(RdcuXferCancelRequest(CoReq[0].Pipe) == 1, "deferred cancel marked the active request");
        FhSetContext(FH_CTX_WORK);
        CHECK(RdcuCtlWork(Ctl, &next) == RDCU_WORK_IDLE, "work processes the deferred cancel");
        CHECK(RdcuSvcClockMs() == started, "the suspend proof replaces the frame wait");
    } else {
        CHECK(RdcuXferCancel(CoReq[0].Pipe) == RDCU_OK, "work-form cancel drains the active request");
    }
    CoDeferred();
    CHECK(R.Reads + R.Writes == accesses && !EdOut(q) && CoDone[0] == 1 &&
          CoReq[0].Status == RDCU_E_CANCELLED, "cancel returns TD ownership without touching registers");
    R.Dead = 0;
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    UsbClosePipe(&bulk);
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    CHECK(CoDone[0] == 1, "stop does not complete the cancelled request again");
    Destroy();
    NoViolation();
}

/* Work context. D3 may hide the registers while the pipe leaves its list. */
static void TestPowerClosePipe(void)
{
    USB_DEV *dev;
    USB_PIPE bulk;
    OED *q;
    ULONG control, current;
    int accesses;

    Fresh("0110 OHCI pipe close during retained sleep");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    CHECK(UsbOpenPipe(dev, &bulk, EpBulkIn) == USB_OK, "opened bulk pipe");
    q = (OED *)bulk.HcPriv;
    control = R.Reg[OR_CTRLHEAD / 4];
    current = q->EdPhys;
    R.Reg[OR_CTRLCUR / 4] = control;
    R.Reg[OR_BULKCUR / 4] = current;
    R.PowerTest = 1;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended with retained current EDs");

    R.Dead = 1;
    accesses = R.Reads + R.Writes;
    UsbClosePipe(&bulk);
    CHECK(!bulk.Opened && !q->Linked && R.Reads + R.Writes == accesses,
          "pipe close unlinks in memory without accessing registers");
    CHECK(control && current && R.Reg[OR_CTRLCUR / 4] == control &&
          R.Reg[OR_BULKCUR / 4] == current, "D0 still has the old current EDs");

    R.Dead = 0;
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK && R.FirstScheduleMs &&
          !R.CurrentAtRestart && !R.Reg[OR_CTRLCUR / 4] && !R.Reg[OR_BULKCUR / 4],
          "resume clears both current EDs before restarting the lists");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

#define POWER_DRAIN_IDLE 64
#define POWER_DRAIN_BATCH 120
#define POWER_DRAIN_TDS 4097
#define POWER_DRAIN_EDS (POWER_DRAIN_IDLE + (POWER_DRAIN_TDS + OHCI_MAX_TDS - 1) / OHCI_MAX_TDS)

/* Work context, at the temporary index allocation. */
static void PowerDrainAlloc(void *context)
{
    *(int *)context = 1;
}

/* Work context. Idle EDs precede every completion in the live list. */
static void TestPowerDrainLimit(int mode)
{
    static OED ed[POWER_DRAIN_EDS];
    static ULONG td[POWER_DRAIN_TDS][8];
    ULONG idleTd[8] = { 0 };
    OHC *o;
    USB_PIPE idlePipe = { 0 };
    ULONG first = 0x200000;
    /* This stride preserves bits 8 through 15 of the hash product
       even after the address shift, so these addresses collide. */
    ULONG stride = (mode == 4 || mode == 5) ? 0x100000UL : 32;
    int count = (mode == 1 || mode == 6) ? POWER_DRAIN_TDS : POWER_DRAIN_BATCH;
    int edCount;
    int i, mem;
    int allocated = 0;

    Fresh("0110 OHCI indexed done handoffs");
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    if (mode == 4 || mode == 5) {
        count = mode == 4 ? 33 : 32;
    }
    edCount = POWER_DRAIN_IDLE + (count + OHCI_MAX_TDS - 1) / OHCI_MAX_TDS;
    memset(ed, 0, sizeof(ed));
    memset(td, 0, sizeof(td));
    for (i = 1; i < edCount; i++) {
        ed[i - 1].Next = &ed[i];
    }
    for (i = 0; i < count; i++) {
        OED *q = &ed[POWER_DRAIN_IDLE + i / OHCI_MAX_TDS];
        int slot = i % OHCI_MAX_TDS;

        q->NTd = OHCI_MAX_TDS;
        q->Td[slot] = td[i];
        q->TdPhys[slot] = first + stride * i;
        td[i][TD_OWN] = 1;
        if (i + 1 < count) {
            td[i][2] = first + stride * (i + 1);
        }
    }
    if (mode == 6) {
        idlePipe.Dev = HsDev(Hc, 0);
        idlePipe.Dev->Hc = Hc;
        for (i = 0; i < edCount; i++) {
            ed[i].Pipe = &idlePipe;
        }
    }
    o->Head[1].Next = ed;
    Host.WaitHook = NULL;
    R.Control = CTL_HCFS_OPER;
    R.Status |= INT_WDH;
    o->Hcca[33] = first;
    mem = FhMemLive;
    FhMemHook = PowerDrainAlloc;
    FhMemHookContext = &allocated;
    if (mode == 0) {
        td[2][2] = first;
        CHECK(OhciDrainDone(o) == USB_ERR_IO && (R.Status & INT_WDH) &&
              o->Hcca[33] == first && td[3][TD_OWN],
              "repeated TD rejected on its first revisit without acknowledging");
    } else if (mode == 1) {
        CHECK(OhciDrainDone(o) == USB_ERR_IO && (R.Status & INT_WDH) &&
              o->Hcca[33] == first + stride * 4096 && !td[4095][TD_OWN] &&
              td[4096][TD_OWN],
              "setting zero leaves WDH pending after 4096 indexed descriptors");
    } else if (mode == 6) {
        CoDeferred();
        CHECK(!(R.Status & INT_WDH) && !o->Hcca[33] &&
              !td[4095][TD_OWN] && td[4096][TD_OWN],
              "setting zero acknowledges WDH at the ordinary 4096-walk cap");
    } else if (mode == 4) {
        CHECK(OhciDrainDone(o) == USB_ERR_IO && (R.Status & INT_WDH) &&
              o->Hcca[33] == first && td[0][TD_OWN] && td[count - 1][TD_OWN],
              "probe limit rejects the 33rd colliding address before walking WDH");
    } else {
        /* A physical-address scan would find the unowned decoy first.
           The suspend index must use the owned descriptor. */
        ed[0].Td[0] = idleTd;
        ed[0].TdPhys[0] = first;
        if (mode == 2) {
            td[count / 2 - 1][2] = 0;
            R.Reg[OR_DONEHEAD / 4] = first + stride * (count / 2);
            R.DoneAt = RdcuSvcClockMs() + 2;
        }
        CHECK(OhciDrainDone(o) == USB_OK && !(R.Status & INT_WDH) &&
              !o->Hcca[33] && !R.Reg[OR_DONEHEAD / 4] && !td[0][TD_OWN] && !td[count - 1][TD_OWN] &&
              (mode != 2 || R.DoneHandoffs == 1),
              mode == 5 ? "32 colliding addresses drain within the probe limit" :
              "valid batch behind 64 idle EDs drains in one or two handoffs");
    }
    CHECK(allocated == (mode != 6) && FhMemLive == mem, "drain allocates and releases its temporary index");
    FhMemHook = NULL;
    FhMemHookContext = NULL;
    o->Head[1].Next = NULL;
    o->Hcca[33] = R.Reg[OR_DONEHEAD / 4] = 0;
    R.Status &= ~INT_WDH;
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

/* Model a host that takes 40 ms to return from a 2 ms sleep. */
static void PowerDrainLateWake(RDCU_HOST *host, void *context)
{
    (void)context;
    host->WaitHook = NULL;
    FhSetClock(RdcuSvcClockMs() + 38);
}

/* Work context, with the lists disabled and a done head awaiting WDH. */
static void TestPowerDrainDeadline(int handoff)
{
    OED ed = { 0 };
    ULONG td[8] = { 0 };
    OHC *o;
    ULONG started;
    int sleeps;
    int r;

    Fresh(handoff ? "0110 OHCI done handoff at late wake" : "0110 OHCI done deadline at late wake");
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    ed.NTd = 1;
    ed.Td[0] = td;
    ed.TdPhys[0] = 0x200000;
    td[TD_OWN] = 1;
    o->Head[1].Next = &ed;
    R.Control = CTL_HCFS_OPER;
    R.Reg[OR_DONEHEAD / 4] = ed.TdPhys[0];
    started = RdcuSvcClockMs();
    if (handoff) {
        R.DoneAt = started + 40;
    }
    Host.WaitHook = PowerDrainLateWake;
    sleeps = Host.Sleeps;
    r = OhciDrainDone(o);
    CHECK(Host.Sleeps == sleeps + 1 && RdcuSvcClockMs() - started == 40,
          "late wake uses the last observation without another sleep");
    if (handoff) {
        CHECK(r == USB_OK && R.DoneHandoffs == 1 && !td[TD_OWN] &&
              !R.Reg[OR_DONEHEAD / 4] && !o->Hcca[33] && !(R.Status & INT_WDH),
              "late WDH is walked and its acknowledgement empties the queues");
    } else {
        CHECK(r == USB_ERR_IO && R.Reg[OR_DONEHEAD / 4] == ed.TdPhys[0] &&
              !(R.Status & INT_WDH), "pending head without WDH fails the drain");
    }

    o->Head[1].Next = NULL;
    R.Reg[OR_DONEHEAD / 4] = 0;
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

/* Deferred context, once per elapsed millisecond of a sleep. */
static void PowerDrainCoarseHandoff(RDCU_HOST *host, void *context)
{
    int *untilHandoff = (int *)context;

    if (--*untilHandoff == 0) {
        R.DoneAt = RdcuSvcClockMs();
        FrameTick();
        host->WaitHook = NULL;
    }
}

/* Work context, with a pending head one millisecond before a clock step. */
static void TestPowerDrainCoarseClock(void)
{
    OED ed = { 0 };
    ULONG td[8] = { 0 };
    OHC *o;
    int untilHandoff = 3;
    ULONG started;
    int r;

    Fresh("0110 OHCI done handoff on a coarse clock");
    Start.ClockResolutionMs = 16;
    FhClockStep = 16;
    CHECK(DoStart() == RDCU_OK, "started");
    o = OHCP(Hc);
    ed.NTd = 1;
    ed.Td[0] = td;
    ed.TdPhys[0] = 0x200000;
    td[TD_OWN] = 1;
    o->Head[1].Next = &ed;
    R.Control = CTL_HCFS_OPER;
    R.Reg[OR_DONEHEAD / 4] = ed.TdPhys[0];
    FhSetClock(RdcuSvcClockMs() + 15);
    Host.WaitHook = PowerDrainCoarseHandoff;
    Host.WaitHookContext = &untilHandoff;
    started = RdcuSvcClockMs();
    r = OhciDrainDone(o);
    CHECK(r == USB_OK && R.DoneHandoffs == 1 && R.DoneHandoffAt - started == 16 &&
          !td[TD_OWN] && !R.Reg[OR_DONEHEAD / 4] && !o->Hcca[33] && !(R.Status & INT_WDH),
          "three elapsed milliseconds allow WDH despite a 16 ms clock advance");

    Host.WaitHook = NULL;
    Host.WaitHookContext = NULL;
    o->Head[1].Next = NULL;
    R.Reg[OR_DONEHEAD / 4] = 0;
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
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
    int accesses = R.Reads + R.Writes;
    UCHAR saved[8];

    memcpy(saved, dev->Page, sizeof(saved));
    Host.WaitHook = PowerControlDeferred;
    CHECK(RdcuDevControl((RDCU_DEV *)(void *)dev, setup, 2, 0, &actual) == RDCU_CTL_NOT_SENT &&
          actual == 0, "sleeping synchronous control is not sent");
    Host.WaitHook = NULL;
    CHECK(RdcuSvcClockMs() == now, "sleeping synchronous control does not wait");
    CHECK(memcmp(saved, dev->Page, sizeof(saved)) == 0 &&
          R.Reads + R.Writes == accesses,
          "sleeping synchronous control leaves setup and registers untouched");
}

static void TestPowerDevReset(RDCU_U32 kind)
{
    USB_DEV *dev;
    void *ep0;
    int accesses;

    Fresh(kind == RDCU_RESET_PORT ? "0110 OHCI port reset during sleep" :
                                   "0110 OHCI cycle during sleep");
    Start.IrqMode = RDCU_IRQ_NONE;
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->InUse = 1;
    dev->Head.Ctl = Ctl;
    dev->Hc = Hc;
    dev->Port = 1;
    dev->Speed = USB_SPEED_FULL;
    dev->Ep0.Head.Ctl = Ctl;
    dev->Ep0.Dev = dev;
    dev->Ep0.Type = USB_EP_CONTROL;
    dev->Ep0.MaxPacket = 8;
    CHECK(Hc->Ops->PipeOpen(&dev->Ep0) == USB_OK, "opened default pipe");
    dev->Ep0.Opened = 1;
    if (kind == RDCU_RESET_PORT) {
        dev->Page = (UCHAR *)HsPageAlloc(Hc, USB_PAGE_SIZE, &dev->PagePhys);
        CHECK(dev->Page != NULL, "allocated device scratch page");
        HsEventInit(Hc, &dev->CtlEvent);
    }
    Hc->RootDev[1] = dev;
    R.Reg[OR_RHPORT(1) / 4] = RH_PPS | RH_CCS | RH_PES;
    ep0 = dev->Ep0.HcPriv;
    CHECK(ep0 != NULL && dev->Ep0.Opened, "default pipe is intact before sleep");
    R.PowerTest = 1;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK && Hc->Sleeping == USB_SLEEP_KEPT,
          "retained sleep");
    accesses = R.Reads + R.Writes;
    R.Dead = 1;
    if (dev->Page != NULL) {
        CheckPowerControl(dev);
    }
    Host.DevHook = PowerResetUpcall;
    CHECK(RdcuDevReset((RDCU_DEV *)(void *)dev, kind) == RDCU_E_BUSY,
          "sleeping device reset returns busy");
    Host.DevHook = NULL;
    CHECK(Hc->RootDev[1] == dev && dev->Sleeping && !dev->Gone && !dev->Absent &&
          !dev->Resetting && !dev->ResetStep && dev->Ep0.Opened && dev->Ep0.HcPriv == ep0,
          "sleeping reset leaves device and default pipe intact");
    CHECK(R.Reads + R.Writes == accesses, "sleeping reset touches no registers");
    R.Dead = 0;
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

/* Work context, with explicit ISR and deferred calls during sleep. */
static void TestPowerRetained(int unplug, int polled)
{
    USB_DEV *dev;
    OHC *o;
    struct _HUB *hub = NULL;
    int reads, kicks, wakes;
    ULONG interval;
    OS_IRQL irql;

    Fresh("0110 OHCI retained power");
    Start.IrqMode = polled ? RDCU_IRQ_NONE : RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_BUSY && RdcuCtlResume(Ctl) == RDCU_E_BUSY, "idle power entries busy");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->InUse = 1;
    dev->Hc = Hc;
    dev->Head.Ctl = Ctl;
    dev->Ep0.Dev = dev;
    dev->Ep0.Head.Ctl = Ctl;
    dev->Speed = USB_SPEED_FULL;
    Hc->RootDev[1] = dev;
    R.Reg[OR_RHPORT(1) / 4] = RH_PPS | RH_CCS | RH_PES;
    o = OHCP(Hc);
    if (!unplug) {
        CHECK(FhArmHub(dev, &hub) != NULL && hub != NULL && !FhHubNeedsPoll(hub),
              "hub fixture starts with no full poll pending");
    }
    if (!polled) {
        R.Enable = INT_MIE | INT_UE;
    }
    interval = R.Reg[OR_FMINTERVAL / 4];
    R.PowerTest = 1;
    R.SelectiveResume = unplug;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    CHECK(Hc->Sleeping == USB_SLEEP_KEPT && dev->Sleeping && Hc->Running &&
          (R.Control & (CTL_HCFS_MASK | CTL_LISTS)) == CTL_HCFS_SUSP &&
          (R.Reg[OR_RHPORT(1) / 4] & RH_PSS) && Hc->RootDev[1] == dev,
          "sleep keeps the device and stops list processing");
    CHECK(R.MaskProven > 0 && !R.MaskAfterMarks && !R.Enable &&
          ((PciCommand() & USB_PCI_INTX_DISABLE) != 0) == !polled,
          "applicable masks proven before the marks");
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_BUSY, "second suspend busy");
    reads = R.Reads;
    FhSetContext(FH_CTX_INTERRUPT);
    R.Status |= INT_WDH;
    o->IrqCauses = INT_WDH;
    R.Enable = INT_MIE | INT_WDH;
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && R.Reads == reads && (R.Status & INT_WDH),
          "sleeping ISR claims nothing and reads nothing");
    o->IrqCauses = 0;
    R.Enable = 0;
    FhSetContext(FH_CTX_DEFERRED);
    irql = HsLock(Hc);
    OhciPoll(Hc);
    HsUnlock(Hc, irql);
    CHECK(R.Reads == reads, "sleeping poll reads nothing");
    FhSetContext(FH_CTX_WORK);
    if (unplug) {
        /* The peer disappears as the port finishes its selective resume. */
        R.UnplugAtPortResume = 1;
    }
    R.Reg[OR_FMINTERVAL / 4] = FMI_FIT;
    R.Reg[OR_FMREMAINING / 4] = 0;
    R.ActiveInterval = 0;
    kicks = Host.Kicks;
    wakes = Host.Wakes;
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    CHECK(R.ActiveInterval == ((interval & ~FMI_FIT) | FMI_FIT),
          "FIT is opposite active FRT and framing loads at SOF");
    CHECK(R.GlobalResumeMs >= 20 && R.FirstScheduleMs >= R.ResumeEnded + 10 &&
          (!unplug || (R.PortResumeWrites == 1 && R.PortResumeDone != 0 &&
                       R.FirstScheduleMs >= R.PortResumeDone + 10)),
          "resume held, framing restored and schedule delayed for recovery");
    CHECK(!Hc->Sleeping && !dev->Sleeping &&
          (R.Control & (CTL_HCFS_MASK | CTL_LISTS)) == (CTL_HCFS_OPER | CTL_LISTS) &&
          !(R.Reg[OR_RHPORT(1) / 4] & (RH_PSS | RH_PSSC)) &&
          Host.Kicks > kicks && Host.Wakes > wakes, "marks cleared, port resumed, work signaled");
    CHECK(unplug ? Hc->RootDev[1] == NULL && dev->Gone : Hc->RootDev[1] == dev && !dev->Gone,
          "only an unchanged port keeps its device");
    if (!unplug) {
        CHECK(hub != NULL && FhHubNeedsPoll(hub), "kept hub will poll all ports");
    }
    CHECK(!R.Enable && !Hc->Irq.Live, "resume leaves delivery masked");
    reads = R.Reads;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && R.Reads == reads,
          "shared line after wake declines before delivery ON");
    FhSetContext(FH_CTX_WORK);
    if (!polled) {
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && R.Enable == (INT_MIE | INT_UE) &&
              !(PciCommand() & USB_PCI_INTX_DISABLE), "host delivery restores the saved IRQ mask");
    }
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    NoViolation();
}

/* The resume has opened halt admission to the powered registers. */
static void PowerHaltAtResumeRead(void)
{
    CHECK(!OHCP(Hc)->Asleep && !OHCP(Hc)->HostHalt && !FhCtlHeld(),
          "halt runs at the unlocked retained-state read");
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET,
          "host halt proves USBRESET before the resume samples HcControl");
}

static void TestPowerResumeHalt(void)
{
    Fresh("0110 OHCI halt at resume control read");
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    R.OnControlRead = PowerHaltAtResumeRead;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED, "host halt reports resume failure");
    CHECK(R.OnControlRead == NULL && !Hc->Running && !Hc->DmaKept && !Host.DmaKept,
          "proven halt lets the failure stop release DMA");
    Finish();
    Destroy();
    NoViolation();
}

/* Work context. Faults independently hit the mask, state and halt. */
static void PowerHaltBeforeWake(void)
{
    BeforeWakeDevices = NULL;
    CHECK(Hc->Sleeping == USB_SLEEP_KEPT && !FhCtlHeld(), "sleep marks still published");
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET,
          "host halt proven before clearing the marks");
}

static void TestPowerLateResumeHalt(void)
{
    int steps;

    Fresh("OHCI halt after the last resume wait");
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    steps = Host.StepCount;
    BeforeWakeDevices = PowerHaltBeforeWake;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED, "late host halt fails resume");
    CHECK(BeforeWakeDevices == NULL && !Hc->Running && !Hc->DmaKept && !Host.DmaKept &&
          Host.StepCount == steps + 1 && Host.StepSeen[steps] == RDCU_STEP_HALTED,
          "the proven halt takes one failure stop without keeping DMA");
    BeforeWakeDevices = NULL;
    if (Hc->Running) {
        (void)Stop();
    }
    Finish();
    Destroy();
    CHECK(FhDmaLive == 0, "release returns every DMA block");
    NoViolation();
}

static void TestPowerFailure(int kind)
{
    RDCU_STATUS r;
    static const char *const names[] = {
        "0110 OHCI MIE mask owed", "0110 OHCI lost", "0110 OHCI gone at suspend",
        "0110 OHCI gone at resume", "0110 OHCI halt stalled", "0110 OHCI Command mask refused",
        "0110 OHCI lost without a proven halt", "0110 OHCI halt during powered sleep"
    };

    Fresh(names[kind]);
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK, "started");
    if (kind == 0) R.IrqMaskStuck = 1;
    if (kind == 2) R.Dead = 1;
    if (kind == 4) R.HaltNever = 1;
    if (kind == 5) Host.PciIntxWriteFail = RDCU_E_IO;
    r = RdcuCtlSuspend(Ctl);
    if (kind == 1 || kind == 3 || kind == 6 || kind == 7) {
        CHECK(r == RDCU_OK, "suspended before wake fault");
        if (kind == 1) {
            R.Control = CTL_HCFS_RESET;
            R.Reg[OR_HCCA / 4] = 0;
        } else if (kind == 6) {
            R.Control = CTL_HCFS_OPER;
            R.HaltNever = 1;
        } else if (kind == 7) {
            int accesses = R.Reads + R.Writes;

            R.Dead = 1;
            CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE && R.Reads + R.Writes == accesses,
                  "halt cannot prove DMA without a powered register window");
            R.Dead = 0;
        } else {
            R.Dead = 1;
        }
        r = RdcuCtlResume(Ctl);
    }
    CHECK(r == (kind == 1 ? RDCU_E_LOST : (kind == 2 || kind == 3) ? RDCU_E_GONE : RDCU_E_FAILED),
          "power status reports injected fault");
    CHECK(!Hc->Sleeping && !Hc->Running && Host.StepCount > 2, "internal stop finished");
    CHECK((Hc->DmaKept != 0) == (kind == 2 || kind == 3 || kind == 4 || kind == 6 || kind == 7), "halt proof controls DMA lifetime");
    CHECK((Hc->Removed != 0) == (kind == 2 || kind == 3), "gone latched");
    if (kind == 0) {
        CHECK(Hc->Irq.Armed, "source mask still owed after stop");
    }
    if (kind == 5) {
        CHECK(Hc->IrqCommand.PowerMaskOwed && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED,
              "PCI-only proof survives stop and a refused NONE retry");
    }
    R.IrqMaskStuck = 0;
    Host.PciIntxWriteFail = RDCU_OK;
    if (kind == 5) {
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->IrqCommand.PowerMaskOwed,
              "NONE clears the PCI proof once read back");
    }
    Finish();
    Destroy();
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

    if (!((R.Control & CTL_HCFS_MASK) == CTL_HCFS_SUSP)) {
        return;
    }
    host->WaitHook = NULL;
    switch (*fault) {
    case 0: R.Dead = 1; break;
    case 1: R.Control = CTL_HCFS_RESET; break;
    case 2: R.Status |= INT_UE; break;
    case 3:
        R.Control = (R.Control & ~CTL_HCFS_MASK) | CTL_HCFS_RESUME;
        FhAfterIrqSync = PowerClosedWindow;
        break;
    }
}

static void TestPowerFinalProof(int fault)
{
    Fresh("0110 OHCI final powered read-back");
    CHECK(DoStart() == RDCU_OK, "started");
    Host.WaitHook = PowerFinalEvent;
    Host.WaitHookContext = &fault;
    CHECK(RdcuCtlSuspend(Ctl) == (fault == 0 ? RDCU_E_GONE : fault == 3 ? RDCU_OK : RDCU_E_FAILED),
          "final powered proof sees disappearance, state loss and fatal status, and accepts wake");
    CHECK(Hc->Running == (fault == 3), "only a valid wake state retains the running controller");
    CHECK(FhAfterIrqSync == NULL, "valid final proof uses interrupt exclusion");
    if (fault == 3) {
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "hardware-initiated wake can complete");
        Stop();
    }
    Finish();
    Destroy();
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
    Fresh("0110 OHCI MESSAGE resume");
    Start.IrqMode = RDCU_IRQ_MESSAGE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    Host.Pci[5] &= (UCHAR)~4;
    R.IrqMaskStuck = fail;
    if (fail) {
        R.Enable = INT_MIE | INT_UE;
        R.Status = INT_UE;
    }
    PowerCommandWrites = 0;
    FhPciWriteHook = PowerCountCommand;
    CHECK(RdcuCtlResume(Ctl) == (fail ? RDCU_E_FAILED : RDCU_OK) &&
          PowerCommandWrites == 0 && !(Host.Pci[5] & 4),
          "MESSAGE resume leaves PCI Command bit 10 untouched through failure stop");
    FhPciWriteHook = NULL;
    R.IrqMaskStuck = 0;
    if (!fail) {
        Stop();
    }
    Finish();
    Destroy();
    NoViolation();
}

static int PowerStopPolls;

static void PowerStopPoll(RDCU_U32 us, void *ctx)
{
    int accesses = R.Reads + R.Writes;

    (void)us;
    (void)ctx;
    PowerStopPolls++;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(Hc->Sleeping && R.Reads + R.Writes == accesses,
          "deferred poll stays out of the failed-powered stop window");
}

/* A shared-line entry immediately after a D0 mask attempt with causes owed. */
static void PowerFailedWakeIrq(RDCU_HOST *host)
{
    (void)host;
    FhAfterIrqSync = NULL;
    CHECK(Hc->Sleeping && !Hc->IrqWindowClosed && RdcuCtlInterrupt(Ctl) == RDCU_TRUE,
          "failed D0 mask publishes powered eligibility before stop");
    R.HaltLag = 1;
}

static void TestPowerFailedWakeIrq(void)
{
    Fresh("0110 OHCI ISR and failed resume mask");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    R.Enable = INT_MIE | INT_UE;
    R.Status = INT_UE;
    R.IrqMaskStuck = 1;
    PowerStopPolls = 0;
    FhAfterIrqSync = PowerFailedWakeIrq;
    FhStallHook = PowerStopPoll;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED && PowerStopPolls > 0,
          "failed resume mask stops with the deferred gate in place");
    FhStallHook = NULL;
    R.IrqMaskStuck = 0;
    Finish();
    Destroy();
    NoViolation();
}

static int PowerMaskEntries;

/* Interrupt context just after exclusion, before the backend can halt. */
static void PowerUnreadableMaskIrq(RDCU_HOST *host)
{
    int writes = R.Writes;
    int kicks = host->Kicks;
    RDCU_U32 claims = Hc->IrqClaims;

    PowerMaskEntries++;
    CHECK(!Hc->IrqWindowClosed, "mask step reopened the interrupt window");
    if (R.Dead) {
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE && R.Writes == writes &&
              Hc->IrqClaims == claims && host->Kicks == kicks,
              "dead window produces no claim, register write or host kick");
    } else {
        if (PowerMaskEntries == 2) {
            R.Status |= INT_UE;
        }
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(R.Status & INT_UE),
              "ISR claims and acknowledges UE after unreadable mask sample");
    }
}

static void TestPowerUnreadableMask(int statusMiss, int dead, RDCU_U32 mode)
{
    Fresh(dead ? "0110 OHCI permanently unreadable resume window" :
          statusMiss ? "0110 OHCI unreadable resume status" :
          mode == RDCU_IRQ_MESSAGE ? "0110 OHCI MESSAGE unreadable enable" :
          "0110 OHCI LINE unreadable enable");
    Start.IrqMode = mode;
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    R.Enable = INT_MIE | INT_UE;
    R.Status = INT_UE;
    R.IrqMaskStuck = 1;
    R.IrqEnableMiss = !dead;
    R.IrqStatusMiss = statusMiss;
    R.Dead = dead;
    R.IrqReadback = 0;
    PowerMaskEntries = 0;
    FhAfterIrqSync = PowerUnreadableMaskIrq;
    CHECK(RdcuCtlResume(Ctl) == (dead ? RDCU_E_GONE : RDCU_E_FAILED),
          "resume reports the powered mask failure");
    FhAfterIrqSync = NULL;
    FhSetContext(FH_CTX_INTERRUPT);
    if (dead) {
        int accesses = R.Reads + R.Writes;
        int kicks = Host.Kicks;
        RDCU_U32 claims = Hc->IrqClaims;

        CHECK(PowerMaskEntries > 0 && RdcuCtlInterrupt(Ctl) == RDCU_FALSE &&
              R.Reads + R.Writes == accesses && Hc->IrqClaims == claims && Host.Kicks == kicks,
              "removed controller is no longer accessed by the ISR");
    } else {
        CHECK(PowerMaskEntries == 2 && Hc->Irq.Armed,
              "resume and powered stop leave an unproven mask owed");
        CHECK(R.IrqReadback == (statusMiss ? 1 : 2),
              "only the disable read-backs sampled interrupt enable");
        FhSetContext(FH_CTX_WORK);
        R.IrqEnableMiss = 0;
        R.IrqMaskStuck = 0;
        CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK &&
              !Hc->Irq.Armed && OHCP(Hc)->IrqCauses == 0,
              "NONE proves the mask and clears eligibility");
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCtlInterrupt(Ctl) == RDCU_FALSE, "ISR declines after mask proof");
    }
    Finish();
    Destroy();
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
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(R.Status & INT_UE),
          "ISR claims and acknowledges the source whose mask is owed");
}

/* Admit the halt just after the suspend closes the ISR window. */
static void PowerWindowHalt(RDCU_HOST *host)
{
    if (!Hc->IrqWindowClosed) {
        return;
    }
    CHECK(UsbCtlHaltEnter(Hc), "halt admitted at final suspend proof");
    (void)RdcuSvcAtomicXchg(&OHCP(Hc)->HostHalt, 1);
    host->WaitHook = PowerWindowHaltLeave;
    R.IrqStatusMiss = 1;
    R.Enable = INT_MIE | INT_UE;
    R.Status = INT_UE;
    R.IrqMaskStuck = 1;
    FhAfterIrqSync = PowerStopWindowOpened;
}

/* Serialized work, with interrupt and halt interleavings driven by hooks. */
static void TestPowerFailedSuspendIrq(void)
{
    Fresh("0110 OHCI halt after suspend closes the ISR window");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started");
    FhAfterIrqSync = PowerWindowHalt;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_FAILED && !Hc->Running && Hc->Irq.Armed &&
          Host.WaitHook == NULL && FhAfterIrqSync == NULL,
          "failed suspend drains the halt and stops with the mask owed");
    R.IrqMaskStuck = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed,
          "NONE retries and proves the owed source mask");
    Finish();
    Destroy();
    NoViolation();
}

static int PowerWaitAccesses;

static void PowerHaltStalled(RDCU_U32 us, void *ctx)
{
    (void)us;
    (void)ctx;
    if (PowerWaitAccesses < 0) {
        PowerWaitAccesses = R.Reads + R.Writes;
    }
}

/* Stop runs while the admitted halt is paused before its cancellation mark. */
static void PowerHaltInterrupted(volatile RDCU_U32 *word, RDCU_U32 value, void *ctx)
{
    unsigned pci;

    (void)ctx;
    if (word != &OHCP(Hc)->HostHalt || !value) {
        return;
    }
    FhXchgHook = NULL;
    CHECK(Hc->HaltAdmission == 1, "halt admits its window use before publishing cancellation");
    PowerWaitAccesses = -1;
    FhStallHook = PowerHaltStalled;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_FAILED && Hc->DmaKept && !Hc->Running &&
          Hc->HaltMaskDeferred && PowerWaitAccesses == R.Reads + R.Writes,
          "timed-out halt exclusion retires with DMA kept and skips the register window");
    FhStallHook = NULL;
    pci = Host.PciReads + Host.PciWrites;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED,
          "NONE reports the owed mask while the halt is still admitted");
    CHECK(PowerWaitAccesses == R.Reads + R.Writes && Host.PciReads + Host.PciWrites == pci,
          "NONE touches neither registers nor PCI while the halt is still admitted");
}

/* Work context, after a failed power transition has proved the halt. */
static void TestPowerHaltAfterStop(void)
{
    int accesses;

    Fresh("0110 OHCI halt after a proven power stop");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started");
    Hc->Failed = 1;
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_E_FAILED && !Hc->Running && !Hc->DmaKept &&
          Hc->HaltAdmission == (RDCU_U32)-1, "failure stop closed halt admission and proved the halt");
    accesses = R.Reads + R.Writes;
    CHECK(RdcuCtlHalt(Ctl) == RDCU_TRUE, "late halt returns the existing proof");
    CHECK(!Hc->DmaKept && !Host.DmaKept && R.Reads + R.Writes == accesses,
          "late halt needs neither DMA retention nor register access");
    Finish();
    Destroy();
    NoViolation();
}

static void TestPowerHaltAdmission(void)
{
    Fresh("0110 OHCI halt admission and failure stop");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started");
    R.IrqMaskStuck = 1;
    FhXchgHook = PowerHaltInterrupted;
    (void)RdcuCtlHalt(Ctl);
    CHECK(FhXchgHook == NULL && Hc->HaltAdmission == (RDCU_U32)-1 && Host.DmaKept == 1,
          "halt user drained after the stop's DMA-kept notice");
    R.IrqMaskStuck = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "NONE retries the mask after the user leaves");
    Finish();
    Destroy();
    NoViolation();
}

static void TestPowerFitProof(void)
{
    Fresh("0110 OHCI interval latch proof");
    CHECK(DoStart() == RDCU_OK && RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    R.Reg[OR_FMINTERVAL / 4] = FMI_FIT;
    R.Reg[OR_FMREMAINING / 4] = 0;
    R.FreezeFit = 1;
    CHECK(RdcuCtlResume(Ctl) == RDCU_E_FAILED && !Hc->Running,
          "failed FIT latch stops before list restart");
    Finish();
    Destroy();
    NoViolation();
}


/* Work context, while the fake's raw clock and service trace are enabled. */
static void TestStartResetWindow(int stuck)
{
    const FH_SERVICE_CALL *call;
    RDCU_U32 clearAt = 0, timeUs = 0, resetStall = 0;
    unsigned i, allocations = 0;
    int hcr = 0, clear = 0, oper = 0, onlyMmio = 1, parkedHcr = 0;

    Fresh(stuck ? "0116 OHCI HCR timeout" : "0116 OHCI HCR window");
    Host.PumpPeriodMs = Host.WakeLateMs = 10;
    R.HcrBusyReads = 1;
    R.HcrStuck = stuck;
    R.StartTrace = 1;
    R.RegCostUs = 2;
    MeasureStartDma = 1;
    FhTraceStart();
    CHECK(DoStart() == (stuck ? RDCU_E_IO : RDCU_OK), "OHCI HCR outcome");
    for (i = 0; (call = FhTraceAt(i)) != NULL; i++) {
        if (call->Service == FH_SVC_REG_WRITE32 &&
            (volatile UCHAR *)call->Base + call->Offset == Space + OR_CMDSTATUS &&
            call->Value == CS_HCR) {
            hcr = 1;
            continue;
        }
        if (!hcr && call->Service == FH_SVC_DMA_ALLOC)
            allocations++;
        if (hcr && !clear && !oper) {
            if (call->Service == FH_SVC_STALL)
                resetStall += OHCI_HCR_STALL_US;
            if (call->Service == FH_SVC_SLEEP)
                parkedHcr = 1;
            if (call->Service == FH_SVC_REG_READ32 &&
                (volatile UCHAR *)call->Base + call->Offset == Space + OR_CMDSTATUS &&
                !(call->Value & CS_HCR)) {
                clearAt = call->TimeUs;
                clear = 1;
                continue;
            }
        }
        if (clear && !oper) {
            if (call->Service == FH_SVC_REG_WRITE32 &&
                (volatile UCHAR *)call->Base + call->Offset == Space + OR_CONTROL &&
                (call->Value & CTL_HCFS_MASK) == CTL_HCFS_OPER) {
                timeUs = call->TimeUs - clearAt;
                oper = 1;
            }
            if (call->Service != FH_SVC_REG_READ32 && call->Service != FH_SVC_REG_WRITE32)
                onlyMmio = 0;
        }
    }
    CHECK(FhTraceDropped() == 0, "OHCI reset trace is complete");
    if (stuck) {
        CHECK(!clear && !oper && FhStartPeak.StallUs == OHCI_HCR_WAIT_US &&
              Host.Parks == 0, "OHCI HCR timeout uses exactly its stall budget");
        CHECK(R.HaltWrite && !Hc->DmaKept, "OHCI HCR timeout cleanup proves reset");
    } else {
        CHECK(!parkedHcr && resetStall == OHCI_HCR_STALL_US, "OHCI HCR poll never parks");
        CHECK(allocations == 2 && onlyMmio && oper && timeUs > 0 && timeUs <= 2000,
              "OHCI HCR allocations precede reset and its operational window is register only");
        CHECK(FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US &&
              FhStartPeak.BytesZeroed == OHCI_HCCA_SIZE +
                  (OHCI_HEAD_EDS + USB_SCHED_NODES) * OHCI_ED_SIZE &&
              FhStartPeak.BytesZeroed <= RDCU_ZERO_PIECE_PAGES * USB_PAGE_SIZE &&
              FhStartPeak.MetadataOps == 5 &&
              FhStartPeak.StallUs + FhStartPeak.MetadataOps +
                  FhStartPeak.BytesZeroed / 32 <= 2000,
              "OHCI admitted start fits the segment caps");
        CHECK(Stop(), "OHCI window case stops");
    }
    Finish();
    CHECK(FhDmaLive == 0, "OHCI reset case releases all DMA");
    Destroy();
    NoViolation();
}

/* The two ownership polls use the same register with opposite senses.
   Use an exact clock first so changing either end by one poll is visible. */
static void TestStartOwnership(int offered, int late, int cancel)
{
    const FH_SERVICE_CALL *call;
    RDCU_U32 begin = 0, end = 0, cap;
    unsigned i;
    int requested = 0, masked = 0, writesSafe = 1, sawLog = 0, startedReset = 0;
    int sleeps = 0;

    Fresh(offered ? "0116 OHCI firmware request" : "0116 OHCI SMM handoff");
    Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
    Host.PumpPeriodMs = 10;
    Host.WakeLateMs = late ? 10 : 0;
    FhClockStep = late ? 4 : 1;
    Start.ClockResolutionMs = FhClockStep;
    Hc->Bios.Offered = (UCHAR)offered;
    R.Control = offered ? CTL_HCFS_OPER : CTL_IR;
    R.PowerDescriptor = 0xff000002UL;
    Host.CancelAtSleep = cancel ? 2 : 0;
    R.StartTrace = 1;
    FhTraceStart();
    CHECK(DoStart() == (cancel ? RDCU_E_CANCELLED : RDCU_OK),
          offered && !late && !cancel ? "OHCI firmware timeout continues" :
          "OHCI ownership timeout continues and cancellation aborts");
    for (i = 0; (call = FhTraceAt(i)) != NULL; i++) {
        if (call->Service == FH_SVC_LOG_LINE && requested && !startedReset)
            sawLog = 1;
        if (call->Service == FH_SVC_SLEEP)
            sleeps++;
        if (cancel && sleeps >= 2 &&
            (call->Service == FH_SVC_CTL_STEP || call->Service == FH_SVC_DMA_ALLOC))
            writesSafe = 0;
        if (call->Service != FH_SVC_REG_WRITE32)
            continue;
        if ((volatile UCHAR *)call->Base + call->Offset == Space + OR_CMDSTATUS &&
            call->Value == CS_OCR && !requested) {
            begin = call->TimeUs;
            requested = 1;
            continue;
        }
        if (!requested)
            continue;
        if ((volatile UCHAR *)call->Base + call->Offset == Space + OR_CMDSTATUS &&
            call->Value == CS_HCR)
            startedReset = 1;
        if ((volatile UCHAR *)call->Base + call->Offset == Space + OR_INTDISABLE && !masked) {
            end = call->TimeUs;
            masked = 1;
        }
        if (cancel &&
            !(((volatile UCHAR *)call->Base + call->Offset == Space + OR_INTDISABLE &&
               call->Value == INT_MIE) ||
              ((volatile UCHAR *)call->Base + call->Offset == Space + OR_CONTROL &&
               call->Value == CTL_HCFS_RESET)))
            writesSafe = 0;
    }
    CHECK(FhTraceDropped() == 0 && requested && masked, "OHCI ownership trace is complete");
    if (cancel) {
        CHECK(Host.Parks == 1 && end - begin == 1000 && writesSafe && R.HcrStep == 0 &&
              FhStalls == 0, offered ? "OHCI firmware cancel permits only cleanup writes" :
                        "OHCI SMM cancel permits only cleanup writes");
    } else {
        cap = offered ? OHCI_FIRMWARE_WAIT_MS : OHCI_SMM_WAIT_MS;
        CHECK(end - begin >= cap * 1000 &&
              end - begin <= (cap + (late ? Start.ClockResolutionMs + 1 + Host.WakeLateMs : 0)) * 1000,
              late ? "OHCI ownership deadline permits a late wake" :
              offered ? "OHCI firmware request reaches its declared deadline" :
                        "OHCI SMM handoff reaches its declared deadline");
        if (offered && !late)
            CHECK(Host.Parks >= cap && FhStartPeak.StallUs == 0,
                  "OHCI firmware request parks between reads");
        else
            CHECK(Host.Parks >= cap / (1 + Host.WakeLateMs) && FhStartPeak.StallUs == 0,
                  "OHCI ownership poll parks between reads");
        CHECK(sawLog, "OHCI ownership timeout reports a log");
        cap += (offered ? OHCI_RESET_SLEEP_MS : 0) + OHCI_OPER_SLEEP_MS +
               (R.PowerDescriptor >> 24) * OHCI_POWER_UNIT_MS;
        cap += (late ? Start.ClockResolutionMs + 1 + Host.WakeLateMs * (offered ? 4 : 3) : 0);
        CHECK(RdcuSvcClockMs() <= cap, "OHCI start fits the combined wait budget");
        CHECK(Stop(), "OHCI ownership case stops");
    }
    Finish();
    Destroy();
    NoViolation();
}

/* Deferred context. Protect the fixture against an unbounded ownership wait. */
static void BoundFrozenOwnership(RDCU_HOST *host, void *context)
{
    (void)context;
    if (host->Sleeps > 4227) {
        CHECK(0, "OHCI frozen ownership poll exceeded its bound");
        exit(1);
    }
}

/* Work context. Exercise each sense of the ownership wait on a fixed sample. */
static void TestFrozenOwnership(int offered)
{
    int result;
    ULONG logLevel = UsbDebugLevel;

    Fresh(offered ? "fixed OHCI firmware request" : "fixed OHCI SMM handoff");
    Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
    Host.WaitHook = BoundFrozenOwnership;
    Hc->Bios.Offered = (UCHAR)offered;
    R.Control = offered ? CTL_HCFS_OPER : CTL_IR;
    R.PowerDescriptor = 0xff000002UL;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = 0;
    FhClockFrozen = 1;
    result = DoStart();
    CHECK(result == RDCU_OK && FhStalls == 320 && FhLogLines == 1 &&
          !strcmp(FhLogLast, "start.reg.poll.cap") && !Hc->Bios.Offered,
          "OHCI frozen ownership times out and start continues");
    FhClockFrozen = 0;
    UsbDebugLevel = logLevel;
    CHECK(Stop(), "OHCI frozen-clock ownership case stops");
    Finish();
    Destroy();
    NoViolation();
}

static void TestWindowsOwnership(void)
{
    RDCU_U32 total;

    Fresh("OHCI healthy start ownership timing");
    Start.Caps = RDCU_CAP_WORK_THREAD | RDCU_CAP_INTX_OWNED;
    Start.ClockResolutionMs = FhClockStep = Host.SleepGuardMs = 10;
    R.Control = CTL_IR;
    R.OwnershipDelayUs = 1000;
    Start.Size = sizeof(Start) - 4;
    CHECK(DoStart() == RDCU_E_PARAM && FhStalls == 0 && Host.Sleeps == 0,
          "OHCI rejects a short start before waiting");
    Start.Size = sizeof(Start);
    CHECK(DoStart() == RDCU_OK, "healthy OHCI starts");
    total = FhWallUs();
    printf("OHCI ownership %lu/%d, total %lu/%d\n",
           R.OwnershipElapsed, R.OwnershipSleeps, total, Host.Sleeps);
    CHECK(R.OwnershipElapsed == 1000 && R.OwnershipSleeps == 0,
          "OHCI Windows handoff uses the bounded stall before sleeping");
    CHECK(total == 20000 && Host.Sleeps == 1, "OHCI start accounts for every sleep");
    R.OwnershipDelayUs = 0;
    CHECK(Stop(), "healthy start stops");
    Finish();
    Destroy();
    NoViolation();
}

/* Work context, on the first HCR stall. */
static void CancelStartHcr(RDCU_U32 us, void *context)
{
    (void)us;
    (void)context;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    R.HaltNever = 1;   /* the cleanup cannot prove the halt */
}

static void TestStartCleanup(void)
{
    const FH_SERVICE_CALL *call;
    unsigned i;
    int cancelled = 0, masked = 0, readback = 0, writesSafe = 1;

    Fresh("0116 OHCI cancelled HCR with an unproved halt");
    R.StartTrace = 1;
    R.HcrBusyReads = 1;
    Host.PumpPeriodMs = 10;
    FhStallHook = CancelStartHcr;
    FhTraceStart();
    CHECK(DoStart() == RDCU_E_CANCELLED, "OHCI HCR honors cancel during the stall poll");
    for (i = 0; (call = FhTraceAt(i)) != NULL; i++) {
        if (call->Service == FH_SVC_STALL)
            cancelled = 1;
        if (!cancelled)
            continue;
        if (call->Service == FH_SVC_REG_WRITE32) {
            if ((volatile UCHAR *)call->Base + call->Offset == Space + OR_INTDISABLE &&
                call->Value == INT_MIE)
                masked = 1;
            else if ((volatile UCHAR *)call->Base + call->Offset != Space + OR_CONTROL ||
                     call->Value != CTL_HCFS_RESET)
                writesSafe = 0;
        }
        if (masked && call->Service == FH_SVC_REG_READ32 &&
            (volatile UCHAR *)call->Base + call->Offset == Space + OR_INTENABLE)
            readback = 1;
    }
    CHECK(FhTraceDropped() == 0 && masked && readback && writesSafe,
          "OHCI failed start masks and reads back before the halt");
    CHECK(Host.Parks == 0 && Host.Sleeps == 0 &&
          FhStartPeak.StallUs == OHCI_HCR_STALL_US + 50000UL,
          "OHCI failed start cleanup uses the bounded stop stalls");
    CHECK(Hc->DmaKept && Host.DmaKept == 1,
          "OHCI failed start retention reaches the DMA owner");
    Finish();
    CHECK(FhDmaLive == 2 && Host.DmaKept == 1, "OHCI failed halt retains both DMA pages");
    Destroy();
    NoViolation();
}

/* The non-polling sleeps are the USBRESET bus delay, operational settle
   and port power. Exercise the maximum power delay and each cancel site. */
static void TestStartFixedSleeps(int cancelAt)
{
    const FH_SERVICE_CALL *call;
    RDCU_U32 delay[3], ms;
    unsigned i;
    int sleeps = 0, safe = 1;

    Fresh("0116 OHCI fixed start sleeps");
    R.StartTrace = 1;
    R.Control = CTL_HCFS_OPER;
    R.PowerDescriptor = 0xFF000002UL;
    Host.PumpPeriodMs = Host.WakeLateMs = 10;
    Host.CancelAtSleep = cancelAt;
    delay[0] = OHCI_RESET_SLEEP_MS;
    delay[1] = OHCI_OPER_SLEEP_MS;
    delay[2] = 255 * OHCI_POWER_UNIT_MS;
    FhTraceStart();
    CHECK(DoStart() == (cancelAt ? RDCU_E_CANCELLED : RDCU_OK), "OHCI fixed sleep outcome");
    for (i = 0; (call = FhTraceAt(i)) != NULL; i++) {
        if (call->Service == FH_SVC_SLEEP)
            sleeps++;
        if (cancelAt && sleeps >= cancelAt && call->Service == FH_SVC_REG_WRITE32 &&
            !(((volatile UCHAR *)call->Base + call->Offset == Space + OR_INTDISABLE &&
               call->Value == INT_MIE) ||
              ((volatile UCHAR *)call->Base + call->Offset == Space + OR_CONTROL &&
               call->Value == CTL_HCFS_RESET)))
            safe = 0;
    }
    CHECK(FhTraceDropped() == 0 && safe, "OHCI fixed-sleep cancel permits only cleanup writes");
    CHECK(sleeps == (cancelAt ? cancelAt : 3), "OHCI fixed sleeps occur in order");
    ms = 0;
    for (i = 0; i < (unsigned)(cancelAt ? cancelAt - 1 : 3); i++)
        ms += delay[i] + Host.WakeLateMs;
    CHECK(RdcuSvcClockMs() == ms, "OHCI fixed sleeps consume the declared budget and wake delay");
    if (!cancelAt)
        CHECK(Stop(), "OHCI fixed sleep case stops");
    Finish();
    CHECK(FhDmaLive == 0, "OHCI fixed sleep case releases DMA");
    Destroy();
    NoViolation();
}

static void TestDmaNeed(void)
{
    RDCU_DMA_NEED need;
    unsigned shortBy;
    int reads;

    for (shortBy = 0; shortBy <= 1; shortBy++) {
        Fresh(shortBy ? "0116 OHCI undersized DMA range" : "0116 OHCI exact DMA range");
        CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && !need.Exact &&
              need.Base == 2 && need.PerDevice == 33 && need.PerBulkPipe == 1 &&
              need.PerIntPipe == 1 && need.Align == 0x10000UL &&
              need.Boundary == 0x10000UL && need.Margin == 2 && R.Reads == 0 && R.Writes == 0,
              "OHCI before start publishes its two DMA page classes");
        FhDmaFailAt = (int)(need.Base + 1 - shortBy);
        CHECK(DoStart() == (shortBy ? RDCU_E_NOMEM : RDCU_OK), "OHCI Base admits exactly the start");
        if (!shortBy) {
            CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && need.Exact,
                  "OHCI after start publishes exact DMA need");
            R.DeadRevision = 1;
            CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_E_GONE,
                  "OHCI DMA query detects a disappeared controller");
            reads = R.Reads;
            CTL_HC(Ctl)->Sleeping = USB_SLEEP_KEPT;
            CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && need.Exact && R.Reads == reads,
                  "OHCI DMA sizing skips MMIO during retained sleep");
            CTL_HC(Ctl)->Sleeping = 0;
            R.DeadRevision = 0;
            CHECK(Stop(), "OHCI DMA sizing case stops");
            reads = R.Reads;
            R.DeadRevision = 1;
            CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && R.Reads == reads,
                  "OHCI DMA sizing skips MMIO after stop");
            R.DeadRevision = 0;
        } else {
            CHECK(R.HcrStep == 0, "OHCI allocation failure precedes HCR");
        }
        Finish();
        CHECK(FhDmaLive == 0, "OHCI DMA sizing case releases allocated pages");
        Destroy();
        NoViolation();
    }
}


/* Populate both directions of every nonzero endpoint on one full-speed
   device. The fake's table has fewer slots than a full controller with
   one control page per device and its descriptor pages present. */
static void TestDmaPipeBudget(void)
{
    enum { PipeCount = 30 };
    static USB_PIPE pipes[PipeCount];
    static RDCU_HOST other;
    RDCU_DMA_NEED need = { 0 };
    RDCU_DEVADDR phys;
    void *kept, *hole, *device, *config;
    RDCU_U32 base, budget;
    unsigned i;

    Fresh("0116 OHCI DMA device and pipe budget");
    FhHostInit(&other);
    hole = RdcuSvcDmaAlloc(&other, USB_PAGE_SIZE, USB_PAGE_SIZE, USB_PAGE_SIZE, &phys);
    kept = RdcuSvcDmaAlloc(&other, USB_PAGE_SIZE, USB_PAGE_SIZE, USB_PAGE_SIZE, &phys);
    CHECK(hole != NULL && kept != NULL, "OHCI budget fixture seeds foreign DMA");
    if (hole != NULL)
        RdcuSvcDmaFree(&other, hole, USB_PAGE_SIZE);
    RdcuSvcDmaKeep(&other);
    base = FhDmaNext;
    CHECK(DoStart() == RDCU_OK && RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK,
          "OHCI budget fixture starts with a foreign kept run");
    device = RdcuSvcDmaAlloc(&Host, USB_PAGE_SIZE, USB_PAGE_SIZE, USB_PAGE_SIZE, &phys);
    config = RdcuSvcDmaAlloc(&Host, OHCI_MAX_XFER, need.Align, need.Boundary, &phys);
    CHECK(device != NULL && config != NULL, "OHCI budget covers device and long configuration runs");
    OpenEp0();
    memset(pipes, 0, sizeof(pipes));
    for (i = 0; i < PipeCount; i++) {
        pipes[i].Dev = &Dev;
        pipes[i].Endpoint = (UCHAR)(i / 2 + 1);
        pipes[i].DirIn = (UCHAR)(i % 2);
        pipes[i].Type = i % 2 ? USB_EP_INTERRUPT : USB_EP_BULK;
        pipes[i].MaxPacket = 64;
        pipes[i].Interval = 32;
        CHECK(Hc->Ops->PipeOpen(&pipes[i]) == USB_OK, "OHCI budget covers the pipe's descriptors");
        if (pipes[i].HcPriv != NULL)
            CHECK(((OED *)pipes[i].HcPriv)->NTd == OHCI_QUEUE_TDS,
                  "bulk and interrupt allocation use the published pool size");
    }
    CHECK(need.PerBulkPipe == OHCI_PIPE_DMA_PAGES(OHCI_QUEUE_TDS) &&
          need.PerIntPipe == OHCI_PIPE_DMA_PAGES(OHCI_QUEUE_TDS),
          "DMA need uses the queue pool for bulk and interrupt");
    budget = need.Base + need.PerDevice + (PipeCount / 2) *
             (need.PerBulkPipe + need.PerIntPipe) + need.Margin;
    CHECK(FhDmaNext - base <= budget * USB_PAGE_SIZE,
          "OHCI device and pipe set fits the published budget");
    CHECK(Stop(), "OHCI budget case stops");
    for (i = 0; i < PipeCount; i++)
        Hc->Ops->PipeClose(&pipes[i]);
    Hc->Ops->PipeClose(&Dev.Ep0);
    if (config != NULL)
        RdcuSvcDmaFree(&Host, config, OHCI_MAX_XFER);
    if (device != NULL)
        RdcuSvcDmaFree(&Host, device, USB_PAGE_SIZE);
    Finish();
    CHECK(FhDmaLive == 1 && other.DmaKept == 1, "OHCI release leaves the foreign run alone");
    Destroy();
    NoViolation();
}

static volatile RDCU_U32 *QueueMap(void *context, RDCU_U32 address)
{
    OED *q = context;
    int k = EdTdAt(q, address);

    return k >= 0 ? q->Td[k] : NULL;
}

static void QueueDone(void)
{
    OHCP(Hc)->Hcca[33] = QfakeOhciDone(&QueueModel);
    R.Status |= INT_WDH;
    CoDeferred();
}

static unsigned QueuePass(unsigned steps)
{
    if (((OED *)QueueModel.Context)->Kind == 0)
        return QfakeOhciEdPass(&QueueModel, steps);
    return QfakeOhciPass(&QueueModel, steps);
}

static void QueueSecondFrame(RDCU_HOST *host, void *context)
{
    (void)context;
    if (!(OHCP(Hc)->Hcca[33])) {
        CHECK(!Cox[2].HwOff && Cox[2].Marked && Cox[2].Busy,
              "late mark needs a second hardware pass");
        host->WaitHook = NULL;
    }
}

/* The frame wait precedes removal. The done wait follows it while the
 * surviving transfers are still present and the ED remains skipped. */
static void QueueLateMark(RDCU_HOST *host, void *context)
{
    USB_PIPE *pipe = context;

    if (!Cox[0].HwOff)
        return;
    host->WaitHook = QueueSecondFrame;
    CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)pipe, &CoReq[2]) == RDCU_TRUE,
          "a second mark arrives after descriptor removal");
    OHCP(Hc)->Hcca[33] = QfakeOhciDone(&QueueModel);
    R.Status |= INT_WDH;
}

static void TestQueue(int kind, int mode)
{
    USB_PIPE pipe;
    UCHAR ep[7];
    OED *q;
    RDCU_U32 next = 0;
    volatile ULONG *survivor;
    int a, b, c;
    ULONG tail;
    unsigned orders;

    Fresh("OHCI queued transfers");
    if (mode == 22)
        Start.Caps = RDCU_CAP_WORK_THREAD | RDCU_CAP_INTX_OWNED;
    CHECK(DoStart() == RDCU_OK, "queue controller started");
    memset(&Dev, 0, sizeof(Dev));
    Dev.Hc = Hc;
    Dev.Speed = USB_SPEED_FULL;
    Dev.Address = 1;
    memcpy(ep, EpBulkIn, sizeof(ep));
    if (kind == 0) {
        ep[3] = USB_EP_INTERRUPT;
        ep[6] = 1;
    } else if (kind == 1) {
        ep[2] &= 0x7f;
    }
    if (UsbOpenPipe(&Dev, &pipe, ep) != USB_OK) {
        CHECK(0, "queue pipe opened");
        Finish();
        Destroy();
        return;
    }
    q = pipe.HcPriv;
    memset(&QueueModel, 0, sizeof(QueueModel));
    QueueModel.Ed = q->Ed;
    QueueModel.Map = QueueMap;
    QueueModel.Context = q;
    CoOrderN = 0;
    CoCancelFrom = -1;
    CHECK(Hc->QueueOk, "OHCI advertises queue support");
    if (mode == 9) {
        static OED saved;
        static ULONG words[OHCI_QUEUE_TDS][TD_SIZE / sizeof(ULONG)];
        ULONG ed[4];
        int i, filled = 0;
        const int capacity = OHCI_QUEUE_TDS - 1;

        for (i = 0; i < capacity; i++) {
            if (CoSubmit(i, &pipe) != USB_OK)
                break;
            filled++;
        }
        CHECK(q->Peak == filled && q->Used <= q->NTd - 1, "peak and descriptor count match the pool");
        CHECK(filled == capacity, "queue reaches capacity with a dummy reserved");
        if (filled != capacity)
            goto close;
        saved = *q;
        memcpy(ed, q->Ed, sizeof(ed));
        for (i = 0; i < OHCI_QUEUE_TDS; i++)
            memcpy(words[i], q->Td[i], sizeof(words[i]));
        a = CoSubmit(capacity, &pipe);
        CHECK(a == USB_ERR_BUSY && !CoDone[capacity], "full queue refuses with no callback");
        if (a != USB_ERR_BUSY)
            goto close;
        CHECK(!memcmp(ed, q->Ed, sizeof(ed)) && !memcmp(&saved, q, sizeof(saved)),
              "refusal leaves ED and software state unchanged");
        for (i = 0; i < OHCI_QUEUE_TDS; i++)
            CHECK(!memcmp(words[i], q->Td[i], sizeof(words[i])), "refusal leaves every TD unchanged");
        pipe.Gate++;
        CHECK(CoSubmit(capacity, &pipe) == USB_OK && pipe.HeldHead == &Cox[capacity], "gate holds a request behind a full ED");
        pipe.Gate--;
        {
            OS_IRQL lock = HsLock(Hc);
            (void)UsbDlFeed(&pipe);
            HsUnlock(Hc, lock);
        }
        CHECK(pipe.HeldHead == &Cox[capacity] && !CoDone[capacity], "full ED re-holds the gated request");
        CHECK(QueuePass(1) == 1, "first TD frees one slot");
        QueueDone();
        CHECK(pipe.HeldHead == NULL && !CoDone[capacity], "retirement feeds the gated request");
        CHECK(QueuePass(OHCI_QUEUE_TDS) == (unsigned)capacity, "refilled ED serves the whole queue");
        QueueDone();
        CHECK(CoDone[capacity] == 1 && CoOrder[capacity - 1] < CoOrder[capacity], "gated request ends after its predecessors");
        goto close;
    }
    if (mode == 24) {
        Host.WaitHook = NULL;
        CHECK(CoSubmit(0, &pipe) == USB_OK && CoSubmit(1, &pipe) == USB_OK,
              "two requests queue before the delayed handoff");
        CHECK(QueuePass(1) == 1 && QueueModel.DoneHead != 0 && !CoDone[0],
              "A retires without a done handoff");
        QueueModel.Condition = CC_STALL;
        CHECK(QueuePass(1) == 1 && (q->Ed[2] & ED_HALTED) && !CoDone[1],
              "B stalls before its done handoff");
        CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[1]) == RDCU_TRUE,
              "mark B while both done TDs await handoff");
        (void)RdcuCtlWork(Ctl, &next);
        CoDeferred();
        CHECK(CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED && !CoDone[0] &&
              q->Used == 1 && q->Stopped && (q->Ed[0] & ED_SKIP) && (q->Ed[2] & ED_HALTED),
              "cancelling B leaves only A on the stopped ED");
        QueueDone();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && Cox[0].Actual == 64 &&
              CoDone[1] == 1, "handoff completes A without completing B again");
        CHECK(!q->Used && !q->Stopped && !(q->Ed[0] & ED_SKIP) &&
              q->Ed[2] == (q->Ed[1] | ED_CARRY),
              "last stopped handoff leaves an idle ED with carry preserved");
        CHECK(CoSubmit(2, &pipe) == USB_OK && QueuePass(1) == 1,
              "fresh submit runs after the stopped queue drains");
        QueueDone();
        CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK && Cox[2].Actual == 64,
              "fresh request completes normally");
        goto close;
    }
    if (mode == 27) {
        Host.WaitHook = NULL;
        CHECK(CoSubmit(0, &pipe) == USB_OK && CoSubmit(1, &pipe) == USB_OK &&
              CoSubmit(2, &pipe) == USB_OK, "three requests queue before the boundary halt");
        CHECK(QueuePass(1) == 1 && QueueModel.DoneHead != 0 &&
              (q->Ed[2] & ~0xFUL) == q->TdPhys[q->Chain[Cox[1].Hc[4]]],
              "predecessor awaits done handoff at the next request's first TD");
        q->Ed[2] |= ED_HALTED;
        CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[1]) == RDCU_TRUE,
              "mark the request at the halted boundary");
        (void)RdcuCtlWork(Ctl, &next);
        CoDeferred();
        CHECK(CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED &&
              !CoDone[0] && (q->Ed[2] & ED_HALTED),
              "cancel preserves the boundary halt while the predecessor awaits handoff");
        QueueDone();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO,
              "predecessor's boundary halt without a condition code fails with I/O error");
        CHECK(q->Stopped && !QueuePass(1) && !CoDone[2],
              "boundary halt leaves the remaining successor stopped");
        goto close;
    }
    if (mode == 25) {
        CHECK(CoSubmit(0, &pipe) == USB_OK && CoSubmit(1, &pipe) == USB_OK,
              "two requests queue before the code-less halt");
        q->Ed[2] |= ED_HALTED;
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO && !Cox[0].Actual,
              "halt without a condition code ends the first request with I/O error");
        CHECK(q->Stopped && (q->Ed[2] & ED_HALTED) && !QueuePass(1) && !CoDone[1],
              "halt without a code leaves the successor stopped");
        goto close;
    }
    if (mode == 26) {
        const int filled = OHCI_QUEUE_TDS - 2;

        for (a = 0; a < filled; a++)
            CHECK(CoSubmit(a, &pipe) == USB_OK, "fill the ED to the ZLP room boundary");
        CHECK(CoSubmitWithZlp(filled, &pipe, 64, 1) == USB_ERR_BUSY &&
              q->Used == filled && !CoDone[filled],
              "one free work slot cannot hold data and a ZLP");
        CHECK(QueuePass(1) == 1, "one retirement makes exactly two work slots available");
        QueueDone();
        a = CoSubmitWithZlp(filled, &pipe, 64, 1);
        CHECK(a == USB_OK && q->Used == OHCI_QUEUE_TDS - 1 && Cox[filled].Hc[5] == 2,
              "exact room admits data and a ZLP with a dummy reserved");
        if (a != USB_OK)
            goto close;
        CHECK(QueuePass(OHCI_QUEUE_TDS - 2) == OHCI_QUEUE_TDS - 2,
              "the data and all predecessors retire before the ZLP");
        QueueDone();
        CHECK(!CoDone[filled] && QueuePass(1) == 1, "the request still owes its ZLP");
        QueueDone();
        CHECK(CoDone[filled] == 1 && CoStatus[filled] == USB_OK && Cox[filled].Actual == 64,
              "ZLP completes the request without adding bytes");
        goto close;
    }
    if (mode == 21) {
        OHCP(Hc)->OutPackets = 3;
        CHECK(CoSubmit(0, &pipe) == USB_OK && QueuePass(1) == 1,
              "OUT predecessor retires before its done handoff");
        a = CoSubmitSized(1, &pipe, 256);
        CHECK(a == USB_ERR_BUSY, "parts-needing OUT waits for a nonempty queue");
        QueueDone();
        if (a != USB_ERR_BUSY)
            goto close;
        CHECK(CoDone[0] == 1 && CoSubmitSized(1, &pipe, 256) == USB_OK && q->Solo,
              "parts-needing OUT is admitted once the queue empties");
        goto close;
    }
    if (mode == 15) {
        OHCP(Hc)->OutPackets = 3;
        CHECK(CoSubmitSized(0, &pipe, 256) == USB_OK && q->Solo,
              "oversized OUT budget starts a solo transfer");
        CHECK(CoSubmit(1, &pipe) == USB_ERR_BUSY, "subsequent request waits for solo parts");
        CHECK(QueuePass(3) == 3, "first part uses the ED packet budget");
        a = CoSubmit(1, &pipe);
        CHECK(a == USB_ERR_BUSY, "retired solo part still bars a successor before handoff");
        QueueDone();
        if (a != USB_ERR_BUSY)
            goto close;
        CHECK(!CoDone[0] && QueuePass(3) == 1, "last part takes its remaining packet");
        QueueDone();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && Cox[0].Actual == 256 &&
              !q->Solo, "solo transfer completes after both parts");
        CHECK(CoSubmit(1, &pipe) == USB_OK && QueuePass(1) == 1,
              "next request runs after the solo transfer");
        QueueDone();
        goto close;
    }
    if (mode == 6)
        OHCP(Hc)->OutPackets = 3;
    if (mode == 22) {
        /* Windows admission keeps one public request active per pipe and
           delivers completions in deferred context. */
        Host.WaitHook = NULL;
        CHECK(PowerPublicSubmit(&pipe, 0, NULL) == RDCU_OK, "single public request submitted");
        QueueModel.Condition = CC_STALL;
        CHECK(QueuePass(1) == 1, "single public request stalls before handoff");
        CHECK(RdcuXferCancelOne(CoReq[0].Pipe, &CoReq[0]) == RDCU_TRUE,
              "single public request marked for cancel");
        (void)RdcuCtlWork(Ctl, &next);
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoReq[0].Status == RDCU_E_CANCELLED &&
              !q->Stopped && !(q->Ed[2] & ED_HALTED),
              "single cancel reports cancellation and leaves the ED idle");
        QueueDone();
        CHECK(PowerPublicSubmit(&pipe, 1, NULL) == RDCU_OK && QueuePass(1) == 1,
              "next single public request runs after cancellation");
        QueueDone();
        CHECK(CoDone[0] == 1 && CoDone[1] == 1 && CoReq[1].Status == RDCU_OK &&
              CoReq[1].Actual == 64, "single public requests complete once in deferred context");
        goto close;
    }
    a = CoSubmitSized(0, &pipe,
                      mode == 1 || mode == 7 || mode == 10 || mode == 11 ||
                      mode == 16 || mode == 17 || mode == 20 ? 20000 :
                      mode == 6 || mode == 8 ? 128 : 64);
    if (mode == 14) {
        QueueModel.Condition = CC_NORESPONSE;
        CHECK(a == USB_OK && QueuePass(1) == 1, "single transfer faults");
        QueueDone();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO &&
              !q->Stopped && !(q->Ed[2] & ED_HALTED), "single error leaves the ED idle");
        CHECK(CoSubmit(1, &pipe) == USB_OK && QueuePass(1) == 1,
              "next transfer runs after a single error");
        QueueDone();
        CHECK(CoDone[1] == 1 && CoStatus[1] == USB_OK, "next transfer ends normally");
        goto close;
    }
    tail = q->Ed[1];
    orders = QueueOrders;
    b = CoSubmitSized(1, &pipe, mode == 6 || mode == 12 ? 128 : 64);
    if (b == USB_OK)
        CHECK(QueueOrders == orders + 1 && QueueReadyAtOrder &&
              QueueTailAtOrder == tail && q->Ed[1] != tail,
              "append orders descriptors before publishing TailP");
    c = mode == 6 ? USB_OK : CoSubmit(2, &pipe);
    if (mode == 6) {
        CHECK(a == USB_OK && b == USB_ERR_BUSY, "OUT budget applies across the ED");
    } else {
        CHECK(a == USB_OK && b == USB_OK && c == USB_OK, "three requests accepted while first active");
        if (a != USB_OK || b != USB_OK || c != USB_OK)
            goto close;
        CHECK(q->Peak == 3 && q->Used < q->NTd, "peak records the accepted queue depth");
        if ((mode >= 17 && mode <= 19) || mode == 23) {
            int index = mode >= 19 ? 1 : 0;

            Host.WaitHook = NULL;
            if (mode == 23)
                CHECK(QueuePass(1) == 1, "predecessor retires before a middle request stalls");
            QueueModel.Condition = CC_STALL;
            CHECK(QueuePass(1) == 1 && QueueModel.DoneHead != 0 &&
                  (q->Ed[2] & ED_HALTED), "stall retires before its done handoff");
            CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[index]) == RDCU_TRUE,
                  "mark one request while a stalled TD awaits handoff");
            (void)RdcuCtlWork(Ctl, &next);
            CoDeferred();
            CHECK((q->Ed[2] & ED_HALTED) && CoDone[index] == 1 &&
                  CoStatus[index] == USB_ERR_ABORTED, "cancel repair preserves the hardware halt");
            if (mode != 19)
                CHECK(q->Stopped && (q->Ed[0] & ED_SKIP), "cancelled stall leaves survivors stopped and skipped");
            QueueDone();
            if (mode == 19)
                CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_STALL && q->Stopped,
                      "cancel behind a stall preserves the predecessor's pending status");
            if (mode == 23)
                CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && Cox[0].Actual == 64,
                      "stopped queue still harvests a retired predecessor");
            CHECK(!CoDone[2] && (index == 1 || !CoDone[1]) && !QueuePass(3),
                  "survivors stay queued and unrun after a cancelled stall");
            UsbResetPipeToggle(&pipe);
            CoDeferred();
            CHECK(CoDone[2] == 1 && CoStatus[2] == USB_ERR_ABORTED &&
                  CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED,
                  "reset aborts survivors of the cancelled stall");
        } else if (mode == 20) {
            CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[1]) == RDCU_TRUE,
                  "mark the middle request before the predecessor's short");
            (void)RdcuCtlWork(Ctl, &next);
            CoDeferred();
            QueueModel.Condition = CC_DATAUNDERRUN;
            QueueModel.Remaining = 128;
            survivor = QueueMap(q, q->Ed[2] & ~0xFUL);
            tail = q->TdPhys[q->Chain[Cox[2].Hc[4]]];
            CHECK(QueuePass(1) == 1 && (q->Ed[2] & (ED_HALTED | ED_CARRY)) ==
                  (ED_HALTED | ED_CARRY), "short retires with DATA1 carry");
            QueueDone();
            CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && Cox[0].Actual == 8064 &&
                  (q->Ed[2] & ~0xFUL) == tail, "short skips the cancelled middle request");
            CHECK(q->Ed[2] & ED_CARRY, "short repair preserves the ED toggle carry");
            CHECK(survivor != NULL && !survivor[TD_OWN] && QueuePass(2) == 1,
                  "only the remaining successor runs after the short");
            QueueDone();
            CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK && Cox[2].Actual == 64,
                  "successor of the cancelled middle request completes");
        } else if (mode == 16) {
            ULONG start = RdcuSvcClockMs();
            ULONG elapsed;

            Host.WaitHook = NULL;
            CHECK(QueuePass(1) == 1 && QueueModel.DoneHead != 0, "retired TD handoff is delayed");
            survivor = QueueMap(q, QueueModel.DoneHead);
            CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[0]) == RDCU_TRUE,
                  "request with a deferred done handoff marked");
            (void)RdcuCtlWork(Ctl, &next);
            elapsed = RdcuSvcClockMs() - start;
            CoDeferred();
            CHECK(elapsed >= 12 && elapsed <= 14 && CoDone[0] == 1 &&
                  survivor != NULL && survivor[TD_OWN],
                  "done wait expires within its clock bound and preserves the late TD");
            CHECK(QueuePass(3) == 2, "survivors run after the done wait expires");
            QueueDone();
            CHECK(survivor != NULL && !survivor[TD_OWN], "late handoff releases the retired TD");
        } else if (mode == 11) {
            int sleeps = Host.Sleeps;

            CHECK(QueuePass(1) == 1 && QueueModel.DoneHead != 0, "first TD waits on the done queue");
            Host.WaitHook = QueueLateMark;
            Host.WaitHookContext = &pipe;
            CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[0]) == RDCU_TRUE,
                  "partially retired request marked");
            (void)RdcuCtlWork(Ctl, &next);
            CoDeferred();
            CHECK(Host.WaitHook == NULL && Host.Sleeps == sleeps + 3 && CoDone[0] == 1,
                  "done wait returns retired TDs before the second frame wait");
            Host.WaitHook = NULL;
            CHECK(CoDone[2] == 1 && CoStatus[2] == USB_ERR_ABORTED && QueuePass(3) == 1,
                  "second pass removes the late mark and leaves the unmarked request");
        } else if (mode == 0) {
            CHECK(QueuePass(2) == 2, "one pass retires A and B before polling");
            survivor = QueueMap(q, QueueModel.DoneHead);
            CoDeferred();
            CHECK(!CoDone[0] && !CoDone[1] && q->Used == 3 &&
                  survivor != NULL && survivor[TD_OWN],
                  "poll waits for ownership to return through the done queue");
            QueueDone();
            CHECK(CoDone[0] == 1 && CoDone[1] == 1 && !CoDone[2] &&
                  CoOrder[0] < CoOrder[1] && CoStatus[0] == USB_OK && CoStatus[1] == USB_OK &&
                  Cox[0].Actual == 64 && Cox[1].Actual == 64,
                  "poll takes crossed boundaries in order");
            CHECK(QueuePass(2) == 1, "C runs after the poll");
        } else if (mode == 1 || mode == 7 || mode == 10) {
            if (mode == 10)
                CHECK(QueuePass(1) == 1, "first TD completes before a middle short");
            if (mode == 7)
                CHECK(QueuePass(2) == 2, "first two TDs complete before rounded short");
            QueueModel.Condition = CC_DATAUNDERRUN;
            QueueModel.Remaining = 8;
            CHECK(QueuePass(1) == 1, "device sends a short packet");
            if (mode != 7)
                CHECK(!QueuePass(1) && !QueueModel.BulkFilled, "halt drains the bulk latch");
            QueueDone();
            CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK &&
                  Cox[0].Actual == (mode == 1 ? 8184UL : mode == 10 ? 16376UL : 19992UL), "short returns the bytes received");
            survivor = QueueMap(q, Cox[1].Hc[0]);
            CHECK(survivor != NULL && survivor[TD_OWN], "short preserves ownership of later TDs");
            CHECK(QueuePass(3) == 2, "bulk list continues after the short");
        } else if (mode == 2 || mode == 3 || mode == 8 || mode == 12 || mode == 13) {
            int index = mode == 13 ? 2 : mode == 2 || mode == 12 ? 1 : 0;
            if (mode == 12) {
                Host.WaitHook = NULL; /* leave A for the cancel's done walk */
                CHECK(QueuePass(2) == 2, "HeadP reaches the middle transfer while A awaits its handoff");
                OHCP(Hc)->Hcca[33] = QfakeOhciDone(&QueueModel);
                R.Status |= INT_WDH;
            }
            if (mode == 8)
                CHECK(QueuePass(1) == 1, "oldest OUT TD makes one packet of progress");
            QueueModel.BulkFilled = 0;
            CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[index]) == RDCU_TRUE,
                  "queued request marked alone");
            (void)RdcuCtlWork(Ctl, &next);
            CoDeferred();
            CHECK(CoDone[index] == 1 && CoStatus[index] == USB_ERR_ABORTED &&
                  (mode == 12 || index == 0 || !CoDone[0]) &&
                  (index == 1 || !CoDone[1]) && (index == 2 || !CoDone[2]),
                  "cancel ends only its marked request");
            if (mode == 8 || mode == 12)
                CHECK((q->Ed[2] & ED_CARRY) == (mode == 8 ? (ULONG)ED_CARRY : 0UL),
                      "cancel preserves the part-done TD toggle");
            CHECK(QueuePass(3) == (mode == 12 ? 1U : 2U), "bulk list resumes across cancel repair");
        } else {
            QueueModel.Condition = mode == 4 ? CC_STALL : CC_NORESPONSE;
            CHECK(QueuePass(1) == 1, "oldest request faults");
            QueueDone();
            CHECK(CoDone[0] == 1 && CoStatus[0] == (mode == 4 ? USB_ERR_STALL : USB_ERR_IO),
                  "oldest ends with its hardware status");
            if (mode == 4) {
                CHECK(!QueuePass(4) && !CoDone[1] && !CoDone[2], "fault leaves successors halted");
                CHECK(CoSubmit(3, &pipe) == USB_OK && !QueuePass(4) && !CoDone[3],
                      "a request appended behind a stall remains unrun");
                UsbResetPipeToggle(&pipe);
                CoDeferred();
                CHECK(CoDone[1] == 1 && CoDone[2] == 1 && CoDone[3] == 1 &&
                      CoStatus[1] == USB_ERR_ABORTED && CoStatus[2] == USB_ERR_ABORTED &&
                      CoStatus[3] == USB_ERR_ABORTED, "reset aborts the remaining queue");
                CHECK(!(q->Ed[2] & ED_CARRY) && CoSubmit(3, &pipe) == USB_OK &&
                      QueuePass(1) == 1 && (q->Ed[2] & ED_CARRY),
                      "the first packet after reset starts at DATA0");
            } else {
                CHECK(CoSubmit(3, &pipe) == USB_OK, "stopped queue accepts a new request");
                CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[2]) == RDCU_TRUE,
                      "mark a stopped successor");
                (void)RdcuCtlWork(Ctl, &next);
                CoDeferred();
                CHECK(CoDone[2] == 1 && q->Stopped && !QueuePass(4) && !CoDone[1] && !CoDone[3],
                      "partial cancel leaves the queue stopped");
                for (a = 1; a <= 3; a += 2)
                    CHECK(RdcuXferCancelOne((RDCU_PIPE *)(void *)&pipe, &CoReq[a]) == RDCU_TRUE,
                          "mark the rest of the stopped queue");
                (void)RdcuCtlWork(Ctl, &next);
                CoDeferred();
                CHECK(CoDone[1] == 1 && CoDone[3] == 1 && !(q->Ed[2] & ED_HALTED),
                      "empty cancel leaves an idle ED");
                CHECK(CoSubmit(1, &pipe) == USB_OK && QueuePass(1) == 1,
                      "empty cancel permits the next transfer");
            }
        }
        QueueDone();
        if (mode == 1 || mode == 7 || mode == 10)
            CHECK(CoDone[1] == 1 && CoStatus[1] == USB_OK && Cox[1].Actual == 64 &&
                  CoOrder[0] < CoOrder[1] && CoOrder[1] < CoOrder[2],
                  "both successors finish in order after the short");
        if (mode < 4 || mode == 7 || mode == 8 || mode == 10 || mode == 12 || mode == 16)
            CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK && Cox[2].Actual == 64,
                  "last successor completes once with its bytes");
    }
close:
    QueueModel.Ed = NULL;
    UsbCancelPipe(&pipe);
    CoDeferred();
    UsbClosePipe(&pipe);
    CHECK(Stop(), "queue controller stopped");
    Finish();
    Destroy();
    NoViolation();
}

static void TestQueuePower(int stop)
{
    USB_DEV *dev;
    USB_PIPE pipe;
    OED *q;

    Fresh(stop ? "OHCI queued stop" : "OHCI queued suspend and resume");
    CHECK(DoStart() == RDCU_OK, "controller started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    CHECK(UsbOpenPipe(dev, &pipe, EpBulkIn) == USB_OK, "bulk pipe open");
    q = pipe.HcPriv;
    memset(&QueueModel, 0, sizeof(QueueModel));
    QueueModel.Ed = q->Ed;
    QueueModel.Map = QueueMap;
    QueueModel.Context = q;
    CoOrderN = 0;
    CHECK(PowerPublicSubmit(&pipe, 0, NULL) == RDCU_OK &&
          PowerPublicSubmit(&pipe, 1, NULL) == RDCU_OK, "requests on hardware before power change");
    if (stop) {
        int sleeps = Host.Sleeps;
        int writes;

        CHECK(PowerPublicSubmit(&pipe, 2, NULL) == RDCU_OK, "third request reaches hardware");
        writes = R.Writes;
        Host.Cancel = RDCU_CANCEL_STOPPING;
        CHECK(RdcuXferCancel(CoReq[0].Pipe) == RDCU_E_CANCELLED &&
              Host.Sleeps == sleeps && R.Writes == writes && q->Used == 3,
              "cancel word leaves the ED untouched and performs no wait");
        QueueModel.Ed = NULL;
        CHECK(Stop(), "stop halts the queued ED");
        Finish();
        CHECK(CoDone[0] == 1 && CoDone[1] == 1 && CoDone[2] == 1 && !Host.KeptCount,
              "stop completes each queued request once");
    } else {
        CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspend preserves live requests");
        CHECK(PowerPublicSubmit(&pipe, 2, NULL) == RDCU_OK && pipe.HeldHead != NULL &&
              pipe.HeldHead->Req == &CoReq[2] && q->Used == 2,
              "request accepted in sleep is held");
        CHECK(RdcuXferCancelOne(CoReq[1].Pipe, &CoReq[1]) == RDCU_TRUE,
              "cancel raced the suspended queue");
        CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resume reopens admission");
        {
            RDCU_U32 next = 0;
            (void)RdcuCtlWork(Ctl, &next);
        }
        CoDeferred();
        CHECK(CoDone[1] == 1 && CoReq[1].Status == RDCU_E_CANCELLED &&
              !CoDone[0] && !CoDone[2], "cancel leaves the running and held requests");
        CHECK(QueuePass(3) == 2, "resume gives held requests after the live queue");
        QueueDone();
        CHECK(CoDone[0] == 1 && CoDone[2] == 1 && CoOrder[0] < CoOrder[2],
              "resume completes survivors in order");
        QueueModel.Ed = NULL;
        UsbClosePipe(&pipe);
        CHECK(Stop(), "queue controller stopped");
        Finish();
    }
    Destroy();
    NoViolation();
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
        RdcuCtlDeferred(Ctl);
        StormIn = 0;
    }
    FhCtlUnlockHook = StormUnlock;
}

static void StormWait(RDCU_HOST *host, void *context)
{
    R.Reg[OR_FMNUMBER / 4] = (R.Reg[OR_FMNUMBER / 4] + 100) & 0xFFFF;
    StormUnlock(host, context);
}

/* A cancel of two queued isochronous requests with polls inside it. Ended:
   the first one retired in full (1) or short (2) before the cancel, not yet
   polled, and 3 and 4 the same with no poll inside the cancel at all. */
static void TestIsoCancelStorm(int in, int ended)
{
    int quiet = ended > 2;
    UCHAR ep[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    USB_ISO_PACKET packets[2][4];
    USB_XFER x[2];
    USB_PIPE pipe;
    USB_DEV *dev;
    OISO *iso;
    ULONG i, k, want = 4 * 64;

    if (quiet) {
        ended -= 2;
    }
    Fresh("OHCI isochronous cancel with deferred polls inside it");
    CHECK(DoStart() == RDCU_OK, "started");
    dev = HsDev(Hc, 0);
    dev->Hc = Hc;
    dev->InUse = 1;
    dev->Ep0.Dev = dev;
    dev->Speed = USB_SPEED_FULL;
    ep[2] = (UCHAR)(in ? 0x84 : 0x04);
    CHECK(UsbOpenPipe(dev, &pipe, ep) == USB_OK, "opened isochronous pipe");
    iso = (OISO *)pipe.HcPriv;
    R.FrameFreeze = 1;
    R.Reg[OR_FMNUMBER / 4] = 100;
    for (i = 0; i < 2; i++) {
        PowerIsoRequest(&x[i], &pipe, packets[i]);
        x[i].DirIn = (UCHAR)in;
        x[i].IsoCount = 4;
        for (k = 1; k < 4; k++) {
            packets[i][k].Offset = k * 64;
            packets[i][k].Length = 64;
        }
        CHECK(UsbSubmit(&x[i]) == USB_OK && x[i].Hc[3] == 1, "queued on one ITD");
    }
    if (ended) {
        ULONG *t = OISO_TD(iso)[x[0].Hc[1]];

        t[0] &= 0x0FFFFFFFUL;
        t[4] = in ? 64UL | (64UL << 16) : 0;
        t[5] = in ? 64UL | ((ended == 2 ? (9UL << 12) | 48UL : 64UL) << 16) : 0;
        iso->Q.Ed[2] = OISO_PHYS(iso)[x[1].Hc[1]];
        want -= (in && ended == 2) ? 16 : 0;
    }
    /* past both requests' frames, where only the ED's head tells them apart */
    R.Reg[OR_FMNUMBER / 4] = x[1].IsoFrame + 10;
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
    CHECK((StormPolls != 0) == !quiet && pipe.Cur == NULL && !x[0].Busy && !x[1].Busy, "polls ran and each request ended");
    if (ended) {
        CHECK(x[0].Status == USB_OK && x[0].Actual == want,
              "one that ended before the cancel keeps its status and length");
    } else {
        CHECK(x[0].Status == USB_ERR_ABORTED && x[0].Actual == 0, "a cancelled request is never reported as moved");
    }
    CHECK(x[1].Status == USB_ERR_ABORTED && x[1].Actual == 0, "nor is the one behind it");
    UsbClosePipe(&pipe);
    R.Reg[OR_DONEHEAD / 4] = 0;
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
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
    static UCHAR page[USB_PAGE_SIZE];
    int i;
    int n = type == USB_EP_CONTROL ? 1 : 2;

    Fresh("OHCI queue cancel with deferred polls inside it");
    CHECK(DoStart() == RDCU_OK, "started");
    d = HsDev(Hc, 0);
    d->Hc = Hc;
    d->InUse = 1;
    d->Index = 0;
    d->Speed = USB_SPEED_FULL;
    d->Ep0.Dev = d;
    d->Ep0.MaxPacket = 8;
    d->Ep0.Type = USB_EP_CONTROL;
    ep[2] = (UCHAR)(in ? 0x81 : 0x01);
    ep[3] = type;
    if (type == USB_EP_CONTROL) {
        p = &d->Ep0;
        p->DirIn = (UCHAR)in;
        d->Page = page;
        d->PagePhys = 0x00200000UL;
        CHECK(Hc->Ops->PipeOpen(p) == USB_OK, "opened the default pipe");
        p->Opened = 1;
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
    d->Page = NULL;
    CHECK(Stop() == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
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
    static const UCHAR EpInt[7] = { 7, 5, 0x83, 3, 8, 0, 8 };
    static const UCHAR EpIso[7] = { 7, 5, 0x84, 1, 64, 0, 1 };
    const UCHAR *eps[3];
    int e, kind, n;

    eps[0] = EpBulkIn;
    eps[1] = EpInt;
    eps[2] = EpIso;
    for (n = 1; n <= 64; n++) {
        int reached = 0;
        for (kind = 0; kind < 2; kind++) {
            RDCU_STATUS s;

            Fresh("each allocation of the start failing");
            if (kind) {
                FhDmaFailAt = n;
            } else {
                FhMemFailAt = n;
            }
            s = DoStart();
            reached += (kind ? FhDmaFailAt : FhMemFailAt) == 0;
            FhDmaFailAt = FhMemFailAt = 0;
            if (s == RDCU_OK) {
                (void)Stop();
            }
            Finish();
            Destroy();
            CHECK(FhMemLive == 0 && FhDmaLive == 0, "a start that failed left nothing");
        }
        if (reached == 0) {
            break;
        }
    }
    CHECK(n > 1 && n <= 64, "the start's allocations were reached");
    for (e = 0; e < 3; e++) {
        for (kind = 0; kind < 2; kind++) {
            Fresh("each allocation of a pipe's open failing");
            CHECK(DoStart() == RDCU_OK, "started");
            OpenEp0();
            for (n = 1; n <= 1200 && OpenArmed(&Dev, eps[e], kind, n); n++) {
            }
            CHECK(n <= 1200, "the sweep ended");
            Hc->Ops->PipeClose(&Dev.Ep0);
            (void)Stop();
            Finish();
            Destroy();
            CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every page back");
        }
    }
    NoViolation();
}

int main(void)
{
    TestAllocSweep();
    TestQueue(2, 0);
    TestQueue(1, 0);
    TestQueue(0, 0);
    TestQueue(2, 1);
    TestQueue(2, 2);
    TestQueue(2, 3);
    TestQueue(2, 4);
    TestQueue(2, 5);
    TestQueue(1, 6);
    TestQueue(2, 7);
    TestQueue(1, 8);
    TestQueue(2, 9);
    TestQueue(2, 10);
    TestQueue(2, 11);
    TestQueue(1, 12);
    TestQueue(2, 13);
    TestQueue(2, 14);
    TestQueue(1, 15);
    TestQueue(2, 16);
    TestQueue(2, 17);
    TestQueue(2, 18);
    TestQueue(2, 19);
    TestQueue(2, 20);
    TestQueue(1, 21);
    TestQueue(2, 22);
    TestQueue(2, 23);
    TestQueue(2, 24);
    TestQueue(2, 25);
    TestQueue(1, 26);
    TestQueue(2, 27);
    TestQueuePower(0);
    TestQueuePower(1);
    TestStartResetWindow(0);
    TestStartResetWindow(1);
    TestWindowsOwnership();
    TestStartOwnership(1, 0, 0);
    TestStartOwnership(0, 0, 0);
    TestStartOwnership(1, 1, 0);
    TestStartOwnership(0, 1, 0);
    TestStartOwnership(1, 0, 1);
    TestStartOwnership(0, 0, 1);
    TestStartCleanup();
    TestStartFixedSleeps(0);
    TestStartFixedSleeps(1);
    TestStartFixedSleeps(2);
    TestStartFixedSleeps(3);
    TestDmaNeed();
    TestDmaPipeBudget();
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
    TestPowerFrame();
    TestPowerIsoPackets();
    TestIsoRing(0);
    TestIsoRing(1);
    TestIsoQueue(320);
    TestIsoQueue(2000);
    TestIsoLargeDone();
    TestIsoUnserved(0);
    TestIsoUnserved(1);
    TestIsoUnserved(2);
    TestIsoUnserved(3);
    TestIsoSecondSlot();
    TestPowerCancelledIso(0);
    TestPowerCancelledIso(1);
    TestPowerClosePipe();
    TestPowerDone(0);
    TestPowerDone(1);
    TestPowerDone(2);
    TestPowerDone(3);
    TestPowerCancelActive(0);
    TestPowerCancelActive(1);
    TestPowerDrainDeadline(0);
    TestPowerDrainDeadline(1);
    TestPowerDrainCoarseClock();
    TestPowerDrainLimit(0);
    TestPowerDrainLimit(1);
    TestPowerDrainLimit(2);
    TestPowerDrainLimit(3);
    TestPowerDrainLimit(4);
    TestPowerDrainLimit(5);
    TestPowerDrainLimit(6);
    {
        int mode;

        for (mode = 0; mode < 3; mode++) TestPowerPublicRetire(mode);
    }
    {
        int fault;

        for (fault = 0; fault < 4; fault++) TestPowerFinalProof(fault);
    }
    TestPowerMessage(0);
    TestPowerMessage(1);
    TestPowerFailedWakeIrq();
    TestPowerUnreadableMask(0, 0, RDCU_IRQ_LINE);
    TestPowerUnreadableMask(1, 0, RDCU_IRQ_LINE);
    TestPowerUnreadableMask(0, 1, RDCU_IRQ_LINE);
    TestPowerUnreadableMask(0, 0, RDCU_IRQ_MESSAGE);
    TestPowerResumeHalt();
    TestPowerLateResumeHalt();
    TestPowerHaltAfterStop();
    TestPowerHaltAdmission();
    TestPowerFailedSuspendIrq();
    TestPowerFitProof();
    TestPowerDevReset(RDCU_RESET_PORT);
    TestPowerDevReset(RDCU_RESET_CYCLE);
    TestPowerRetained(0, 0);
    TestPowerRetained(1, 0);
    TestPowerRetained(0, 1);
    {
        int fault;
        for (fault = 0; fault < 8; fault++) TestPowerFailure(fault);
    }
    TestIso();
    TestCancelStorms();
    TestCancelOne();
    TestFrozenOwnership(0);
    TestFrozenOwnership(1);
    if (Fails == 0) {
        printf("test_ohci_ct: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ohci_ct: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
