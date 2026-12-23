/*
 * test_ohci_ctm.c - the OHCI core on the host contract with a model of the
 * controller's list processing and root hub (design record 0056, step 5c's
 * rest, section 9): src/ohci/hcohci.c built with RDCU_ON_CONTRACT and
 * included here, reached through its table RdcuCoreOhci and the front over
 * the shared layer's contract build, on the fake host of the contract
 * (fakehost.c). What test_ohci_done.c and test_sched_ohci.c model on the
 * seam's fake, on the contract's: a control transfer whose wait is
 * cancelled, each sleep of section 4 cancelled in turn, the release with
 * a completion queued.
 *
 * The register model is the fake's FhRegRead and FhRegWrite, as in
 * test_ohci_ct.c: HcControl's functional state and InterruptRouting,
 * HcCommandStatus's HostControllerReset and OwnershipChangeRequest (an
 * SMM driver that answers it clears InterruptRouting; one that does not
 * answer leaves it), the interrupt status and enables, HcFmInterval as
 * after a reset; and a root hub of two ports (OpenHCI 1.0a, section
 * 7.4): HcRhDescriptorA with or without NoPowerSwitching, a port's
 * SetPortReset ending at the model's next millisecond with the port
 * enabled and PortResetStatusChange set, SetPortEnable,
 * ClearPortEnable, SetPortPower, the change bits written one to clear.
 * The list processing (sections 4.3, 6.4.4 and 7.1.4): at each virtual
 * millisecond of a wait (the fake's wait hook) the model retires every
 * TD on each control ED the core has linked, from HeadP to TailP, as a
 * device answering GET_DESCRIPTOR (device and configuration), SET_ADDRESS
 * and SET_CONFIGURATION would, each TD linked at the head of the
 * controller's done queue by NextTD; at the frame's end it writes the
 * done queue to HccaDoneHead only while WritebackDoneHead is clear, then
 * sets it; then the controller's deferred run is made. The model holds
 * the control list's answers when a case says so, and retires a bulk or
 * interrupt ED's TDs only at a case's own call. The fake's DMA addresses
 * are not its pointers: the model reaches a TD through the core's own
 * tables (OED.Td, OED.TdPhys).
 *
 * A loop of the core that reads a register without the clock moving
 * would never end on the fake, whose clock moves only with stalls and
 * sleeps, and a sleep the cancel word ended takes no time: past 20,000
 * reads with the clock still, the model moves it by a millisecond and
 * counts a spin, so that such a loop ends and the case sees it.
 *
 * Cases: the start's five sleeps of class B (the wait for the firmware's
 * answer to a hand-back's outstanding request, the wait for an SMM
 * driver's release, the wait after USBRESET, the wait after the
 * operational state, the root hub's power-on wait), each with the cancel
 * word set inside it, stopping and gone: the start abandoned with the
 * word's answer, nothing written after the word but the failed start's
 * stop, no spin; the port reset's two sleeps cancelled the same way
 * (question 1174); the start's reset of OHC's row with the started word
 * in one hold of the lock, its three exchanged words by exchange
 * (question 1173); the class P wait for a TD's return (EdWaitBack) with
 * the cancel word set, going on to its 10 ms bound by stalls of 100 us;
 * a device enumerated through the model; a control transfer whose wait
 * the cancel word ends, its waiter gone with USB_ERR_ABORTED, the
 * transfer still accepted until the stop's retirement ends it; the
 * release with completions queued: a bulk and an interrupt transfer
 * outstanding at the stop, the bulk TD already in a done queue written
 * back, called back once each at the release, every page back.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"

#include "../../src/ohci/hcohci.c"

/* the image's list (rdcuhost.h): this core's table alone */
const RDCU_CORE *const RdcuCoreList[] = { &RdcuCoreOhci, RDCU_NULL };

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The register model ------------------------------------------------ */

#define SPIN_READS      20000

/* where the cancel word is set: inside which sleep of the start or of the
   port reset (the model's state tells it) */
#define AT_NONE         0
#define AT_OFFERED      1       /* the firmware's answer to an outstanding request */
#define AT_SMM          2       /* an SMM driver's release */
#define AT_USBRESET     3       /* after USBRESET written */
#define AT_OPER         4       /* after the operational state written */
#define AT_POWER        5       /* the root hub's power-on wait */
#define AT_RESET        6       /* port 1 signalling reset */
#define AT_RESET_DONE   7       /* port 1's reset change written clear */
#define AT_CONTROL      8       /* a control transfer held on the schedule */

static UCHAR Space[0x100];      /* the window's address; never read as memory */

static struct Regs {
    int     FrameFreeze;
    ULONG   FrameAt;
    ULONG   Control;
    ULONG   Status;
    ULONG   Enable;
    ULONG   Reg[0x40];
    ULONG   DescA;              /* HcRhDescriptorA */
    ULONG   Port[2];
    int     ResetLeft;          /* milliseconds of port 1's reset signalling left */
    int     Smm;                /* an SMM driver answers OwnershipChangeRequest */
    int     Reads, Writes;
    int     StillReads;         /* reads since the clock last moved */
    RDCU_U32 StillAt;
    int     Spins;
    int     OcrWritten;
    int     ResetWritten;       /* USBRESET written by the start */
    int     PowerWritten;       /* SetGlobalPower written */
    int     PrscCleared;        /* port 1's reset change written clear */
    int     Hold;               /* control EDs left unanswered */
    int     CancelAt;           /* AT_* */
    RDCU_U32 CancelReason;
    int     Cancelled;          /* the word set by the model */
    int     WritesAtCancel;
    int     OtherWrites;        /* writes after the word but the failed start's stop */
    int     PortWritesAfter;    /* writes of a root port after the word */
    ULONG   DoneHead;           /* the controller's HcDoneHead */
} R;

static struct RdcuHost Host;
static RDCU_CTL *Ctl;
static USB_HC *Hc;

static void StillCheck(void)
{
    RDCU_U32 now = RdcuSvcClockMs();

    if (now != R.StillAt) {
        R.StillAt = now;
        R.StillReads = 0;
        return;
    }
    if (++R.StillReads > SPIN_READS) {
        R.Spins++;
        R.StillReads = 0;
        FhSetClock(now + 1);
        R.StillAt = now + 1;
    }
}

/* Advance only elapsed running time; explicit register readings can be frozen. */
static void FrameTick(void)
{
    ULONG now = RdcuSvcClockMs();
    if (!R.FrameFreeze && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_OPER) {
        R.Reg[OR_FMNUMBER / 4] = (R.Reg[OR_FMNUMBER / 4] + now - R.FrameAt) & 0xFFFF;
    }
    R.FrameAt = now;
}

static RDCU_U32 ModelRead(volatile void *base, RDCU_U32 offset, int width)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    (void)width;
    FrameTick();
    R.Reads++;
    StillCheck();
    switch (off) {
    case OR_REVISION:
        return 0x10;
    case OR_CONTROL:
        return R.Control;
    case OR_CMDSTATUS:
        return 0;                           /* a reset ends at once */
    case OR_INTSTATUS:
        return R.Status;
    case OR_INTENABLE:
    case OR_INTDISABLE:
        return R.Enable;
    case OR_RHDESCA:
        return R.DescA;
    case 0x54:
    case 0x58:
        return R.Port[(off - 0x54) / 4];
    default:
        return R.Reg[(off / 4) & 0x3F];
    }
}

static void PortWrite(ULONG *p, ULONG v)
{
    *p &= ~(v & RH_CHANGES);
    if (v & RH_CCS) {                       /* ClearPortEnable */
        *p &= ~RH_PES;
    }
    if ((v & RH_PES) && (*p & RH_CCS)) {    /* SetPortEnable */
        *p |= RH_PES;
    }
    if ((v & RH_PRS) && (*p & RH_CCS)) {    /* SetPortReset */
        *p = (*p | RH_PRS) & ~RH_PES;
        R.ResetLeft = 1;
    }
    if (v & RH_PPS) {                       /* SetPortPower */
        *p |= RH_PPS;
    }
}

static void ModelWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    (void)width;
    FrameTick();
    R.Writes++;
    if (R.Cancelled) {
        /* the failed start's stop (OhciStop) writes these two alone */
        if (!((off == OR_INTDISABLE && value == INT_MIE) ||
              (off == OR_CONTROL && (value & CTL_HCFS_MASK) == CTL_HCFS_RESET))) {
            R.OtherWrites++;
        }
        if (off == 0x54 || off == 0x58) {
            R.PortWritesAfter++;
        }
    }
    switch (off) {
    case OR_CONTROL:
        if ((value & CTL_HCFS_MASK) == CTL_HCFS_RESET && (R.Control & CTL_HCFS_MASK) != CTL_HCFS_RESET) {
            R.ResetWritten = 1;
        }
        R.Control = value;
        break;
    case OR_CMDSTATUS:
        if (value & CS_HCR) {
            R.Control = (R.Control & CTL_IR) | 0xC0;    /* USBSUSPEND */
            R.Enable = 0;
            R.Status = 0;
        }
        if (value & CS_OCR) {
            R.OcrWritten = 1;
            if (R.Smm) {
                R.Control ^= CTL_IR;        /* taken from the firmware, or given back */
            }
        }
        break;
    case OR_INTSTATUS:
        R.Status &= ~value;
        break;
    case OR_INTENABLE:
        R.Enable |= value;
        break;
    case OR_INTDISABLE:
        R.Enable &= ~value;
        break;
    case OR_RHSTATUS:
        if (value & 0x10000) {
            R.PowerWritten = 1;
        }
        break;
    case 0x54:
    case 0x58:
        if (off == 0x54 && (value & RH_PRSC)) {
            R.PrscCleared = 1;
        }
        PortWrite(&R.Port[(off - 0x54) / 4], value);
        break;
    default:
        R.Reg[(off / 4) & 0x3F] = value;
        break;
    }
}

/* ---- The list processing ----------------------------------------------- */

static const UCHAR DevDesc[18] = {
    18, 1, 0x10, 0x01, 0, 0, 0, 8, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 0, 1
};
static const UCHAR CfgDesc[32] = {
    9, 2, 32, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 2, 0xFF, 0, 0, 0,
    7, 5, 0x81, 2, 64, 0, 0,
    7, 5, 0x82, 3, 8, 0, 8
};

static UCHAR LargeConfig[65535];
static int LargeConfiguration, ConfigTds;

/* the TD of q at device address phys, or NULL */
static ULONG *TdOf(OED *q, ULONG phys)
{
    int k = EdTdAt(q, phys);

    return k < 0 ? NULL : q->Td[k];
}

/* The controller retires the TD at q's head (condition code Cc, Left
   bytes of its buffer not moved), links it at the head of its done queue
   and moves HeadP on; an error halts the ED. FALSE when q's queue is
   empty */
static int RetireOne(OED *q, ULONG cc, ULONG left)
{
    ULONG head = q->Ed[2] & ~0xFUL;
    ULONG *t;

    if (head == (q->Ed[1] & ~0xFUL) || (q->Ed[2] & ED_HALTED)) {
        return 0;
    }
    t = TdOf(q, head);
    if (t == NULL) {
        return 0;
    }
    t[0] = (t[0] & 0x0FFFFFFFUL) | (cc << 28);
    t[1] = (left != 0 && t[1] != 0) ? t[3] + 1 - left : 0;
    q->Ed[2] = (t[2] & ~0xFUL) | (q->Ed[2] & ED_CARRY) | (cc != 0 ? ED_HALTED : 0);
    t[2] = R.DoneHead;
    R.DoneHead = head;
    return 1;
}

/* A control ED's transfer answered: its data stage given from the
   descriptors, every TD retired */
static void Answer(OED *q)
{
    USB_PIPE *p = q->Pipe;
    USB_XFER *x;
    const UCHAR *s;
    const UCHAR *data = NULL;
    ULONG n = 0;
    ULONG head;
    int stall = 0;

    if (p == NULL || (q->Ed[0] & ED_SKIP) || q->Used == 0) {
        return;
    }
    x = p->Cur;
    head = q->Ed[2] & ~0xFUL;
    if (x == NULL || head == (q->Ed[1] & ~0xFUL)) {
        return;
    }
    s = x->Setup != NULL ? x->Setup : p->Dev->Page;
    if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_DEVICE) {
        data = DevDesc;
        n = sizeof(DevDesc);
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_CONFIG) {
        data = LargeConfiguration ? LargeConfig : CfgDesc;
        n = LargeConfiguration ? sizeof(LargeConfig) : sizeof(CfgDesc);
    } else if (s[1] != USB_REQ_SET_ADDRESS && s[1] != USB_REQ_SET_CONFIGURATION) {
        stall = 1;
    }
    if (n > x->Length) {
        n = x->Length;
    }
    if (data != NULL && data != LargeConfig && x->Buf != NULL) {
        memcpy(x->Buf, data, n);
    }
    for (;;) {
        ULONG *t;
        ULONG left = 0;

        head = q->Ed[2] & ~0xFUL;
        t = TdOf(q, head);
        if (t == NULL || head == (q->Ed[1] & ~0xFUL)) {
            break;
        }
        if ((t[0] & TD_DP_IN) && t[1] != 0) {
            ULONG len = t[3] + 1 - t[1];
            ULONG offset = t[1] - x->Phys;
            ULONG give = offset < n ? n - offset : 0;

            if (give > len) {
                give = len;
            }
            left = len - give;
            if (data == LargeConfig && give != 0) {
                if (x->Length > USB_DEV_DATA_MAX) {
                    ConfigTds++;
                }
                memcpy((UCHAR *)x->Buf + offset, data + offset, give);
            }
        }
        if (stall && (t[0] & (TD_DP_IN | TD_DP_OUT)) != 0) {
            RetireOne(q, CC_STALL, 0);
            break;
        }
        if (!RetireOne(q, CC_NOERROR, left)) {
            break;
        }
    }
}

/* the frame's end: the done queue written back only while WD is clear */
static void FrameEnd(void)
{
    OHC *o = (OHC *)Hc->Priv;

    if (o->Started && R.DoneHead != 0 && !(R.Status & INT_WDH)) {
        o->Hcca[33] = R.DoneHead;
        R.DoneHead = 0;
        R.Status |= INT_WDH;
    }
}

static void Serve(void)
{
    OHC *o = (OHC *)Hc->Priv;
    OED *q;

    if (!o->Started || (R.Control & CTL_HCFS_MASK) != CTL_HCFS_OPER) {
        return;
    }
    if (!R.Hold) {
        for (q = o->Head[1].Next; q != NULL; q = q->Next) {
            Answer(q);
        }
    }
    FrameEnd();
}

/* ---- The runner -------------------------------------------------------- */

static int Run;

static void SetCancel(void)
{
    Host.Cancel = R.CancelReason;
    R.Cancelled = 1;
    R.WritesAtCancel = R.Writes;
}

/* At each virtual millisecond of a wait: the cancel word set where the
   case says; port 1's reset ended; the schedule served; the deferred run */
static void Hook(RDCU_HOST *h, void *c)
{
    (void)c;
    if (h->Cancel == RDCU_CANCEL_NONE && !R.Cancelled) {
        int at = 0;

        switch (R.CancelAt) {
        case AT_OFFERED:
            at = R.OcrWritten;
            break;
        case AT_SMM:
            at = R.OcrWritten && (R.Control & CTL_IR);
            break;
        case AT_USBRESET:
            at = R.ResetWritten;
            break;
        case AT_OPER:
            at = (R.Control & CTL_HCFS_MASK) == CTL_HCFS_OPER && !R.PowerWritten;
            break;
        case AT_POWER:
            at = R.PowerWritten;
            break;
        case AT_RESET:
            at = (R.Port[0] & RH_PRS) != 0;
            break;
        case AT_RESET_DONE:
            at = R.PrscCleared;
            break;
        case AT_CONTROL:
            at = R.Hold;
            break;
        default:
            break;
        }
        if (at) {
            SetCancel();
            return;
        }
    }
    if ((R.Port[0] & RH_PRS) && --R.ResetLeft <= 0) {
        R.Port[0] = (R.Port[0] & ~RH_PRS) | RH_PES | RH_PRSC;
    }
    Serve();
    if (Run) {
        RdcuCtlDeferred(Ctl);
    }
}

/* the stalls of 100 us counted, from where a case sets it to 0 */
static int Stalls100;

static void StallSeen(RDCU_U32 us, void *c)
{
    (void)c;
    if (us == 100) {
        Stalls100++;
    }
}

/* ---- Set-up ------------------------------------------------------------ */

static RDCU_SETTING Settings[RDCU_SET_COUNT];
static RDCU_START Start;
static RDCU_STARTED Started;

static void FillStart(void)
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

/* A fresh fake and model, the controller created through the front; work
   context. The controller in its reset state, no firmware owning it, the
   root hub with no power switching, nothing connected. */
static void Fresh(const char *name)
{
    RDCU_PCI_ID id;

    Case = name;
    FhReset();
    memset(&R, 0, sizeof(R));
    R.Reg[OR_FMINTERVAL / 4] = 0x27782EDFUL;
    R.DescA = 0x00000202UL;                 /* two ports, NoPowerSwitching */
    R.Port[0] = R.Port[1] = RH_PPS;
    FhHostInit(&Host);
    Host.WaitHook = Hook;
    Host.Pci[4] = 0x06;                     /* memory decoding, bus mastering */
    FhRegRead = ModelRead;
    FhRegWrite = ModelWrite;
    FhStallHook = StallSeen;
    Stalls100 = 0;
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

static RDCU_BOOL DoStop(void)
{
    FhSetContext(FH_CTX_WORK);
    if (Host.Cancel == RDCU_CANCEL_NONE) {
        Host.Cancel = RDCU_CANCEL_STOPPING;
    }
    return RdcuCtlStop(Ctl, Host.Cancel == RDCU_CANCEL_GONE ? RDCU_TRUE : RDCU_FALSE);
}

/* the stop order's rest: close and release, the cancel word cleared as
   before a next start, then the destroy */
static void CloseRelease(void)
{
    Run = 0;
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

/* port 1 connected and its change set; the work entry's pass enumerates */
static USB_DEV *Attach(void)
{
    RDCU_U32 nb = 0;

    R.Port[0] = RH_PPS | RH_CCS | RH_CSC;
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlWork(Ctl, &nb) == RDCU_WORK_IDLE, "the work entry's pass idle");
    return Hc->RootDev[1];
}

/* ---- Cases ------------------------------------------------------------- */

/* One sleep of the start's class B with the cancel word set inside it */
static void TestStartSleep(int at, RDCU_U32 reason)
{
    static const char *const names[] = {
        "", "the wait for the firmware's answer to an outstanding request", "the wait for an SMM driver's release",
        "the wait after USBRESET", "the wait after the operational state", "the root hub's power-on wait"
    };
    static char name[160];
    int steps;

    sprintf(name, "%s cancelled, %s", names[at], reason == RDCU_CANCEL_GONE ? "gone" : "stopping");
    Fresh(name);
    R.CancelAt = at;
    R.CancelReason = reason;
    switch (at) {
    case AT_OFFERED:
        Hc->Bios.Offered = 1;               /* a hand-back's request outstanding, never answered */
        break;
    case AT_SMM:
        R.Control = CTL_IR;                 /* an SMM driver owns it and never lets go */
        break;
    case AT_USBRESET:
        R.Control = CTL_HCFS_OPER;          /* a BIOS driver's schedule running */
        break;
    case AT_POWER:
        R.DescA = 0x0A000002UL;             /* two ports, power switched together, 20 ms to good */
        R.Port[0] = R.Port[1] = 0;
        break;
    default:
        break;
    }
    steps = at == AT_OPER ? 1 : at == AT_POWER ? 2 : 0;
    CHECK(DoStart() == (reason == RDCU_CANCEL_GONE ? RDCU_E_GONE : RDCU_E_CANCELLED),
          "abandoned with the cancel word's answer");
    CHECK(R.Cancelled, "the word set inside that sleep");
    CHECK(R.OtherWrites == 0, "nothing written after the word but the failed start's stop");
    CHECK(R.Spins == 0, "no loop spun on a cancelled sleep");
    CHECK(Host.StepCount == steps, "no host's step after the word");
    CHECK(at != AT_POWER || Hc->NumPorts == 0, "the ports not stated");
    CHECK(!Hc->Running, "not running");
    CHECK((R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET || at == AT_SMM,
          "the failed start's stop wrote USBRESET");
    CHECK(Hc->DmaKept == 0 && Host.DmaKept == 0, "its halt proven, nothing kept");
    CloseRelease();
    CHECK(FhDmaLive == 0, "the release gave the start's memory back");
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "the destroy gave the rest back");
    NoViolation();
}

/* The port reset's two sleeps (OhciPortReset) with the cancel word set
   inside each */
static void TestResetSleep(int at, RDCU_U32 reason)
{
    static char name[160];
    UCHAR speed = 0;
    int r;

    sprintf(name, "the port's %s cancelled, %s", at == AT_RESET ? "reset" : "settle after its reset",
            reason == RDCU_CANCEL_GONE ? "gone" : "stopping");
    Fresh(name);
    CHECK(DoStart() == RDCU_OK, "started");
    R.Port[0] = RH_PPS | RH_CCS;
    R.CancelAt = at;
    R.CancelReason = reason;
    FhSetContext(FH_CTX_WORK);
    r = OhciPortReset(Hc, 1, &speed);
    CHECK(r == (reason == RDCU_CANCEL_GONE ? USB_ERR_NODEV : USB_ERR_ABORTED), "abandoned with the cancel word's answer");
    CHECK(R.Cancelled, "the word set inside that sleep");
    CHECK(R.PortWritesAfter == 0, "nothing written to the port after the word");
    CHECK(R.Spins == 0, "no loop spun on a cancelled sleep");
    CHECK(at != AT_RESET || (R.Port[0] & RH_PRS) != 0, "the port left in reset signalling, for the stop's halt");
    if (reason == RDCU_CANCEL_GONE) {
        CHECK(DoStop() == RDCU_FALSE && Hc->DmaKept && Host.DmaKept == 1, "stopped as gone: not proven, the memory kept");
        Finish();
    } else {
        CHECK(DoStop() == RDCU_TRUE, "stopped, proven");
        Finish();
        CHECK(FhDmaLive == 0 && FhMemLive == 0, "every block back");
    }
    NoViolation();
}

/* The start's reset of OHC's row (OhciStartReset) and the started word:
   one hold of the lock, the words the halt and the handler exchange
   reset by exchange (question 1173) */
static int ResetXchgs;
static int ResetXchgsHeld;

static void SeeReset(volatile RDCU_U32 *p, RDCU_U32 value, void *c)
{
    OHC *o = (OHC *)c;

    if (value == 0 && (p == &o->HostHalt || p == &o->CtlWriters || p == &o->FatalWord)) {
        ResetXchgs++;
        if (FhCtlHeld() && !o->Started) {
            ResetXchgsHeld++;
        }
    }
}

static void TestResetUnderLock(void)
{
    OHC *o;

    Fresh("the start's reset of OHC in the lock's hold");
    o = (OHC *)Hc->Priv;
    ResetXchgs = ResetXchgsHeld = 0;
    FhXchgHook = SeeReset;
    FhXchgHookContext = o;
    CHECK(DoStart() == RDCU_OK, "started");
    FhXchgHook = NULL;
    CHECK(ResetXchgs == 3, "HostHalt, CtlWriters and FatalWord reset by exchange");
    CHECK(ResetXchgsHeld == 3, "each with the controller lock held, before the started word");
    CHECK(o->Started && OHCP(Hc) == o, "started");
    CHECK(DoStop() == RDCU_TRUE, "stopped");
    Finish();
    NoViolation();
}

/* The wait for a TD's return (EdWaitBack, class P) with the cancel word
   set: on to its 10 ms bound in stalls of 100 us, the TD left out */
static void TestWaitBack(void)
{
    static USB_DEV Dev;
    OED *q;
    RDCU_U32 t0;

    Fresh("the wait for a TD's return, the cancel word set");
    CHECK(DoStart() == RDCU_OK, "started");
    memset(&Dev, 0, sizeof(Dev));
    Dev.Hc = Hc;
    Dev.Speed = USB_SPEED_FULL;
    Dev.Address = 1;
    Dev.Ep0.Dev = &Dev;
    Dev.Ep0.Type = USB_EP_CONTROL;
    Dev.Ep0.MaxPacket = 8;
    CHECK(Hc->Ops->PipeOpen(&Dev.Ep0) == USB_OK && Dev.Ep0.HcPriv != NULL, "the default pipe opened on the core");
    q = (OED *)Dev.Ep0.HcPriv;
    if (q == NULL) {
        Finish();
        return;
    }
    /* a TD retired into a done queue the controller never writes back */
    q->Td[0][TD_OWN] = 1;
    Run = 0;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    Stalls100 = 0;
    t0 = RdcuSvcClockMs();
    FhSetContext(FH_CTX_WORK);
    Hc->Ops->Cancel(&Dev.Ep0);
    CHECK(R.Spins == 0, "no loop spun on a cancelled sleep");
    CHECK(RdcuSvcClockMs() - t0 > 12, "the class R wait's 2 ms, then on to the 10 ms bound");
    CHECK(Stalls100 >= 20 + 100, "the time passed in stalls of 100 us");
    CHECK(q->Td[0][TD_OWN] != 0, "the TD left out");
    Hc->Ops->PipeClose(&Dev.Ep0);
    CHECK(DoStop() == RDCU_TRUE, "stopped");
    Finish();
    CHECK(FhDmaLive == 0 && FhMemLive == 0, "every block back");
    NoViolation();
}

static void TestEnumerate(void)
{
    USB_DEV *d;

    Fresh("a large configuration enumerated through the OHCI model");
    memcpy(LargeConfig, CfgDesc, sizeof(CfgDesc));
    LargeConfig[sizeof(CfgDesc)] = 1; /* end the class walk */
    PUT16(LargeConfig + 2, sizeof(LargeConfig));
    LargeConfig[sizeof(LargeConfig) - 1] = 0xA5;
    LargeConfiguration = 1;
    ConfigTds = 0;
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready && d->Address == 1, "enumerated, address 1");
    CHECK(d != NULL && d->Speed == USB_SPEED_FULL, "full speed");
    CHECK(ConfigTds == 8 && d != NULL && d->ConfigLen == sizeof(LargeConfig) &&
          memcmp(d->Config, LargeConfig, sizeof(LargeConfig)) == 0 && d->CtlBounce == NULL,
          "eight data TDs, complete cache and retired bounce");
    LargeConfiguration = 0;
    CHECK((R.Port[0] & RH_PES) != 0, "its port enabled");
    CHECK(R.Spins == 0, "no spin");
    CHECK(DoStop() == RDCU_TRUE, "stopped, proven");
    CHECK(Hc->RootDev[1] == NULL, "detached");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every block back");
    NoViolation();
}

/* A control transfer whose wait the cancel word ends: the waiter gone with
   HsAbandon's answer, the transfer still accepted, no other request of the
   device sent, the stop's retirement ending it */
static void TestControlCancelled(void)
{
    USB_DEV *d;
    UCHAR status[2];
    ULONG got = 0;
    OED *q;
    int r;

    Fresh("a control transfer whose wait is cancelled");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    q = (OED *)d->Ep0.HcPriv;
    R.Hold = 1;
    R.CancelAt = AT_CONTROL;
    R.CancelReason = RDCU_CANCEL_STOPPING;
    FhSetContext(FH_CTX_WORK);
    r = UsbControl(d, USB_RT_IN, USB_REQ_GET_STATUS, 0, 0, 2, status, 1000, &got);
    CHECK(r == USB_ERR_ABORTED, "the waiter gone: USB_ERR_ABORTED");
    CHECK(R.Cancelled, "the word set during the wait");
    CHECK(d->SyncLeft && !d->SyncEnd, "the waiter's leaving marked, the transfer not ended");
    CHECK(d->CtlXfer.Busy, "the transfer still accepted");
    CHECK(q != NULL && q->Used != 0, "its TDs still the controller's");
    CHECK(UsbControl(d, USB_RT_IN, USB_REQ_GET_STATUS, 0, 0, 2, status, 1000, &got) == USB_ERR_ABORTED,
          "no other control transfer of the device sent meanwhile");
    CHECK(DoStop() == RDCU_TRUE, "stopped, proven");
    CHECK(!d->CtlXfer.Busy && d->CtlXfer.Status == USB_ERR_ABORTED, "the retirement ended it as aborted");
    CHECK(Hc->RootDev[1] == NULL, "detached");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}

/* The release with completions queued: a bulk and an interrupt transfer
   outstanding at the stop, the bulk TD retired and its done queue written
   back, no deferred run between; each called back once, at the release */
static int Calls;
static int CallsBad;

static void Done(USB_XFER *x)
{
    Calls++;
    if (x->Busy) {
        CallsBad++;
    }
}

static void TestReleaseQueued(void)
{
    static USB_PIPE pb, pi;
    static USB_XFER xb, xbNext, xi;
    static UCHAR buf[136];
    static const UCHAR epBulk[7] = { 7, 5, 0x81, 2, 64, 0, 0 };
    static const UCHAR epInt[7] = { 7, 5, 0x82, 3, 8, 0, 8 };
    USB_DEV *d;
    OED *qb, *qi;
    int callsAtStop;

    Fresh("the release with completions queued");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbOpenPipe(d, &pb, epBulk) == USB_OK && UsbOpenPipe(d, &pi, epInt) == USB_OK, "a bulk and an interrupt pipe");
    qb = (OED *)pb.HcPriv;
    qi = (OED *)pi.HcPriv;
    CHECK(qb != NULL && qi != NULL && qi->Linked, "the core's EDs, the interrupt one on the tree");
    memset(&xb, 0, sizeof(xb));
    xb.Pipe = &pb;
    xb.Buf = buf;
    xb.Phys = 0x9000;
    xb.Length = 64;
    xb.DirIn = 1;
    xb.Complete = Done;
    xbNext = xb;
    xbNext.Buf = buf + 64;
    xbNext.Phys = 0x9040;
    memset(&xi, 0, sizeof(xi));
    xi.Pipe = &pi;
    xi.Buf = buf + 128;
    xi.Phys = 0x9080;
    xi.Length = 8;
    xi.DirIn = 1;
    xi.Complete = Done;
    Calls = CallsBad = 0;
    CHECK(UsbSubmit(&xb) == USB_OK && UsbSubmit(&xbNext) == USB_OK &&
          UsbSubmit(&xi) == USB_OK, "two bulk transfers and one interrupt transfer submitted");
    if (qb == NULL || qi == NULL) {
        Finish();
        return;
    }
    /* the controller retires the bulk TD and writes its done queue back;
       the deferred run that would walk it is not made */
    Run = 0;
    CHECK(RetireOne(qb, CC_NOERROR, 0) == 1, "the bulk TD retired");
    FrameEnd();
    CHECK((R.Status & INT_WDH) != 0, "its done queue written back");
    CHECK(Calls == 0, "nothing called back yet");
    CHECK(DoStop() == RDCU_TRUE, "stopped, proven");
    callsAtStop = Calls;
    CHECK(!xb.Busy && !xbNext.Busy && !xi.Busy, "all stopped requests ended");
    CHECK(xi.Status == USB_ERR_ABORTED && xb.Status == USB_ERR_ABORTED && xbNext.Status == USB_ERR_ABORTED,
          "all ended as aborted, including the retired bulk request");
    FhSetContext(FH_CTX_WORK);
    UsbClosePipe(&pb);
    UsbClosePipe(&pi);
    Finish();
    CHECK(Calls == 3 && CallsBad == 0, "each called back once, ended");
    CHECK(callsAtStop == 0, "callbacks run at release");
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}

int main(void)
{
    TestStartSleep(AT_OFFERED, RDCU_CANCEL_STOPPING);
    TestStartSleep(AT_OFFERED, RDCU_CANCEL_GONE);
    TestStartSleep(AT_SMM, RDCU_CANCEL_STOPPING);
    TestStartSleep(AT_SMM, RDCU_CANCEL_GONE);
    TestStartSleep(AT_USBRESET, RDCU_CANCEL_STOPPING);
    TestStartSleep(AT_USBRESET, RDCU_CANCEL_GONE);
    TestStartSleep(AT_OPER, RDCU_CANCEL_STOPPING);
    TestStartSleep(AT_OPER, RDCU_CANCEL_GONE);
    TestStartSleep(AT_POWER, RDCU_CANCEL_STOPPING);
    TestStartSleep(AT_POWER, RDCU_CANCEL_GONE);
    TestResetSleep(AT_RESET, RDCU_CANCEL_STOPPING);
    TestResetSleep(AT_RESET, RDCU_CANCEL_GONE);
    TestResetSleep(AT_RESET_DONE, RDCU_CANCEL_STOPPING);
    TestResetSleep(AT_RESET_DONE, RDCU_CANCEL_GONE);
    TestResetUnderLock();
    TestWaitBack();
    TestEnumerate();
    TestControlCancelled();
    TestReleaseQueued();
    if (Fails == 0) {
        printf("test_ohci_ctm: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ohci_ctm: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
