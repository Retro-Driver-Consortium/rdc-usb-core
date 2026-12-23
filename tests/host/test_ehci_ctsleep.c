/*
 * test_ehci_ctsleep.c - the EHCI core's suspend and resume with the
 * devices kept, on the fake host of the contract (src/ehci/hcehci.c built
 * with RDCU_ON_CONTRACT, through its table RdcuCoreEhci and the front):
 * the suspend's and the resume's orders, each lost state, the per-port
 * check, the chip fixes and the take-over made again at the resume, a
 * controller that does not halt or reads all ones, what may and may not
 * happen while asleep, a held transfer, a hub and its children kept,
 * companions, the refusals, a stop while asleep, a cancel racing the
 * suspend, an interrupt entry after it, causes pending, a Clear TT Buffer
 * request queued across the sleep, a removal at each step of the resume
 * and the host's halt interleaved (design record 0042, section 11). These
 * are the cases of the interim seam's suite test_ehci_sleep.c that
 * test_ehci_ct.c does not cover (design record 0056, section 13.4;
 * release 2's task 2.3-2), each written against the contract's entries:
 * RdcuCtlStart, RdcuCtlWork for the port poll and the hub class,
 * RdcuCtlSuspend, RdcuCtlResume, RdcuCtlHalt, RdcuCtlInterrupt,
 * RdcuCtlStop, RdcuCtlClose, RdcuCtlRelease and RdcuCtlDestroy; where the
 * old case read the core's own suspend (EhciSuspend), so does this one.
 * docs/testing/seam-cases-ehcib.md lists the old cases and where each is
 * now.
 *
 * As test_x98_ehci.c does, it includes test_ehci_ct.c for its fake host's
 * configuration space, its runner, its second thread (the host's halt on a
 * fiber of the build host's own) and its helpers, and runs only the cases
 * below. Its own models, led to by the fake's register hooks and its wait
 * hook once a case has created the controller:
 *
 * - The controller (EHCI 1.0, sections 2.3, 4.1, 4.2, 4.3 and 4.8.2):
 *   USBCMD's Run/Stop, HCRESET, the schedule enables and the doorbell;
 *   USBSTS's HCHalted, the schedules' status following their enables (the
 *   asynchronous one after a lag a case may set), the interrupt causes,
 *   cleared by a write of 1; USBINTR; FRINDEX; the list bases and
 *   CTRLDSSEGMENT; CONFIGFLAG with the routing of section 4.2.1; three
 *   ports, each with Current Connect, Connect Change, Port Enabled,
 *   Suspend (taking effect a millisecond after its write, only while
 *   enabled and owned), Force Port Resume (its 0 write taking effect only
 *   while running, clearing Suspend), Port Reset and Port Owner. Every
 *   register access is counted in order with configuration writes. Three
 *   events between a suspend and a resume: D3hot to D0 (the core-well
 *   registers to Table 4-1's defaults, the list bases to a pattern, 4Bh
 *   and 53h cleared), power lost (the same with CONFIGFLAG 0 and every
 *   port to its default) and the firmware's (BIOS Owned set; or HCRESET;
 *   or Run/Stop set with another list base). A controller gone reads all
 *   ones in its registers and in its configuration space (the fake's
 *   PciFail).
 * - The configuration space the fake keeps (Host.Pci): the Command
 *   register, 4Bh and 53h, the USB Legacy Support capability at 68h with
 *   a firmware that lets go when OS Owned is written, or never (the fake's
 *   write hook); the SMBus function at 00:14.0 read through the host's
 *   read of another function (Host.ReadAtCfg).
 * - Devices that answer control transfers when the controller runs its
 *   asynchronous schedule, at each virtual millisecond of a wait (the
 *   fake's wait hook, then the deferred run): high-speed functions and a
 *   high-speed hub of four ports with full-speed children behind its
 *   translator, enumerated through the work entry's port poll and the
 *   hub class as at a start. The host closes the pipes a case opened on a
 *   device at its absence (the fake's device hook), as a client would.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#if !defined(_WIN32)
#define _XOPEN_SOURCE 600
#endif
#include "fakehost.h"

#undef main
#define main ehci_ctsleep_unused_main
#include "test_ehci_ct.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-ehcib-seam-mutations.py);
   test_ehci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The log, as the core writes it ------------------------------------ */

static char SlLog[32768];
static size_t SlLogLen;

/* Any context, as UsbLog's tap */
static void SlTap(const char *Line)
{
    size_t n = strlen(Line);

    if (SlLogLen + n + 1 < sizeof(SlLog)) {
        memcpy(SlLog + SlLogLen, Line, n + 1);
        SlLogLen += n;
    }
}

static void SlLogClear(void)
{
    SlLog[0] = 0;
    SlLogLen = 0;
}

static ULONG SlCount(const char *Text)
{
    ULONG n = 0;
    const char *p = SlLog;

    while ((p = strstr(p, Text)) != NULL) {
        n++;
        p += strlen(Text);
    }
    return n;
}

/* ---- The controller -------------------------------------------------- */

#define MPORTS      3
#define NEVER       0xFFFFFFFFUL
#define PATTERN     0x5A5A5000UL

static RDCU_U32 MCmd, MSts, MIntr, MCtrlDs, MPerBase, MAsync, MConfig, MHcs, MHcc;
static RDCU_U32 MPort[MPORTS + 1];
static ULONG SuspAt[MPORTS + 1];        /* a Suspend write pending since, or NEVER */
static int Run, MHaltNever, RunNever, Answer, Dead, Unmapped, PowerLow;
static int OnesSeen;                   /* a register read all ones since the controller went */
static ULONG AseOffAt, AssLag, DeadAtSeq;
static int Conn[MPORTS + 1];

/* the record of what was done */
static ULONG Seq;                       /* every register access and configuration write, in order */
static ULONG Reads, Writes, Faults, ConfigWrites, RsWritesAfter;
static ULONG FirstOpWriteSeq, FirstCfgFixSeq, ListWriteSeq, IntrWriteSeq, RsSetSeq;
static ULONG SuspWrites, SuspFirstSeq, SchedOffSeq, RsClearSeq, LastSuspWriteSeq;
static ULONG FprOnMs, FprOffMs, ResumeEndMs, SchedOnMs, SuspendedMs;
static int SuspMarked, FprMarked;      /* the controller marked sleeping at the first Suspend, at the last Force Port Resume */
static int FprOffHalted, WatchHalt;
static ULONG LastHaltAccessSeq, HandoffSeq;
static ULONG PortWritesN[MPORTS + 1], Doorbells, WritesDead, CfgWritesAtDeath;
static int Watching;
static ULONG FirstOff;
static int RunDiesAt;                   /* 1: gone after the Run/Stop write, 2: after the schedules' */
static int FirmwareHolds, DieAtHandoff;

/* hooks a case sets */
static void (*OnStsRead)(void);
static void (*OnFprZero)(void);
static void (*OnRsClear)(void);
static void (*OnCmdRead)(void);
static void (*OnWaitMs)(void);

static RDCU_U32 Ms(void)
{
    return RdcuSvcClockMs();
}

/* the controller gone: its registers and its configuration space all ones */
static void Die(void)
{
    if (!Dead) {
        Dead = 1;
        CfgWritesAtDeath = Host.PciWrites;
    }
    Host.PciFail = RDCU_E_IO;
}

static ULONG CfgWritesDead(void)
{
    return Dead ? Host.PciWrites - CfgWritesAtDeath : 0;
}

static int IsGone(void)
{
    if (DeadAtSeq != 0 && Seq >= DeadAtSeq) {
        Die();
    }
    return Dead;
}

static int MHalted(void) { return !Run; }

static RDCU_U32 StsRead(void)
{
    RDCU_U32 v = MSts & 0x3F;

    if (!Run) v |= STS_HALTED;
    if (Run && (MCmd & CMD_PSE)) v |= STS_PSS;
    if (Run && ((MCmd & CMD_ASE) || (AseOffAt != NEVER && Ms() < AseOffAt + AssLag))) v |= STS_ASS;
    return v;
}

static void PortsDefault(void)
{
    int i;

    for (i = 1; i <= MPORTS; i++) {
        MPort[i] = PORT_PP | PORT_OWNER | (Conn[i] ? (PORT_CCS | PORT_CSC) : 0);
        SuspAt[i] = NEVER;
    }
}

static void PortsRouted(void)
{
    int i;

    for (i = 1; i <= MPORTS; i++) {
        if (MConfig & 1) {
            MPort[i] &= ~PORT_OWNER;
        } else {
            MPort[i] |= PORT_OWNER;
        }
    }
}

/* the pending Suspend taking effect a millisecond after its write */
static void PortClock(int i)
{
    if (SuspAt[i] != NEVER && Ms() >= SuspAt[i] + 1) {
        MPort[i] |= PORT_SUSPEND;
        SuspAt[i] = NEVER;
        if (SuspendedMs == 0) {
            SuspendedMs = Ms();
        }
    }
}

static int Line(void)
{
    return (MSts & MIntr & 0x3F) != 0;
}

/* Any context, as the fake's register hook */
static RDCU_U32 SlRead(volatile void *Base, RDCU_U32 Offset, int Width)
{
    RDCU_U32 off = (RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win);
    int i;

    Seq++;
    Reads++;
    if (PowerLow || Unmapped) {
        Faults++;
    }
    if (OnT2 && Halting) {
        LastHaltAccessSeq = Seq;
    }
    if (Watching && FirstOff == 0) {
        FirstOff = 0x10000UL | off;
    }
    if (IsGone()) {
        OnesSeen = 1;
        return Width == 1 ? 0xFF : (Width == 2 ? 0xFFFF : 0xFFFFFFFFUL);
    }
    switch (off) {
    case 0:
        return Width == 1 ? 0x20 : 0x01000020UL;
    case 4:
        return MHcs;
    case 8:
        return MHcc;
    case OPB + EOP_USBCMD:
        if (OnCmdRead != NULL) {
            OnCmdRead();
        }
        return MCmd;
    case OPB + EOP_USBSTS:
        if (OnStsRead != NULL) {
            OnStsRead();
        }
        return StsRead();
    case OPB + EOP_USBINTR:
        return MIntr;
    case OPB + EOP_FRINDEX:
        return Run ? ((Ms() * 8) & 0x3FFF) : 0;
    case OPB + EOP_CTRLDSSEGMENT:
        return MCtrlDs;
    case OPB + EOP_PERIODICBASE:
        return MPerBase;
    case OPB + EOP_ASYNCLISTADDR:
        return MAsync;
    case OPB + EOP_CONFIGFLAG:
        return MConfig;
    default:
        for (i = 1; i <= MPORTS; i++) {
            if (off == (RDCU_U32)(OPB + EOP_PORTSC(i))) {
                PortClock(i);
                return MPort[i];
            }
        }
        return 0;
    }
}

static void RootReset(int Root);

static void PortWr(int i, RDCU_U32 Val)
{
    RDCU_U32 p;
    int fpr0 = 0;

    PortClock(i);
    p = MPort[i];
    PortWritesN[i]++;
    p &= ~(Val & PORT_RWC);
    if (!(Val & PORT_PED)) {
        p &= ~PORT_PED;
    }
    if ((Val & PORT_SUSPEND) && !(p & PORT_SUSPEND)) {
        if (SuspFirstSeq == 0) {
            SuspFirstSeq = Seq;
            SuspMarked = (Hc->Sleeping == USB_SLEEP_KEPT);
        }
        LastSuspWriteSeq = Seq;
        SuspWrites++;
        if ((p & PORT_PED) && !(p & PORT_OWNER)) {
            SuspAt[i] = Ms();
        }
    }
    if ((Val & PORT_FPR) && !(p & PORT_FPR)) {
        p |= PORT_FPR;
        FprOnMs = Ms();
        FprMarked = (Hc->Sleeping == USB_SLEEP_KEPT);
    } else if (!(Val & PORT_FPR) && (p & PORT_FPR)) {
        FprOffMs = Ms();
        if (!Run) {
            FprOffHalted = 1;
        } else {
            p &= ~(PORT_FPR | PORT_SUSPEND);
            ResumeEndMs = Ms();
            fpr0 = 1;
        }
    }
    if ((Val & PORT_PR) && !(p & PORT_PR)) {
        p |= PORT_PR;
        p &= ~PORT_PED;
    } else if (!(Val & PORT_PR) && (p & PORT_PR)) {
        p &= ~PORT_PR;
        if (p & PORT_CCS) {
            p |= PORT_PED;
            RootReset(i);
        }
    }
    p = (p & ~PORT_OWNER) | (Val & PORT_OWNER);
    MPort[i] = p;
    if (fpr0 && OnFprZero != NULL) {
        OnFprZero();
    }
}

/* Any context, as the fake's register hook */
static void SlWrite(volatile void *Base, RDCU_U32 Offset, int Width, RDCU_U32 Val)
{
    RDCU_U32 off = (RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win);
    int i;

    (void)Width;
    Seq++;
    Writes++;
    if (PowerLow || Unmapped) {
        Faults++;
    }
    if (OnT2 && Halting) {
        LastHaltAccessSeq = Seq;
    }
    if (Watching && FirstOff == 0) {
        FirstOff = 0x20000UL | off;
    }
    if (Dead) {
        if (OnesSeen) {
            WritesDead++;
        }
        return;
    }
    if (off >= OPB && FirstOpWriteSeq == 0) {
        FirstOpWriteSeq = Seq;
    }
    switch (off) {
    case OPB + EOP_USBCMD:
        if (Val & CMD_HCRESET) {
            CHECK(MHalted(), "HCRESET written only to a halted controller");
            MCmd = 0;
            MSts = 0;
            MIntr = 0;
            MConfig = 0;
            PortsDefault();
            break;
        }
        if (WatchHalt && (Val & (CMD_RS | CMD_SCHED))) {
            RsWritesAfter++;
        }
        if ((Val & CMD_RS) && !(MCmd & CMD_RS)) {
            RsSetSeq = Seq;
        }
        if (!(Val & CMD_RS) && (MCmd & CMD_RS)) {
            RsClearSeq = Seq;
            if (OnRsClear != NULL) {
                OnRsClear();
            }
        }
        if ((MCmd & CMD_SCHED) && !(Val & CMD_SCHED) && (Val & CMD_RS)) {
            SchedOffSeq = Seq;
        }
        if (!(MCmd & CMD_SCHED) && (Val & CMD_SCHED) && (Val & CMD_RS)) {
            SchedOnMs = Ms();
        }
        if ((MCmd & CMD_ASE) && !(Val & CMD_ASE)) {
            AseOffAt = Ms();
        }
        MCmd = Val & ~CMD_IAAD;
        if (Val & CMD_RS) {
            if (!RunNever) Run = 1;
        } else if (!MHaltNever) {
            Run = 0;
        }
        if ((RunDiesAt == 1 && RsSetSeq == Seq) || (RunDiesAt == 2 && (Val & CMD_SCHED) == CMD_SCHED)) {
            Die();
        }
        if (Val & CMD_IAAD) {
            Doorbells++;
            if (Answer) {
                MSts |= STS_IAA;
            }
        }
        break;
    case OPB + EOP_USBSTS:
        MSts &= ~(Val & 0x3FUL);
        break;
    case OPB + EOP_USBINTR:
        MIntr = Val;
        IntrWriteSeq = Seq;
        break;
    case OPB + EOP_CTRLDSSEGMENT:
        MCtrlDs = Val;
        break;
    case OPB + EOP_PERIODICBASE:
        MPerBase = Val;
        ListWriteSeq = Seq;
        break;
    case OPB + EOP_ASYNCLISTADDR:
        MAsync = Val;
        ListWriteSeq = Seq;
        break;
    case OPB + EOP_CONFIGFLAG:
        ConfigWrites++;
        if ((Val & 1) != (MConfig & 1)) {
            MConfig = Val & 1;
            PortsRouted();
        }
        break;
    default:
        for (i = 1; i <= MPORTS; i++) {
            if (off == (RDCU_U32)(OPB + EOP_PORTSC(i))) {
                PortWr(i, Val);
            }
        }
        break;
    }
}

/* Work context, the fake's write hook: the chip fixes' offsets and the
   legacy support capability's OS Owned, with a firmware that lets go at
   once unless it holds the controller (EHCI 1.0, section 5.1) */
static void SlPciWrite(RDCU_HOST *H, RDCU_U32 Off, RDCU_U32 Len)
{
    RDCU_U32 i;

    for (i = Off; i < Off + Len; i++) {
        Seq++;
        if ((i == 0x4B || i == 0x53) && FirstCfgFixSeq == 0) {
            FirstCfgFixSeq = Seq;
        }
        if (i == 0x6B && (H->Pci[0x6B] & 1)) {
            if (!FirmwareHolds) {
                H->Pci[0x6A] = 0;
            }
            HandoffSeq = Seq;
            if (DieAtHandoff) {
                Die();
            }
        }
    }
}

/* the events between a suspend and a resume */
static void D3hotToD0(void)
{
    MCmd = 0;
    Run = 0;
    MSts = 0;
    MIntr = 0;
    MCtrlDs = 0;
    MPerBase = PATTERN;
    MAsync = PATTERN + 0x100;
    Host.Pci[0x4B] = 0;
    Host.Pci[0x53] = 0;
}

static void PowerLost(void)
{
    D3hotToD0();
    MConfig = 0;
    PortsDefault();
}

/* ---- The devices ------------------------------------------------------- */

#define MDEVS       8
typedef struct _MDEV {
    int     Used;
    int     Hub;
    int     Root;           /* its root port, 0 behind the hub */
    int     HubPort;        /* its port on the hub */
    int     Full;           /* full speed */
    UCHAR   Addr;
    int     Plugged;
    int     Reset;          /* reset and not yet addressed: answers at address 0 */
} MDEV;
static MDEV Md[MDEVS];
static USHORT HubSt[5], HubCh[5];
static ULONG HubRequests, ClearTtSeen, DevRequests, HubGiven;

static MDEV *MdAt(UCHAR Addr)
{
    int i;

    for (i = 0; i < MDEVS; i++) {
        if (Md[i].Used && Md[i].Plugged) {
            if (Addr == 0 ? Md[i].Reset : (!Md[i].Reset && Md[i].Addr == Addr)) {
                return &Md[i];
            }
        }
    }
    return NULL;
}

static MDEV *MdBehind(int HubPort)
{
    int i;

    for (i = 0; i < MDEVS; i++) {
        if (Md[i].Used && Md[i].Plugged && Md[i].HubPort == HubPort) {
            return &Md[i];
        }
    }
    return NULL;
}

static void MdNew(int IsHub, int Root, int HubPort, int Full)
{
    int i;

    for (i = 0; i < MDEVS; i++) {
        if (!Md[i].Used) {
            memset(&Md[i], 0, sizeof(Md[i]));
            Md[i].Used = 1;
            Md[i].Hub = IsHub;
            Md[i].Root = Root;
            Md[i].HubPort = HubPort;
            Md[i].Full = Full;
            Md[i].Plugged = 1;
            if (Root != 0) {
                Conn[Root] = 1;
                MPort[Root] |= PORT_CCS | PORT_CSC;
            } else {
                HubSt[HubPort] = (USHORT)(0x0101 | (Full ? 0 : 0x0400));
                HubCh[HubPort] = 1;
            }
            return;
        }
    }
}

/* the device on a root port answers at address 0 once its port is reset */
static void RootReset(int Root)
{
    int i;

    for (i = 0; i < MDEVS; i++) {
        if (Md[i].Used && Md[i].Plugged && Md[i].Root == Root) {
            Md[i].Reset = 1;
            Md[i].Addr = 0;
        }
    }
}

/* every device forgets its address: power lost, or a reset of its bus */
static void DevicesForget(void)
{
    int i;

    for (i = 0; i < MDEVS; i++) {
        Md[i].Addr = 0;
        Md[i].Reset = 0;
    }
}

static const UCHAR FnDesc[18] = { 18, 1, 0x00, 0x02, 0, 0, 0, 64, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 0, 1 };
static const UCHAR HubDesc[18] = { 18, 1, 0x00, 0x02, 9, 0, 1, 64, 0x34, 0x12, 0x01, 0x00, 0, 1, 0, 0, 0, 1 };
static const UCHAR FnCfg[18] = { 9, 2, 18, 0, 1, 1, 0, 0x80, 50,
                                 9, 4, 0, 0, 0, 0xFF, 0, 0, 0 };
static const UCHAR HubCfg[25] = { 9, 2, 25, 0, 1, 1, 0, 0xE0, 0,
                                  9, 4, 0, 0, 1, 9, 0, 0, 0,
                                  7, 5, 0x81, 3, 1, 0, 12 };
static const UCHAR HubClassDesc[9] = { 9, 0x29, 4, 0x09, 0x00, 50, 0, 0, 0xFF };

/* a control transfer answered by the device at its address, as the
   controller writes its qTDs back (EHCI 1.0, section 3.5) */
static void SlAnswer(EQH *q)
{
    USB_PIPE *p = q->Pipe;
    USB_XFER *x = p->Cur;
    const UCHAR *s = x->Setup != NULL ? x->Setup : p->Dev->Page;
    MDEV *m = MdAt((UCHAR)(q->Qh[1] & 0x7F));
    const UCHAR *data = NULL;
    static UCHAR st[4];
    ULONG len = 0;
    int n = (int)x->Hc[0];
    int i;
    USHORT v = (USHORT)(s[2] | (s[3] << 8));
    USHORT ix = (USHORT)(s[4] | (s[5] << 8));

    if (m == NULL) {
        return;                 /* no device answers: left active */
    }
    if (m->Hub) {
        HubRequests++;
    } else {
        DevRequests++;
    }
    if (s[0] == 0x80 && s[1] == USB_REQ_GET_DESCRIPTOR) {
        if ((v >> 8) == USB_DT_DEVICE) {
            data = m->Hub ? HubDesc : FnDesc;
            len = 18;
        } else if ((v >> 8) == USB_DT_CONFIG) {
            data = m->Hub ? HubCfg : FnCfg;
            len = m->Hub ? sizeof(HubCfg) : sizeof(FnCfg);
        }
    } else if (s[0] == 0xA0 && s[1] == USB_REQ_GET_DESCRIPTOR && m->Hub) {
        data = HubClassDesc;
        len = sizeof(HubClassDesc);
    } else if (s[0] == 0x00 && s[1] == USB_REQ_SET_ADDRESS) {
        m->Addr = (UCHAR)v;
        m->Reset = 0;
    } else if (s[0] == 0xA3 && s[1] == USB_REQ_GET_STATUS && m->Hub && ix >= 1 && ix <= 4) {
        st[0] = (UCHAR)HubSt[ix];
        st[1] = (UCHAR)(HubSt[ix] >> 8);
        st[2] = (UCHAR)HubCh[ix];
        st[3] = (UCHAR)(HubCh[ix] >> 8);
        data = st;
        len = 4;
    } else if (s[0] == 0x23 && s[1] == USB_REQ_SET_FEATURE && m->Hub && ix >= 1 && ix <= 4 && v == 4) {
        MDEV *c = MdBehind(ix);
        if (c != NULL) {
            c->Reset = 1;
            HubSt[ix] |= 0x0002;
            HubCh[ix] |= 0x0010;
        }
    } else if (s[0] == 0x23 && s[1] == USB_REQ_CLEAR_FEATURE && m->Hub && ix >= 1 && ix <= 4) {
        if (v == 16) HubCh[ix] &= (USHORT)~0x0001;
        if (v == 20) HubCh[ix] &= (USHORT)~0x0010;
        if (v == 17) HubCh[ix] &= (USHORT)~0x0002;
        if (v == 1) HubSt[ix] &= (USHORT)~0x0002;
    } else if (s[0] == 0x23 && s[1] == 8 && m->Hub) {
        ClearTtSeen++;
    }
    if (data != NULL && x->Buf != NULL && q->NData > 0) {
        ULONG k = x->Length < len ? x->Length : len;
        memcpy(x->Buf, data, k);
        q->Td[q->DataTd][2] = (q->Td[q->DataTd][2] & ~(0x7FFFUL << 16)) | ((x->Length - k) << 16);
    }
    for (i = 0; i < n; i++) {
        if (q->NData == 0 || i != q->DataTd || data == NULL) {
            q->Td[i][2] &= ~(0x7FFFUL << 16);
        }
        q->Td[i][2] &= ~TOK_ACTIVE;
    }
}

/* the controller's work on its asynchronous schedule, then the core's
   deferred run (test_ehci_ct.c's Hook): at each virtual millisecond of a
   wait, deferred context */
static int SleepYield;          /* the second thread gives the processor back at each millisecond it sleeps */

static void SlHook(RDCU_HOST *h, void *c)
{
    EQH *q;

    /* the second thread's sleep, a switch point as its stalls are; the
       test's thread runs on in work context */
    if (OnT2) {
        if (SleepYield) {
            FhSetContext(FH_CTX_WORK);
            ToMain();
            FhSetContext(FH_CTX_DEFERRED);
        }
        return;
    }
    if (OnWaitMs != NULL) {
        OnWaitMs();
    }
    /* every control transfer given to the hub counted, answered or not */
    for (q = (E != NULL) ? E->AsyncHead.Next : NULL; q != NULL; q = q->Next) {
        MDEV *m;
        if (q->Pipe == NULL || q->Pipe->Cur == NULL || q->Pipe->Type != USB_EP_CONTROL ||
            !(q->Td[0][2] & TOK_ACTIVE)) {
            continue;
        }
        m = MdAt((UCHAR)(q->Qh[1] & 0x7F));
        if (m != NULL && m->Hub) {
            HubGiven++;
        }
    }
    if (E != NULL && Run && (MCmd & CMD_ASE) && !Dead && !PowerLow) {
        for (q = E->AsyncHead.Next; q != NULL; q = q->Next) {
            USB_PIPE *p = q->Pipe;
            if (p == NULL || p->Cur == NULL || p->Type != USB_EP_CONTROL || p->Cur->Hc[0] == 0 ||
                !(q->Td[0][2] & TOK_ACTIVE)) {
                continue;
            }
            SlAnswer(q);
        }
    }
    Hook(h, c);
}

/* ---- The machine --------------------------------------------------------- */

#define TPIPES      8
static USB_PIPE *TPipe[TPIPES];
static ULONG AccessAtDetach;     /* register accesses when the first absence was told */

/* Work context, inside RdcuSvcDevAbsent: the host closes the pipes it
   opened on the device that left, as its client would */
static void SlDevHook(RDCU_HOST *H, RDCU_DEV *Dev, int Step)
{
    int i;

    (void)H;
    if (Step != FH_DEV_ABSENT) {
        return;
    }
    if (AccessAtDetach == 0) {
        AccessAtDetach = Reads + Writes;
    }
    for (i = 0; i < TPIPES; i++) {
        if (TPipe[i] != NULL && TPipe[i]->Dev == (USB_DEV *)(void *)Dev) {
            UsbClosePipe(TPipe[i]);
            TPipe[i] = NULL;
        }
    }
}

static void Keep(USB_PIPE *P)
{
    int i;

    for (i = 0; i < TPIPES; i++) {
        if (TPipe[i] == NULL) {
            TPipe[i] = P;
            return;
        }
    }
}

static int Detaches(void)
{
    return Host.Absents;
}

static void ResetRecord(void)
{
    Seq = Reads = Writes = Faults = ConfigWrites = RsWritesAfter = 0;
    FirstOpWriteSeq = FirstCfgFixSeq = ListWriteSeq = IntrWriteSeq = RsSetSeq = 0;
    SuspWrites = SuspFirstSeq = SchedOffSeq = RsClearSeq = LastSuspWriteSeq = 0;
    SuspMarked = FprMarked = 0;
    FprOnMs = FprOffMs = ResumeEndMs = SchedOnMs = SuspendedMs = 0;
    FprOffHalted = WatchHalt = 0;
    LastHaltAccessSeq = HandoffSeq = 0;
    WritesDead = Doorbells = 0;
    HubRequests = ClearTtSeen = DevRequests = HubGiven = 0;
    AccessAtDetach = 0;
    memset(PortWritesN, 0, sizeof(PortWritesN));
}

static int HoldT2;              /* the second thread held at its next stall */
static int ReleaseAtMs;         /* virtual milliseconds of waits until the hold ends; 0 never */

/* at each stall of the second thread: held where the case asks */
static int SlStallHook(void)
{
    if (OnT2 && HoldT2) {
        while (HoldT2) {
            ToMain();
        }
    }
    return 0;
}

static void ReleaseCount(void)
{
    if (ReleaseAtMs > 0 && --ReleaseAtMs == 0) {
        HoldT2 = 0;
    }
}

/* a fresh controller of the model, created; work context */
static void Machine(const char *Name, ULONG Ncc, RDCU_U32 Vendor, RDCU_U32 Device)
{
    int i;

    Fresh(Name, Vendor, Device);
    FhRegRead = SlRead;
    FhRegWrite = SlWrite;
    FhPciWriteHook = SlPciWrite;
    Host.WaitHook = SlHook;
    Host.DevHook = SlDevHook;
    StallHook = SlStallHook;
    DeferOn = 1;
    for (i = 0; i < TPIPES; i++) {
        TPipe[i] = NULL;
    }
    memset(Md, 0, sizeof(Md));
    memset(HubSt, 0, sizeof(HubSt));
    memset(HubCh, 0, sizeof(HubCh));
    MCmd = MSts = MIntr = MCtrlDs = MPerBase = MAsync = MConfig = 0;
    MHcs = MPORTS | (Ncc << 12) | (Ncc ? (1UL << 8) : 0);
    MHcc = 0x00000001UL;               /* 64-bit capable, no extended capability */
    for (i = 0; i <= MPORTS; i++) {
        MPort[i] = PORT_PP | PORT_OWNER;
        SuspAt[i] = NEVER;
        Conn[i] = 0;
    }
    Run = MHaltNever = RunNever = Dead = Unmapped = PowerLow = OnesSeen = 0;
    Answer = 1;
    AseOffAt = NEVER;
    AssLag = 0;
    DeadAtSeq = 0;
    CfgWritesAtDeath = 0;
    Watching = 0;
    FirstOff = 0;
    RunDiesAt = 0;
    FirmwareHolds = DieAtHandoff = 0;
    OnStsRead = NULL;
    OnFprZero = NULL;
    OnRsClear = NULL;
    OnCmdRead = NULL;
    OnWaitMs = NULL;
    HoldT2 = 0;
    ReleaseAtMs = 0;
    SleepYield = 0;
    Host.Pci[0] = (RDCU_U8)Vendor;
    Host.Pci[1] = (RDCU_U8)(Vendor >> 8);
    Host.Pci[2] = (RDCU_U8)Device;
    Host.Pci[3] = (RDCU_U8)(Device >> 8);
    Host.Pci[4] = 0x06;
    Host.ReadAtBdf = 0xFFFFUL;          /* no other function there */
    FhSetClock(1000);
    ResetRecord();
    SlLogClear();
    UsbLogTap = SlTap;
    UsbDebugLevel = LOG_INFO;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = LOG_INFO;
}

/* work passes, as the host's worker makes them, the clock moved on between
   them; work context */
static void WorkPasses(int N)
{
    RDCU_U32 nb = 0;
    int i;

    for (i = 0; i < N; i++) {
        (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
        FhSetClock(Ms() + 2500);
    }
}

/* one deferred run, as the host's */
static void Deferred(void)
{
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(FH_CTX_WORK);
}

/* started, every device plugged into the model enumerated by the port poll
   and the hub class */
static int StartedUp(void)
{
    RDCU_STATUS rc = StartIt();

    CHECK(rc == RDCU_OK && Hc->Running, "started");
    if (rc != RDCU_OK) {
        return 0;
    }
    WorkPasses(6);
    SlLogClear();
    ResetRecord();
    return 1;
}

/* the stop, the close, the release and the destroy, the host's order */
static void Down(void)
{
    int i;

    Join();
    HoldT2 = 0;
    if (Ctl == RDCU_NULL) {
        return;
    }
    if (Hc->Running || Hc->Sleeping) {
        (void)StopIt(RDCU_FALSE);
    }
    for (i = 0; i < TPIPES; i++) {
        if (TPipe[i] != NULL) {
            UsbClosePipe(TPipe[i]);
            TPipe[i] = NULL;
        }
    }
    EndIt();
    UsbLogTap = NULL;
}

static USB_DEV *RootDev(int Port)
{
    return Hc->RootDev[Port];
}

/* the hub's child on its port, as the hub class holds it */
static USB_DEV *ChildOn(int HubPort)
{
    int i;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *d = HsDev(Hc, i);
        if (d->InUse && !d->Gone && d->Parent != NULL && d->Port == HubPort) {
            return d;
        }
    }
    return NULL;
}

static USB_PIPE PBulk, PInt, PIso, PBulk2;
static USB_XFER XBulk, XInt, XIso, XCtl;
static UCHAR SBuf[4][512];
static ULONG Completed;
static void Done(USB_XFER *X) { (void)X; Completed++; }

static void OpenPipe(USB_PIPE *P, USB_DEV *D, UCHAR Ep, UCHAR Type, USHORT Mps)
{
    UCHAR ed[7];

    memset(P, 0, sizeof(*P));
    ed[0] = 7;
    ed[1] = USB_DT_ENDPOINT;
    ed[2] = (UCHAR)(Ep | 0x80);
    ed[3] = Type;
    ed[4] = (UCHAR)Mps;
    ed[5] = (UCHAR)(Mps >> 8);
    ed[6] = 1;
    CHECK(UsbOpenPipe(D, P, ed) == USB_OK, "a pipe opened");
    Keep(P);
}

static void SubmitIn(USB_XFER *X, USB_PIPE *P, int K, ULONG Len)
{
    memset(X, 0, sizeof(*X));
    X->Pipe = P;
    X->Buf = SBuf[K];
    X->Phys = 0x00300000UL + (ULONG)K * 0x1000UL;
    X->Length = Len;
    X->DirIn = 1;
    X->Complete = Done;
    CHECK(UsbSubmit(X) == USB_OK && X->Busy, "a transfer outstanding");
}

/* the qTDs of a pipe's transfer retired as the controller would */
static void RetireQ(USB_PIPE *P)
{
    EQH *q = (EQH *)P->HcPriv;
    USB_XFER *x = P->Cur;
    int i;

    if (q == NULL || x == NULL) {
        return;
    }
    for (i = 0; i < (int)x->Hc[0]; i++) {
        q->Td[i][2] &= ~(TOK_ACTIVE | (0x7FFFUL << 16));
    }
}

static RDCU_STATUS Suspend(void)
{
    return RdcuCoreEhci.CtlSuspend(Ctl);
}

static RDCU_STATUS Resume(void)
{
    return RdcuCoreEhci.CtlResume(Ctl);
}

static int Running(void)
{
    return Run && (MCmd & CMD_RS) && Hc->Running;
}

/* a function on root port 1, enumerated, with a bulk and an interrupt IN
   pipe and a transfer outstanding on each */
static USB_DEV *FunctionWithTransfers(void)
{
    USB_DEV *d;

    MdNew(0, 1, 0, 0);
    if (!StartedUp()) {
        return NULL;
    }
    d = RootDev(1);
    CHECK(d != NULL && d->Ready, "the function enumerated on root port 1");
    if (d == NULL) {
        return NULL;
    }
    OpenPipe(&PBulk, d, 2, USB_EP_BULK, 512);
    OpenPipe(&PInt, d, 1, USB_EP_INTERRUPT, 64);
    Completed = 0;
    SubmitIn(&XBulk, &PBulk, 0, 512);
    SubmitIn(&XInt, &PInt, 1, 64);
    ResetRecord();
    return d;
}

/* ---- Cases --------------------------------------------------------------- */

/* (1) */
static void DeviceKept(void)
{
    USB_DEV *d;
    UCHAR addr;
    void *qb, *qi;
    int pres, abs;

    Machine("(1) a device kept across D3hot to D0", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    addr = d->Address;
    qb = PBulk.HcPriv;
    qi = PInt.HcPriv;
    pres = Host.Presents;
    abs = Host.Absents;
    CHECK(Suspend() == RDCU_OK, "suspended");
    CHECK(Hc->Sleeping == USB_SLEEP_KEPT && d->Sleeping && Hc->Running, "marked sleeping, still running");
    CHECK(SuspMarked, "marked before the first port is suspended");
    CHECK(MHalted() && E->Asleep, "halted, marked asleep");
    CHECK(SchedOffSeq != 0 && SchedOffSeq < SuspFirstSeq, "the schedules off before any Suspend write");
    CHECK(SuspFirstSeq != 0 && LastSuspWriteSeq < RsClearSeq, "every Suspend write before Run/Stop cleared");
    CHECK((MPort[1] & PORT_SUSPEND) && (MPort[1] & PORT_PED), "the device's port suspended");
    CHECK(ConfigWrites == 0, "CONFIGFLAG never written");
    CHECK(SlCount("ehci: suspended, 1 port(s) suspended") == 1, "logged");
    CHECK(XBulk.Busy && XInt.Busy && Completed == 0, "both transfers still busy, not called back");
    D3hotToD0();
    FhSetClock(Ms() + 500);
    CHECK(Resume() == RDCU_OK, "resumed");
    CHECK(RootDev(1) == d && d->InUse && !d->Gone && d->Address == addr, "the same device, its address kept");
    CHECK(PBulk.HcPriv == qb && PInt.HcPriv == qi && PBulk.Opened && PInt.Opened, "its pipes kept");
    CHECK(Host.Presents == pres && Host.Absents == abs, "no detach, no change told");
    CHECK(Hc->Sleeping == 0 && d->Sleeping == 0, "the marks cleared");
    CHECK(Running() && (MCmd & CMD_SCHED) == CMD_SCHED, "running, both schedules on");
    CHECK(MPerBase == E->FramesPhys && MAsync == E->AsyncHead.QhPhys, "the list bases written back");
    CHECK(ListWriteSeq != 0 && ListWriteSeq < RsSetSeq, "the list bases written before Run/Stop");
    CHECK(IntrWriteSeq == RsSetSeq + 1, "USBINTR written back next to Run/Stop, in its hold");
    CHECK(!FprOffHalted && FprOffMs != 0, "Force Port Resume ended only while running");
    CHECK(FprMarked, "still marked while the port resumes");
    CHECK(FprOffMs - FprOnMs >= 20, "at least 20 ms after its 1");
    CHECK(FprOnMs - SuspendedMs >= 10, "at least 10 ms after the port read suspended");
    CHECK(SchedOnMs - ResumeEndMs >= 10, "the schedules enabled at least 10 ms after the resume ended");
    CHECK(!(MPort[1] & (PORT_SUSPEND | PORT_FPR)) && (MPort[1] & PORT_PED), "the port out of suspend, enabled");
    CHECK(XBulk.Busy && XInt.Busy && Completed == 0, "both transfers still busy after the resume");
    RetireQ(&PBulk);
    RetireQ(&PInt);
    Deferred();
    CHECK(!XBulk.Busy && !XInt.Busy && XBulk.Status == USB_OK && XInt.Status == USB_OK && Completed == 2,
          "both completed after the resume");
    CHECK(SlCount("ehci: resumed, 1 port(s) resumed") == 1, "logged");
    Down();
    NoViolation();
}

/* (2) and (19) */
static void LostState(int Kind)
{
    static const char *const name[] = {
        "(2) the state lost: power lost",
        "(2) the state lost: the firmware's HCRESET",
        "(2) the state lost: found running with another list base",
        "(2) the state lost: HCSPARAMS altered",
        "(2) found running, does not halt"
    };
    USB_DEV *d;
    int dets;
    RDCU_STATUS rc;

    Machine(name[Kind], 1, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    CHECK(Suspend() == RDCU_OK, "suspended");
    switch (Kind) {
    case 0:
    case 1:
        /* the firmware's HCRESET leaves CONFIGFLAG and the ports as power
           lost does (EHCI 1.0, sections 2.3.8 and 4.1) */
        PowerLost();
        DevicesForget();
        break;
    case 2:
    case 4:
        D3hotToD0();
        MCmd = CMD_RS | CMD_ASE;
        Run = 1;
        MAsync = 0x00ABC000UL;
        MHaltNever = (Kind == 4);
        break;
    default:
        D3hotToD0();
        MHcs ^= 0x00000100UL;
        break;
    }
    dets = Detaches();
    rc = Resume();
    if (Kind == 4) {
        CHECK(rc == RDCU_E_FAILED, "refused, the controller stopped");
        CHECK(!Hc->Running && Hc->DmaKept && Hc->Sleeping == 0, "stopped, kept, the marks cleared");
        CHECK(RootDev(1) == NULL && Detaches() == dets + 1, "its device detached");
        CHECK(SlCount("running at the resume") == 1 && SlCount("state lost") == 0,
              "logged as not halting, not as a lost state");
        MHaltNever = 0;
        Down();
        NoViolation();
        return;
    }
    CHECK(rc == RDCU_E_LOST, "RDCU_E_LOST, the halt proven");
    if (rc != RDCU_E_LOST) {
        Down();
        return;
    }
    CHECK(SlCount("ehci: state lost in the sleep") == 1, "logged");
    /* (19): stopped, not released */
    CHECK(!Hc->Running && Hc->Sleeping == 0 && FhDmaLive > 0 && E->Frames != NULL, "stopped, its schedule not freed");
    CHECK(RootDev(1) == NULL && Detaches() == dets + 1 && !XBulk.Busy && !XInt.Busy,
          "its device detached once, its transfers ended");
    /* the host: the close and the release, then the start again */
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(FhDmaLive == 0, "released by the host");
    if (Kind == 3) {
        MHcs ^= 0x00000100UL;
    }
    FhRestart(&Host);
    CHECK(StartIt() == RDCU_OK && Running(), "started again by the host");
    CHECK(MConfig == 1, "CONFIGFLAG 1 at the end");
    MPort[1] |= PORT_CSC;
    WorkPasses(1);
    CHECK(RootDev(1) != NULL && RootDev(1)->Ready, "the device enumerated again");
    Down();
    NoViolation();
}

/* (3) */
static void ListBasesNotLoss(void)
{
    USB_DEV *d;

    Machine("(3) the list bases read as a pattern after D3hot to D0: not a loss", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    CHECK(Suspend() == RDCU_OK, "suspended");
    D3hotToD0();
    CHECK(MPerBase == PATTERN && MConfig == 1, "the pattern read, CONFIGFLAG 1");
    CHECK(Resume() == RDCU_OK && RootDev(1) == d, "resumed, the device kept");
    CHECK(MPerBase == E->FramesPhys && MAsync == E->AsyncHead.QhPhys, "the list bases written back");
    Down();
    NoViolation();
}

/* (4) */
static int StuckPort;
static void PortStuck(void)
{
    if (StuckPort) {
        MPort[StuckPort] |= PORT_SUSPEND | PORT_FPR;
    }
}

static void PerPort(int Stuck)
{
    static const char *const name[] = {
        "(4) one of two devices unplugged in the sleep",
        "(4) a port whose Suspend does not clear at the resume",
        "(4) a device replugged in the sleep: connected, enabled, its connect change set"
    };
    USB_DEV *a, *b;
    int dets;

    Machine(name[Stuck], 0, 0x8086, 0x24CD);
    MdNew(0, 1, 0, 0);
    MdNew(0, 2, 0, 0);
    if (!StartedUp()) {
        Down();
        return;
    }
    a = RootDev(1);
    b = RootDev(2);
    CHECK(a != NULL && b != NULL, "two devices");
    CHECK(Suspend() == RDCU_OK, "suspended");
    D3hotToD0();
    if (Stuck == 0) {
        MPort[2] = PORT_PP | PORT_CSC;
        Md[1].Plugged = 0;
    } else if (Stuck == 1) {
        StuckPort = 2;
        OnFprZero = PortStuck;
    } else {
        MPort[2] |= PORT_CSC;
    }
    dets = Detaches();
    CHECK(Resume() == RDCU_OK, "resumed");
    CHECK(RootDev(1) == a && !a->Gone, "the other device kept");
    CHECK(RootDev(2) == NULL && Detaches() == dets + 1, "that one detached");
    if (Stuck == 1) {
        CHECK(SlCount("port 2 did not leave suspend") == 1 && !(MPort[2] & PORT_PED), "logged, its port disabled");
    }
    StuckPort = 0;
    OnFprZero = NULL;
    Down();
    NoViolation();
}

/* (5) */
static void ChipFixes(int Which)
{
    static const char *const name[] = {
        "(5) the chip fixes: an SB700 with the revision given by the host",
        "(5) the chip fixes: an SB700, the revision found by the scan",
        "(5) the chip fixes: a VT6212",
        "(5) the chip fixes: another controller"
    };
    RDCU_U32 vendor = 0x8086, device = 0x24CD;

    if (Which <= 1) {
        vendor = 0x1002;
        device = 0x4396;
    } else if (Which == 2) {
        vendor = 0x1106;
        device = 0x3104;
    }
    Machine(name[Which], 0, vendor, device);
    if (Which == 0) {
        Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0x3B;
    } else if (Which == 1) {
        /* the SMBus function at 00:14.0, the last device the scan reads */
        Host.ReadAtBdf = 0x14UL << 3;
        memset(Host.ReadAtCfg, 0, sizeof(Host.ReadAtCfg));
        Host.ReadAtCfg[0] = 0x02;
        Host.ReadAtCfg[1] = 0x10;
        Host.ReadAtCfg[2] = 0x85;
        Host.ReadAtCfg[3] = 0x43;
        Host.ReadAtCfg[8] = 0x3B;
    } else if (Which == 2) {
        Host.Pci[8] = 0x62;
    }
    MdNew(0, 1, 0, 0);
    if (!StartedUp()) {
        Down();
        return;
    }
    if (Which <= 1) {
        CHECK(Host.Pci[0x53] & 0x08, "53h bit 3 set at the start");
    }
    if (Which == 2) {
        CHECK(Host.Pci[0x4B] & 0x20, "4Bh bit 5 set at the start");
    }
    CHECK(Suspend() == RDCU_OK, "suspended");
    D3hotToD0();
    /* the revision another function reads now is not the start's: the
       resume uses the one kept, reading no other function */
    Host.ReadAtCfg[8] = 0x00;
    Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0x00;
    ResetRecord();
    CHECK(Resume() == RDCU_OK, "resumed");
    if (Which <= 1) {
        CHECK(Host.Pci[0x53] & 0x08, "53h bit 3 set again at the resume, the start's revision kept");
        CHECK(FirstCfgFixSeq != 0 && FirstCfgFixSeq < FirstOpWriteSeq, "before any register write");
    } else if (Which == 2) {
        CHECK(Host.Pci[0x4B] & 0x20, "4Bh bit 5 set again at the resume");
        CHECK(FirstCfgFixSeq != 0 && FirstCfgFixSeq < FirstOpWriteSeq, "before any register write");
    } else {
        CHECK(Host.Pci[0x4B] == 0 && Host.Pci[0x53] == 0 && FirstCfgFixSeq == 0, "neither offset touched");
    }
    Down();
    NoViolation();
}

/* the legacy support capability at 68h, owned by the OS; the firmware
   lets go when OS Owned is written */
static void Legacy(void)
{
    MHcc = 0x00006801UL;               /* EECP 68h */
    Host.Pci[0x68] = 0x01;
    Host.Pci[0x6B] = 0x01;
}

/* (6) */
static void Handoff(void)
{
    Machine("(6) the firmware took the controller back in the sleep: the hand-off made again", 0, 0x8086, 0x24CD);
    Legacy();
    MdNew(0, 1, 0, 0);
    if (!StartedUp()) {
        Down();
        return;
    }
    CHECK(Suspend() == RDCU_OK, "suspended");
    D3hotToD0();
    Host.Pci[0x6B] = 0;
    Host.Pci[0x6A] = 0x01;
    ResetRecord();
    CHECK(Resume() == RDCU_OK, "resumed");
    CHECK((Host.Pci[0x6B] & 1) && !(Host.Pci[0x6A] & 1), "OS Owned again, BIOS Owned released");
    CHECK(SlCount("BIOS handoff done") == 1, "the hand-off made");
    CHECK(HandoffSeq != 0 && HandoffSeq < FirstOpWriteSeq, "before any operational register is written");
    Down();
    NoViolation();
}

/* (6) the controller gone while the firmware still holds it: all ones in
   the capability is a removal, nothing written after it */
static void HandoffGone(void)
{
    Machine("(6) all ones during the hand-off's wait for the firmware", 0, 0x8086, 0x24CD);
    Legacy();
    MdNew(0, 1, 0, 0);
    if (!StartedUp()) {
        Down();
        return;
    }
    CHECK(Suspend() == RDCU_OK, "suspended");
    D3hotToD0();
    Host.Pci[0x6B] = 0;
    Host.Pci[0x6A] = 0x01;
    FirmwareHolds = 1;
    DieAtHandoff = 1;
    WritesDead = 0;
    CHECK(Resume() == RDCU_E_GONE, "RDCU_E_GONE");
    CHECK(Hc->Removed && Hc->DmaKept && !Hc->Running, "marked removed and kept, stopped");
    CHECK(CfgWritesDead() == 0 && WritesDead == 0, "nothing written after the read of all ones");
    CHECK(SlCount("forcing") == 0, "BIOS ownership not forced on a controller gone");
    Down();
    NoViolation();
}

/* (7) */
static void NotHalted(void)
{
    USB_DEV *d;
    int dets;

    Machine("(7) a halt not seen at the suspend", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d != NULL) {
        MHaltNever = 1;
        dets = Detaches();
        CHECK(Suspend() == RDCU_E_FAILED, "RDCU_E_FAILED");
        CHECK(!Hc->Running && Hc->DmaKept && Hc->Sleeping == 0, "stopped, kept, the marks cleared");
        CHECK(RootDev(1) == NULL && Detaches() == dets + 1, "its device detached");
        CHECK(SlCount("did not halt at the suspend") == 1, "logged");
        MHaltNever = 0;
    }
    Down();
    NoViolation();

    Machine("(7) all ones at the suspend", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d != NULL) {
        DeadAtSeq = Seq + 6;
        CHECK(Suspend() == RDCU_E_GONE, "RDCU_E_GONE");
        CHECK(Hc->Removed && Hc->DmaKept && !Hc->Running && Hc->Sleeping == 0, "marked removed and kept, stopped");
        CHECK(RootDev(1) == NULL, "its device detached");
        CHECK(WritesDead == 0, "nothing written after the first read of all ones");
    }
    Down();
    NoViolation();

    Machine("(7) all ones at the resume", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d != NULL) {
        CHECK(Suspend() == RDCU_OK, "suspended");
        Die();
        WritesDead = 0;
        CHECK(Resume() == RDCU_E_GONE, "RDCU_E_GONE");
        CHECK(Hc->Removed && Hc->DmaKept && !Hc->Running && Hc->Sleeping == 0, "stopped as gone, kept");
        CHECK(RootDev(1) == NULL, "its device detached");
        CHECK(WritesDead == 0 && CfgWritesDead() == 0, "nothing written to it");
    }
    Down();
    NoViolation();
}

/* (8) */
static USB_ISO_PACKET SlPk[4];

static void IsoIn(USB_XFER *X, USB_PIPE *P)
{
    memset(X, 0, sizeof(*X));
    memset(SlPk, 0, sizeof(SlPk));
    SlPk[0].Length = 256;
    SlPk[0].Status = USB_ERR_BUSY;
    SlPk[1].Offset = 256;
    SlPk[1].Length = 256;
    SlPk[1].Status = USB_ERR_BUSY;
    X->Pipe = P;
    X->Buf = SBuf[2];
    X->Phys = 0x00302000UL;
    X->Length = 512;
    X->DirIn = 1;
    X->Iso = SlPk;
    X->IsoCount = 2;
    X->IsoPolicy = RDCU_ISO_ASAP;
    X->Complete = Done;
}

static void WhileSleeping(void)
{
    USB_DEV *d;
    USB_XFER xi2;
    ULONG r0, w0;
    RDCU_U32 nb = 0;

    Machine("(8) while sleeping", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    OpenPipe(&PIso, d, 3, USB_EP_ISOCH, 256);
    OpenPipe(&PBulk2, d, 4, USB_EP_BULK, 512);
    IsoIn(&XIso, &PIso);
    CHECK(UsbSubmit(&XIso) == USB_OK && XIso.Busy, "an isochronous transfer outstanding");
    Completed = 0;
    CHECK(Suspend() == RDCU_OK, "suspended");
    Deferred();
    CHECK(!XIso.Busy && XIso.Status == USB_ERR_ABORTED && Completed == 1,
          "the isochronous transfer ended as aborted, called back by the deferred run after the suspend");
    PowerLow = 1;
    r0 = Reads;
    w0 = Writes;
    Deferred();
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(!RdcuCoreEhci.CtlInterrupt(Ctl), "the interrupt entry answers FALSE");
    FhSetContext(FH_CTX_WORK);
    FhSetClock(Ms() + 2500);
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    /* a control transfer submitted: queued in memory, run after the resume */
    memset(&XCtl, 0, sizeof(XCtl));
    d->Page[0] = 0x80;
    d->Page[1] = USB_REQ_GET_DESCRIPTOR;
    d->Page[2] = 0;
    d->Page[3] = USB_DT_DEVICE;
    d->Page[4] = d->Page[5] = 0;
    d->Page[6] = 18;
    d->Page[7] = 0;
    XCtl.Pipe = &d->Ep0;
    XCtl.SetupPhys = d->PagePhys;
    XCtl.Buf = d->Page + USB_DEV_DATA_OFF;
    XCtl.Phys = d->PagePhys + USB_DEV_DATA_OFF;
    XCtl.Length = 18;
    XCtl.DirIn = 1;
    XCtl.Complete = Done;
    CHECK(UsbSubmit(&XCtl) == USB_OK && XCtl.Busy, "a control transfer queued");
    xi2 = XIso;
    xi2.Busy = 0;
    CHECK(UsbSubmit(&xi2) == USB_ERR_BUSY && !xi2.Busy, "an isochronous submit refused, USB_ERR_BUSY");
    UsbCancelPipe(&PBulk);
    CHECK(!XBulk.Busy && XBulk.Status == USB_ERR_ABORTED, "a bulk cancel proven free at once, its transfer aborted");
    UsbCancelPipe(&PInt);
    CHECK(!XInt.Busy && XInt.Status == USB_ERR_ABORTED, "an interrupt cancel proven free, its transfer aborted");
    CHECK(UsbResetPipeToggle(&PBulk2) == USB_OK, "a bulk pipe reset");
    UsbClosePipe(&PBulk);
    UsbClosePipe(&PInt);
    TPipe[0] = TPipe[1] = NULL;
    CHECK(E->Kept == NULL, "every queue head proven free, none kept");
    CHECK(Reads == r0 && Writes == w0 && Faults == 0, "no register read or written while sleeping");
    PowerLow = 0;
    D3hotToD0();
    CHECK(Resume() == RDCU_OK, "resumed");
    RdcuSvcSleep(&Host, 2);
    CHECK(!XCtl.Busy && XCtl.Status == USB_OK, "the queued control transfer run after the resume");
    Down();
    NoViolation();
}

/* (9) */
static void HeldTransfers(void)
{
    USB_DEV *d;
    BOOLEAN before;
    OS_IRQL irql;
    int kicks;

    Machine("(9) a held transfer ended by the suspend's halt", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    OpenPipe(&PBulk2, d, 4, USB_EP_BULK, 512);
    CHECK(Submit(0, &PBulk2, 1) == USB_OK, "a transfer on client pages outstanding");
    Answer = 0;
    UsbCancelPipe(&PBulk2);
    Answer = 1;
    irql = HsLock(Hc);
    before = Hc->Ops->Retained(Hc, &Xf[0]);
    HsUnlock(Hc, irql);
    CHECK(before && Xf[0].Busy, "held after a doorbell not answered, retained");
    XfDone[0] = 0;
    kicks = Host.Kicks;
    CHECK(Suspend() == RDCU_OK, "suspended");
    CHECK(XfDone[0] == 0 && Host.Kicks > kicks, "a deferred run asked for what the suspend ended");
    Deferred();
    CHECK(!Xf[0].Busy && Xf[0].Status == USB_ERR_ABORTED && XfDone[0] == 1,
          "ended as aborted, called back by the deferred run after the suspend");
    irql = HsLock(Hc);
    before = Hc->Ops->Retained(Hc, &Xf[0]);
    HsUnlock(Hc, irql);
    CHECK(!before, "no longer retained");
    Down();
    NoViolation();
}

/* (10) */
/* Overdue: asleep past the hub's own poll of two seconds; otherwise
   resumed well within it, so that only the resume's word makes the hub
   read every port */
static void HubKept(int Overdue)
{
    USB_DEV *hub, *c1, *c2;
    ULONG hr, at;
    int dets;
    RDCU_U32 nb = 0;

    Machine(Overdue ? "(10) a hub kept, its poll overdue in the sleep" :
                      "(10) a hub kept, a child unplugged in the sleep unreported", 0, 0x8086, 0x24CD);
    MdNew(1, 1, 0, 0);
    MdNew(0, 0, 1, 0);
    MdNew(0, 0, 2, 0);
    if (!StartedUp()) {
        Down();
        return;
    }
    hub = RootDev(1);
    c1 = ChildOn(1);
    c2 = ChildOn(2);
    CHECK(hub != NULL && hub->IsHub && c1 != NULL && c2 != NULL, "the hub and two children enumerated");
    if (hub == NULL || c1 == NULL || c2 == NULL) {
        Down();
        return;
    }
    FhSetClock(Ms() + 2500);
    at = Ms();
    HubServiceAll(Hc);
    FhSetClock(at + 100);
    CHECK(Suspend() == RDCU_OK && c1->Sleeping && c2->Sleeping && hub->Sleeping, "suspended, every device marked");
    hr = HubGiven;
    if (Overdue) {
        FhSetClock(Ms() + 2500);
    }
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    CHECK(HubGiven == hr, "no request to the hub while it sleeps");
    D3hotToD0();
    HubSt[2] = 0x0100;
    HubCh[2] = 0;
    MdBehind(2)->Plugged = 0;
    dets = Detaches();
    CHECK(Resume() == RDCU_OK, "resumed");
    FhSetClock(Ms() + 100);
    CHECK(Overdue ? Ms() - at > 2000 : Ms() - at < 1500, "the hub's poll due or not, as the case says");
    HubServiceAll(Hc);
    CHECK(ChildOn(2) == NULL && Detaches() == dets + 1, "the unplugged child detached");
    CHECK(ChildOn(1) == c1 && !c1->Gone, "the child left plugged kept");
    CHECK(RootDev(1) == hub && !hub->Gone, "the hub kept");
    Down();
    NoViolation();
}

/* (11): a companion controller of the host's, its table's port read
   counted, nothing connected */
static ULONG CompReads;
static ULONG CompPortStatus(USB_HC *H, int Port) { (void)H; (void)Port; CompReads++; return 0; }
static HCD_OPS CompOps;
static USB_HC Comp;

static void Companions(int EhciFirst)
{
    ULONG pw;

    Machine(EhciFirst ? "(11) companions, the EHCI resumed first" : "(11) companions, the companion polled first", 1,
            0x8086, 0x24CD);
    MdNew(0, 1, 0, 0);
    if (!StartedUp()) {
        Down();
        return;
    }
    memset(&CompOps, 0, sizeof(CompOps));
    CompOps.Name = "UHCI";
    CompOps.PortStatus = CompPortStatus;
    memset(&Comp, 0, sizeof(Comp));
    Comp.Ops = &CompOps;
    Comp.Host = &Host;
    Comp.Type = HC_UHCI;
    Comp.Running = 1;
    Comp.NumPorts = 2;
    Comp.Ehci = Hc;
    /* a full-speed device on port 2, handed to the companion */
    MPort[2] = PORT_PP | PORT_CCS | PORT_OWNER;
    pw = PortWritesN[2];
    CHECK(Suspend() == RDCU_OK, "suspended");
    CHECK(PortWritesN[2] == pw, "nothing written to the companion's port");
    PowerLost();
    DevicesForget();
    CompReads = 0;
    if (!EhciFirst) {
        UsbPortPoll(&Comp);
        CHECK(CompReads == 0, "the companion's port poll reads nothing while the EHCI sleeps");
    }
    CHECK(Resume() == RDCU_E_LOST, "the EHCI's state lost");
    UsbPortPoll(&Comp);
    CHECK(CompReads > 0, "the companion polls once its EHCI no longer sleeps");
    Down();
    NoViolation();
}

/* (12) */
static void Refusals(void)
{
    ULONG r0, w0;

    Machine("(12) the refusals", 0, 0x8086, 0x24CD);
    CHECK(Suspend() == RDCU_E_BUSY, "not running: RDCU_E_BUSY");
    CHECK(Resume() == RDCU_E_BUSY, "not sleeping: RDCU_E_BUSY");
    MdNew(0, 1, 0, 0);
    if (!StartedUp()) {
        Down();
        return;
    }
    r0 = Reads;
    w0 = Writes;
    Hc->Removed = 1;
    CHECK(Suspend() == RDCU_E_GONE, "removed: RDCU_E_GONE");
    Hc->Removed = 0;
    Hc->Failed = 1;
    CHECK(Suspend() == RDCU_E_FAILED, "failed: RDCU_E_FAILED");
    Hc->Failed = 0;
    Hc->DmaKept = 1;
    CHECK(Suspend() == RDCU_E_FAILED, "kept: RDCU_E_FAILED");
    Hc->DmaKept = 0;
    CHECK(Resume() == RDCU_E_BUSY, "not sleeping: RDCU_E_BUSY");
    CHECK(Reads == r0 && Writes == w0 && Hc->Sleeping == 0 && RootDev(1) != NULL, "nothing changed");
    CHECK(Suspend() == RDCU_OK, "suspended");
    r0 = Reads;
    CHECK(Suspend() == RDCU_E_BUSY && Reads == r0 && Hc->Sleeping == USB_SLEEP_KEPT,
          "sleeping: RDCU_E_BUSY, nothing changed");
    Down();
    NoViolation();
}

/* (13) */
static void StopWhileSleeping(void)
{
    USB_DEV *d;
    int dets;

    Machine("(13) a stop while sleeping", 1, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    CHECK(Suspend() == RDCU_OK, "suspended");
    /* the host raises D0 before the stop; the detach reaches no register */
    dets = Detaches();
    Watching = 1;
    FirstOff = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    Watching = 0;
    CHECK(Detaches() == dets + 1 && RootDev(1) == NULL, "the device detached");
    CHECK(FirstOff == (0x10000UL | (OPB + EOP_USBSTS)), "the first register reached the stop's own read of USBSTS");
    CHECK(AccessAtDetach != 0 && Reads + Writes == AccessAtDetach, "no register reached from the detach on");
    CHECK(Hc->Sleeping == 0 && !Hc->Running, "the marks cleared, not running");
    CHECK(MConfig == 0, "CONFIGFLAG 0, a companion named");
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(FhDmaLive == 0, "released");
    RdcuCoreEhci.CtlDestroy(Ctl);
    Ctl = RDCU_NULL;
    Hc = NULL;
    E = NULL;
    UsbLogTap = NULL;
    NoViolation();
}

/* (14) */
static void CancelBulk(void) { UsbCancelPipe(&PBulk); }
static int SpawnInStep2;
static void SpawnCancelInStep2(void)
{
    if (!OnT2 && SpawnInStep2 && SchedOffSeq != 0 && RsClearSeq == 0 && !FhCtlHeld()) {
        SpawnInStep2 = 0;
        Spawn(CancelBulk);
    }
}
static void WatchRs(void) { if (!OnT2) WatchHalt = 1; }

static void CancelRace(int After)
{
    USB_DEV *d;
    ULONG db;
    RDCU_STATUS rc;

    Machine(After ? "(14) a cancel entering just after the suspend's marks" :
                    "(14) a cancel whose doorbell is rung just before the suspend's marks", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    OnRsClear = WatchRs;
    SleepYield = 1;
    if (!After) {
        Answer = 0;
        Spawn(CancelBulk);
        CHECK(T2Alive && E->RegUsers == 1 && Doorbells == 1, "the cancel in its doorbell's wait, counted");
    } else {
        AssLag = 5;
        SpawnInStep2 = 1;
        OnStsRead = SpawnCancelInStep2;
    }
    db = Doorbells;
    rc = Suspend();
    CHECK(rc == RDCU_OK, "suspended: its halt seen");
    CHECK(!T2Alive && E->RegUsers == 0, "returned only after the cancel's count was lowered");
    CHECK(RsWritesAfter == 0, "Run/Stop and the schedule enables clear after every write once cleared");
    CHECK(!XBulk.Busy && XBulk.Status == USB_ERR_ABORTED && E->Kept == NULL,
          "the queue head proven free, the transfer aborted");
    if (After) {
        CHECK(SpawnInStep2 == 0, "the cancel entered after the marks, before Run/Stop was cleared");
        CHECK(Doorbells == db, "no doorbell rung after the marks");
    }
    Answer = 1;
    SpawnInStep2 = 0;
    OnStsRead = NULL;
    OnRsClear = NULL;
    Down();
    NoViolation();
}

static void CancelNeverEnds(void)
{
    USB_DEV *d;

    Machine("(14) a doorbell whose wait outlasts the drain", 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    Answer = 0;
    HoldT2 = 1;
    Spawn(CancelBulk);
    CHECK(T2Alive && E->RegUsers == 1, "the cancel held in its wait, counted");
    CHECK(EhciSuspend(Hc) == USB_ERR_DMAKEPT && Hc->DmaKept, "the core's suspend: USB_ERR_DMAKEPT, kept");
    CHECK(SlCount("register user(s) still in flight") == 1, "logged");
    HoldT2 = 0;
    Join();
    Answer = 1;
    EhciCtlClearMarks(Hc);
    Down();
    NoViolation();
}

/* (15) */
static void IrqAfter(void)
{
    ULONG r0;
    RDCU_BOOL rc;

    Machine("(15) an interrupt entered after the suspend", 0, 0x8086, 0x24CD);
    Start.IrqMode = RDCU_IRQ_LINE;
    MdNew(0, 1, 0, 0);
    if (!StartedUp()) {
        Down();
        return;
    }
    CHECK(Hc->Irq.Live && MIntr != 0, "the interrupts on");
    MSts |= STS_USBINT;
    CHECK(Suspend() == RDCU_OK, "the suspend returns");
    PowerLow = 1;
    Faults = 0;
    r0 = Reads;
    FhSetContext(FH_CTX_INTERRUPT);
    rc = RdcuCoreEhci.CtlInterrupt(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(!rc, "a handler entered after the suspend answers FALSE");
    CHECK(Faults == 0 && Reads == r0, "and reads no register after power is lowered");
    PowerLow = 0;
    Down();
    NoViolation();
}

/* (16) a host system error raised as the suspend halts the controller */
static void RaiseHse(void) { if (!OnT2) MSts |= STS_HSE; }

static void CausePending(int Hse)
{
    static const char *const name[] = {
        "(16) causes pending at the suspend",
        "(16) a host system error pending at the suspend",
        "(16) a host system error a handler acknowledged and kept",
        "(16) a host system error raised after the suspend's first read"
    };
    USB_DEV *d;
    RDCU_STATUS rc;

    Machine(name[Hse], 0, 0x8086, 0x24CD);
    Start.IrqMode = RDCU_IRQ_LINE;
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    CHECK(MIntr == STS_INTR, "the interrupts enabled");
    MSts |= STS_USBINT | STS_PCD | (Hse == 1 ? STS_HSE : 0);
    if (Hse == 2) {
        (void)RdcuSvcAtomicXchg(&E->FatalWord, 1);
    }
    if (Hse == 3) {
        OnRsClear = RaiseHse;
    }
    RetireQ(&PBulk);
    Completed = 0;
    rc = Suspend();
    OnRsClear = NULL;
    if (Hse) {
        CHECK(rc == RDCU_E_FAILED && Hc->Failed && !Hc->Running, "refused, failed and stopped");
        CHECK(SlCount("host system error") == 1, "logged as the controller's failure");
        Down();
        NoViolation();
        return;
    }
    CHECK(rc == RDCU_OK, "suspended");
    Deferred();
    CHECK((MSts & 0x3F) == 0 && !Line(), "no cause left, the line deasserted");
    CHECK(MIntr == 0, "the interrupts masked");
    CHECK(!XBulk.Busy && XBulk.Status == USB_OK && Completed == 1, "the completed transfer ended and called back");
    Down();
    NoViolation();
}

/* (17) */
static void ClearTt(int Variant)
{
    static const char *const name[] = {
        "(17) a Clear TT Buffer request reported during the sleep",
        "(17) a Clear TT Buffer request, its hub detached at the resume",
        "(17) a Clear TT Buffer request queued before the suspend"
    };
    USB_DEV *fs, *hub;
    UCHAR a;
    ULONG seen;
    RDCU_U32 nb = 0;

    Machine(name[Variant], 0, 0x8086, 0x24CD);
    MdNew(1, 1, 0, 0);
    MdNew(0, 0, 3, 1);
    if (!StartedUp()) {
        Down();
        return;
    }
    hub = RootDev(1);
    fs = ChildOn(3);
    CHECK(fs != NULL && fs->TtHub == hub, "a full-speed device behind the hub's translator");
    if (fs == NULL) {
        Down();
        return;
    }
    OpenPipe(&PBulk, fs, 2, USB_EP_BULK, 64);
    SubmitIn(&XBulk, &PBulk, 0, 64);
    a = fs->Address;
    if (Variant == 2) {
        UsbCancelPipe(&PBulk);
        CHECK(PBulk.TtHold & USB_TT_HELD, "queued before the suspend, the pipe held");
    }
    CHECK(Suspend() == RDCU_OK, "suspended");
    if (Variant != 2) {
        UsbCancelPipe(&PBulk);
        CHECK(PBulk.TtHold & USB_TT_HELD, "the cancel's report queued, the pipe held");
    }
    seen = ClearTtSeen;
    HubGiven = 0;
    FhSetClock(Ms() + 2500);
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    CHECK(ClearTtSeen == seen && HubGiven == 0, "not sent during the sleep, no request given to the hub");
    CHECK((PBulk.TtHold & USB_TT_HELD) && (Hc->AddrMap[a >> 3] & (1 << (a & 7))),
          "the pipe still held, its address taken");
    D3hotToD0();
    if (Variant == 1) {
        MPort[1] = PORT_PP | PORT_CSC;
        Md[0].Plugged = 0;
    }
    CHECK(Resume() == RDCU_OK, "resumed");
    if (Variant == 1) {
        CHECK(RootDev(1) == NULL && ClearTtSeen == seen, "the hub detached, its entry ended unsent");
        Down();
        NoViolation();
        return;
    }
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    CHECK(ClearTtSeen == seen + 1, "sent by the first pass after the resume");
    CHECK(PBulk.TtHold == 0, "the pipe released");
    Down();
    NoViolation();
}

/* (18) */
static int DeadPoint;
static int FprSeen;
static void DieAtMs(void) { if (DeadPoint == 2 && FprOnMs != 0 && !Dead && ++FprSeen == 5) Die(); }
static void DieAtFpr(void) { if (DeadPoint == 3) Die(); }

static void RemovalInResume(int Point)
{
    static const char *const name[] = {
        "(18) gone at the resume's first read of configuration space",
        "(18) gone at the start's wait",
        "(18) gone during the port resume's 20 ms",
        "(18) gone at the read-back of Force Port Resume",
        "(18) gone at the schedules' wait"
    };
    USB_DEV *d;
    RDCU_STATUS rc;
    ULONG w0;

    Machine(name[Point], 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    CHECK(Suspend() == RDCU_OK, "suspended");
    D3hotToD0();
    DeadPoint = Point;
    FprSeen = 0;
    WritesDead = 0;
    w0 = Writes;
    switch (Point) {
    case 0: Host.PciFail = RDCU_E_IO; CfgWritesAtDeath = Host.PciWrites; break;
    case 2: OnWaitMs = DieAtMs; break;
    case 3: OnFprZero = DieAtFpr; break;
    default: break;
    }
    /* at 1 and 4, Run/Stop or the schedules' enable the last write it
       takes, the wait after it reading all ones */
    RunDiesAt = (Point == 1) ? 1 : (Point == 4 ? 2 : 0);
    rc = Resume();
    RunDiesAt = 0;
    CHECK(rc == RDCU_E_GONE, "RDCU_E_GONE, never RDCU_OK");
    CHECK(Hc->Removed && Hc->DmaKept && !Hc->Running, "marked removed and kept, stopped");
    CHECK(RootDev(1) == NULL, "its device detached");
    if (Point == 0) {
        /* its configuration space alone read all ones: nothing written,
           to its registers or its configuration space */
        CHECK(Writes == w0 && Host.PciWrites == CfgWritesAtDeath, "nothing written after the first read of all ones");
    } else {
        CHECK(WritesDead == 0 && CfgWritesDead() == 0, "nothing written after the first read of all ones");
    }
    OnWaitMs = NULL;
    OnFprZero = NULL;
    DeadPoint = 0;
    Down();
    NoViolation();
}

/* (20) the host's halt interleaved */
static int SpawnHaltAtFpr, SpawnHaltAtHalt, HaltDuringDetect, HaltAtFallback, ReleaseAfterFpr;

static void HaltAtFprMs(void)
{
    if (SpawnHaltAtFpr && FprOnMs != 0 && !OnT2 && !FhCtlHeld()) {
        SpawnHaltAtFpr = 0;
        HoldT2 = 1;
        ReleaseAtMs = ReleaseAfterFpr;
        ArmHalt(PT_NONE, 0);
        Spawn(HaltFn);
    } else if (!SpawnHaltAtFpr) {
        ReleaseCount();
    }
}

/* the halt between the suspend's step 4 and step 6: at the read that sees
   the suspend's halt */
static void HaltAtHaltSeen(void)
{
    if (SpawnHaltAtHalt && !OnT2 && RsClearSeq != 0 && MHalted() && !FhCtlHeld()) {
        SpawnHaltAtHalt = 0;
        ArmHalt(PT_NONE, 0);
        Spawn(HaltFn);
    }
    if (HaltDuringDetect && !OnT2 && !FhCtlHeld()) {
        HaltDuringDetect = 0;
        HaltAnswer = RdcuCoreEhci.CtlHalt(Ctl);
        HaltDone = 1;
    }
}

static void HaltAtFallbackRead(void)
{
    if (HaltAtFallback && !OnT2 && RsSetSeq != 0 && !FhCtlHeld()) {
        HaltAtFallback = 0;
        HaltAnswer = RdcuCoreEhci.CtlHalt(Ctl);
        HaltDone = 1;
    }
}

static void HaltWatch(void) { if (OnT2 && Halting) WatchHalt = 1; }

static void HostHaltCase(int Sub)
{
    static const char *const name[] = {
        "(20 i) the halt entered before the suspend's marks, held in its loop",
        "(20 ii) the halt held past the drain's bound",
        "(20 iii) the halt seen between the suspend's steps 4 and 6",
        "(20 iv) the halt made during the sleep",
        "(20 v) the halt made during the resume's detection",
        "(20 vi) the halt after the resume's Run/Stop write, held across its answer",
        "(20 vi) the same, held past 100 ms, the controller kept and unmapped",
        "(20 vii) no host halt: the marks told apart",
        "(20 viii) the halt made before the fallback's halt of a controller that did not run"
    };
    USB_DEV *d;
    ULONG rsw, n0;
    RDCU_STATUS rc;

    Machine(name[Sub], 0, 0x8086, 0x24CD);
    d = FunctionWithTransfers();
    if (d == NULL) {
        Down();
        return;
    }
    HaltAnswer = RDCU_FALSE;
    HaltDone = 0;
    switch (Sub) {
    case 0:
    case 1:
        HoldT2 = 1;
        ArmHalt(PT_NONE, 0);
        Spawn(HaltFn);
        CHECK(T2Alive && E->RegUsers == 1 && E->HostHalt, "the halt in its loop, counted, its mark set");
        ReleaseAtMs = (Sub == 0) ? 5 : 0;
        OnWaitMs = ReleaseCount;
        if (Sub == 0) {
            rc = Suspend();
            CHECK(!T2Alive && HaltDone && HaltAnswer == RDCU_TRUE, "the halt let go during the drain, seen");
            CHECK(rc == RDCU_E_FAILED, "then refused, the controller stopped");
            CHECK(!Hc->Running && Hc->Sleeping == 0 && RootDev(1) == NULL, "stopped by the shared layer, its device detached");
            CHECK(!E->Asleep, "no Asleep set");
            n0 = Reads + Writes;
            PowerLow = 1;
            Faults = 0;
            Deferred();
            CHECK(Faults == 0 && Reads + Writes == n0, "no register access after the suspend returns");
            PowerLow = 0;
        } else {
            CHECK(EhciSuspend(Hc) == USB_ERR_DMAKEPT && Hc->DmaKept, "the core's suspend: USB_ERR_DMAKEPT, kept");
            CHECK(T2Alive && E->RegUsers == 1, "the halt still in its loop");
            CHECK(EhciRelease(Hc) == USB_ERR_BUSY && Hc->Priv != NULL && E->FramesPhys != 0,
                  "a release while it is counted refused, nothing freed");
            HoldT2 = 0;
            Join();
            CHECK(E->RegUsers == 0, "the count lowered when the halt ends");
            EhciCtlClearMarks(Hc);
        }
        break;
    case 2:
        OnStsRead = HaltAtHaltSeen;
        SpawnHaltAtHalt = 1;
        rc = Suspend();
        CHECK(HaltDone && HaltAnswer == RDCU_TRUE, "the halt made after the suspend saw its halt");
        CHECK(rc == RDCU_E_FAILED && !Hc->Running && RootDev(1) == NULL, "refused, stopped, its device detached");
        break;
    case 3:
        CHECK(Suspend() == RDCU_OK, "suspended");
        PowerLow = 1;
        Faults = 0;
        CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE && Faults == 0,
              "the halt in the low-power state: not proven, no register touched");
        CHECK(E->RegUsers == 0, "its count lowered");
        PowerLow = 0;
        D3hotToD0();
        rsw = RsSetSeq;
        rc = Resume();
        CHECK(rc == RDCU_E_FAILED, "the resume refused");
        CHECK(RsSetSeq == rsw, "Run/Stop never written");
        CHECK(!Hc->Running && RootDev(1) == NULL, "stopped, its device detached");
        break;
    case 4:
        CHECK(Suspend() == RDCU_OK, "suspended");
        PowerLost();
        DevicesForget();
        OnStsRead = HaltAtHaltSeen;
        HaltDuringDetect = 1;
        rsw = RsSetSeq;
        rc = Resume();
        CHECK(HaltDone && HaltAnswer == RDCU_TRUE, "the halt made during the detection");
        CHECK(rc == RDCU_E_FAILED, "refused, never RDCU_E_LOST");
        CHECK(RsSetSeq == rsw, "Run/Stop never written");
        CHECK(!Hc->Running && RootDev(1) == NULL, "stopped, its device detached");
        break;
    case 5:
    case 6:
        CHECK(Suspend() == RDCU_OK, "suspended");
        D3hotToD0();
        OnRsClear = HaltWatch;
        SpawnHaltAtFpr = 1;
        /* let go, at 5, once the resume's answer waits for it */
        ReleaseAfterFpr = (Sub == 5) ? 30 : 0;
        OnWaitMs = HaltAtFprMs;
        if (Sub == 5) {
            rc = Resume();
            CHECK(HaltDone || T2Alive, "the halt entered during the port resume");
            CHECK(RsWritesAfter == 0, "no write of Run/Stop or a schedule enable after the halt cleared them");
            CHECK(!FprOffHalted, "no Force Port Resume ended on the controller the host halted");
            CHECK(!T2Alive && HaltDone && HaltAnswer == RDCU_TRUE, "the resume returned only after the halt ended");
            CHECK(rc == RDCU_E_FAILED, "refused, never RDCU_OK");
            CHECK(!Hc->Running && RootDev(1) == NULL, "stopped by the shared layer after it");
            n0 = Seq;
            RdcuCoreEhci.CtlClose(Ctl);
            RdcuCoreEhci.CtlRelease(Ctl);
            CHECK(FhDmaLive == 0 && LastHaltAccessSeq != 0 && LastHaltAccessSeq <= n0,
                  "released by the host after the halt's last access");
        } else {
            CHECK(EhciResume(Hc) == USB_ERR_DMAKEPT && Hc->DmaKept, "held past 100 ms: USB_ERR_DMAKEPT");
            CHECK(RsWritesAfter == 0, "no write of Run/Stop or a schedule enable after the halt cleared them");
            CHECK(!FprOffHalted, "no Force Port Resume ended on the controller the host halted");
            CHECK(T2Alive && E->RegUsers == 1, "the halt still counted");
            CHECK(EhciRelease(Hc) == USB_ERR_BUSY && Hc->Priv != NULL && E->FramesPhys != 0,
                  "the release refused, nothing freed");
            Hc->Removed = 1;
            Unmapped = 1;
            Faults = 0;
            HoldT2 = 0;
            Join();
            CHECK(HaltDone && HaltAnswer == RDCU_FALSE, "the halt reads Removed and answers not proven");
            CHECK(Faults == 0, "no access after the window is unmapped");
            CHECK(E->RegUsers == 0, "its count lowered");
            Unmapped = 0;
            EhciCtlClearMarks(Hc);
        }
        break;
    case 8:
        CHECK(Suspend() == RDCU_OK, "suspended");
        D3hotToD0();
        RunNever = 1;
        HaltAtFallback = 1;
        OnCmdRead = HaltAtFallbackRead;
        rc = Resume();
        CHECK(HaltAtFallback == 0 && HaltDone && HaltAnswer == RDCU_TRUE, "the halt made at the fallback's read of USBCMD");
        CHECK(rc == RDCU_E_FAILED, "refused, never RDCU_E_LOST");
        CHECK(!Hc->Running && RootDev(1) == NULL, "stopped, its device detached");
        RunNever = 0;
        OnCmdRead = NULL;
        break;
    default:
        CHECK(Suspend() == RDCU_OK, "suspended");
        CHECK(E->Suspending && E->Asleep && !E->HostHalt && !E->CoreHalt, "the suspend's own marks alone");
        D3hotToD0();
        CHECK(Resume() == RDCU_OK && Running() && RootDev(1) == d, "the resume restarts the controller, its device kept");
        CHECK(!E->Suspending && !E->Asleep && !E->HostHalt, "the marks cleared");
        break;
    }
    Join();
    OnStsRead = NULL;
    OnRsClear = NULL;
    OnWaitMs = NULL;
    HoldT2 = 0;
    ReleaseAtMs = 0;
    if (Sub == 5) {
        RdcuCoreEhci.CtlDestroy(Ctl);
        Ctl = RDCU_NULL;
        Hc = NULL;
        E = NULL;
        UsbLogTap = NULL;
    } else {
        Down();
    }
    NoViolation();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    DeviceKept();
    LostState(0);
    LostState(1);
    LostState(2);
    LostState(3);
    LostState(4);
    ListBasesNotLoss();
    PerPort(0);
    PerPort(1);
    PerPort(2);
    ChipFixes(0);
    ChipFixes(1);
    ChipFixes(2);
    ChipFixes(3);
    Handoff();
    HandoffGone();
    NotHalted();
    WhileSleeping();
    HeldTransfers();
    HubKept(0);
    HubKept(1);
    Companions(0);
    Companions(1);
    Refusals();
    StopWhileSleeping();
    CancelRace(0);
    CancelRace(1);
    CancelNeverEnds();
    IrqAfter();
    CausePending(0);
    CausePending(1);
    CausePending(2);
    CausePending(3);
    ClearTt(0);
    ClearTt(1);
    ClearTt(2);
    RemovalInResume(0);
    RemovalInResume(1);
    RemovalInResume(2);
    RemovalInResume(3);
    RemovalInResume(4);
    HostHaltCase(0);
    HostHaltCase(1);
    HostHaltCase(2);
    HostHaltCase(3);
    HostHaltCase(4);
    HostHaltCase(5);
    HostHaltCase(6);
    HostHaltCase(7);
    HostHaltCase(8);
    if (Fails == 0) {
        printf("test_ehci_ctsleep: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ehci_ctsleep: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
