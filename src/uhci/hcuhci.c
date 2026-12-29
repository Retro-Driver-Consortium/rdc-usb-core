/*
 * hcuhci.c - UHCI host controller driver (low and full speed).
 *
 * Every pipe owns a queue head linked into a fixed skeleton:
 * frame list -> interrupt QHs -> control QHs -> bulk QHs. The interrupt
 * QHs hang under the nodes of a static tree of 63 QHs with 32 leaves, each
 * under the node of its polling period (design record 0021), and each
 * interrupt and isochronous endpoint's bus time is charged against 90% of
 * the frame, the endpoint refused when it does not fit (design record
 * 0022). Transfer descriptors are processed depth first; data toggles are
 * kept in software. Each start notes whether the firmware had the
 * controller and resets the bus globally before the controller's reset;
 * a stopped controller is given back to the firmware by UsbBiosReturn
 * (design record 0043).
 */

#include "usbnt.h"

#define UR_USBCMD       0x00
#define UR_USBSTS       0x02
#define UR_USBINTR      0x04
#define UR_FRNUM        0x06
#define UR_FRBASE       0x08
#define UR_SOFMOD       0x0C
#define UR_PORTSC(n)    (0x10 + 2 * ((n) - 1))

#define CMD_RS          0x0001
#define CMD_HCRESET     0x0002
#define CMD_GRESET      0x0004
#define CMD_EGSM        0x0008
#define CMD_FGR         0x0010
#define CMD_CF          0x0040
#define CMD_MAXP        0x0080

#define STS_USBINT      0x0001
#define STS_ERR         0x0002
#define STS_RD          0x0004
#define STS_HSE         0x0008
#define STS_HCPE        0x0010
#define STS_HALTED      0x0020
#define STS_TRANSACTION (STS_USBINT | STS_ERR | STS_RD)

#define PORT_CCS        0x0001
#define PORT_CSC        0x0002
#define PORT_PED        0x0004
#define PORT_PEDC       0x0008
#define PORT_RD         0x0040  /* UHCI 1.1, section 2.1.7 */
#define PORT_LSDA       0x0100
#define PORT_PR         0x0200
#define PORT_SUSP       0x1000
#define PORT_RWC        (PORT_CSC | PORT_PEDC)

#define LINK_T          0x00000001
#define LINK_QH         0x00000002
#define LINK_VF         0x00000004

#define TD_ACTIVE       0x00800000
#define TD_STALLED      0x00400000
#define TD_DBERR        0x00200000
#define TD_BABBLE       0x00100000
#define TD_NAK          0x00080000
#define TD_CRCTO        0x00040000
#define TD_BITSTUFF     0x00020000
#define TD_ERRMASK      (TD_STALLED | TD_DBERR | TD_BABBLE | TD_CRCTO | TD_BITSTUFF)
#define TD_IOC          0x01000000
#define TD_LS           0x04000000
#define TD_CERR3        0x18000000
#define TD_SPD          0x20000000
#define TD_IOS          0x02000000

#define PID_SETUP       0x2D
#define PID_IN          0x69
#define PID_OUT         0xE1

#define UHCI_MAX_XFER   4096
#define UHCI_QH_SIZE    32
#define UHCI_ASYNC_QHS  2
#define UHCI_FRAME_BYTES USB_PAGE_SIZE
/* A control pipe's TDs: one a packet of the largest client stage, MaxXfer
   at the smallest default-pipe packet, with the SETUP and STATUS TDs, so
   that every client transfer is one chain sized for it (design record
   0055, section 11) */
#define UHCI_CTL_MIN_PACKET 8
#define UHCI_CONTROL_TDS (UHCI_MAX_XFER / UHCI_CTL_MIN_PACKET + 2)
#define UHCI_QUEUE_TDS 128
#define UHCI_INT_TDS   8
#define UHCI_BULK_MIN_PACKET 8
#define UHCI_PACKET_TDS(mp) (UHCI_MAX_XFER / (mp) + 1)
#define UHCI_BULK_TDS(mp) (UHCI_PACKET_TDS(mp) > UHCI_QUEUE_TDS ? \
                           UHCI_PACKET_TDS(mp) : UHCI_QUEUE_TDS)

#define UHCI_BEFORE_RESET_MS 2
#define UHCI_GLOBAL_RESET_MS 20
#define UHCI_RESET_WAIT_MS   100
#define UHCI_RUN_SETTLE_MS   2

/* Host_Delay of USB 2.0, section 5.11.3, the time the controller takes
   beyond the bus protocol for each transaction. UHCI 1.1 gives no figure;
   1,000 ns is an assumption (a TD and its data fetched across PCI before
   the transaction starts), to be tuned by record (record 0022, question
   4) */
#define UHCI_HOST_DELAY_NS  1000UL
#define TD_SIZE         64              /* 16 hardware bytes, software words, a pointer at 32 */
/* a control TD: the 32-byte structure of UHCI 1.1, section 3.2, its last
   four words the software's and unused; a control pipe keeps no pointer
   in its TDs, so its TDs take half a bulk TD's block (record 0055,
   section 11) */
#define UHCI_CTL_TD_SIZE 32
#define QH_TD_SIZE(q)   ((q)->Kind == 1 ? UHCI_CTL_TD_SIZE : TD_SIZE)

typedef struct _UQH {
    ULONG      *Qh;
    ULONG       QhPhys;
    ULONG     **Td;
    ULONG      *TdPhys;
    USHORT     *TdLen;
    ULONG       NTd;
    ULONG       Used;           /* control batch size or number of slots in Chain */
    USHORT     *Chain;
    USHORT     *Free;
    ULONG       FreeN;
    ULONG       Depth;
    ULONG       Peak;
    ULONG       TogQ;
    UCHAR       Stopped;
    UCHAR       Solo;          /* interrupt owner, including between parts */
    ULONG       StatusTd;       /* control: index of status TD */
    UCHAR       Linked;
    UCHAR       Kind;           /* 0 int, 1 control, 2 bulk */
    UCHAR       Node;           /* interrupt: its node of the tree (record 0021) */
    UCHAR       Cancelling;
    USB_PIPE   *Pipe;
    struct _UQH *Next;
    struct _UQH *NodeNext;      /* interrupt: the next QH under the same node */
    ULONG       Weight;         /* interrupt: what its placement charged */
} UQH;

/*
 * Isochronous pipe: transfer descriptors from a ring, linked straight into
 * the frame list ahead of the skeleton. Words 4..7 of every 32 byte TD are
 * software state: next iso TD of the same frame, frame number.
 */
#define UISO_TDS        512

typedef struct _UISO {
    USB_PIPE   *Pipe;
    ULONG      *Td[UISO_TDS];
    ULONG       TdPhys[UISO_TDS];
    ULONG       Head;           /* next TD to use */
    ULONG       Used;           /* TDs owned by queued transfers */
    BOOLEAN     Started;
    struct _UISO *Next;
    ULONG       Weight;         /* the bus time charged in every frame slot (record 0022) */
} UISO;

typedef struct _UHC {
    USB_HC     *Hc;
    ULONG       Io;
    ULONG      *Frames;
    ULONG       FramesPhys;
    UQH         Skel[1 + UHCI_ASYNC_QHS];        /* interrupt, control, bulk; Skel[0] has no QH, only the list of interrupt QHs by Next */
    ULONG      *Tree[USB_SCHED_NODES];     /* the tree's QHs (record 0021) */
    ULONG       TreePhys[USB_SCHED_NODES];
    UQH        *TreeFirst[USB_SCHED_NODES];    /* the interrupt QHs under each node, by NodeNext */
    ULONG       Load[USB_SCHED_FRAMES];    /* the interrupt load of each frame slot */
    BOOLEAN     LineOpen;       /* PIRQ is open or unproven */
    BOOLEAN     PirqOff;        /* the PCI_OFF write and read-back proved PIRQ clear */
    USHORT      IrqCauses;      /* transaction claim eligibility in USBSTS bits */
    BOOLEAN     UseIrq;         /* live: switched on by IrqStep, FALSE at every start (design record 0052) */
    BOOLEAN     IrqBuilt;       /* RdcUsbUseInterrupts at the start: the descriptors carry TD_IOC (design record 0052) */
    ULONG     **IsoFirst;       /* first iso TD of every frame list slot */
    UISO       *IsoList;
    volatile USHORT Fatal;      /* fatal errors the handler acknowledged, for the poll to log */
    UCHAR       BmeOn;          /* the start turned bus mastering on (record 0018, section 8) */
    /* the contract build alone (design record 0056, sections 5.4 to 5.6,
       step 6). FatalHse, FatalHcpe: the handler's pending Host System
       Error and Host Controller Process Error, one word each, since the
       contract has no atomic OR; written by the handler and taken by the
       poll, each by RdcuSvcAtomicXchg (in place of Fatal, which this build
       does not read). Started: made by the start, ended by the release,
       under the lock; UHCP answers NULL without it. StepFail: the host's
       status of a step that failed the start. Entered: the start's
       bring-up reached, cleared by UhciCtlStart before it, so that a start
       refused before it stops nothing, as OHC's */
    volatile RDCU_U32 FatalHse;
    volatile RDCU_U32 FatalHcpe;
    UCHAR       Started;
    UCHAR       Entered;
    UCHAR       Pad5[2];
    RDCU_STATUS StepFail;
    volatile RDCU_U32 HostHalt;
    volatile RDCU_U32 CtlWriters;
    volatile RDCU_U32 Asleep;  /* the host may now remove register power */
    USHORT SleepCmd, SleepFrame, SleepIrq;
    UCHAR SleepSof;
    BOOLEAN SleepIrqSaved;
} UHC;

/* the state is made at the create and kept across starts (design record
   0056, section 5.6): a test of the started word stands for the seam's test
   of a NULL state */
#define UHCP(hc)    (((UHC *)(hc)->Priv)->Started ? (UHC *)(hc)->Priv : (UHC *)0)

static int TdStatus(ULONG ctl);

static USHORT Rd16(UHC *u, ULONG r) { return OsIn16(u->Io + r); }

/* One I/O read in the start's work context, with no lock held. */
static ULONG UhciReadPollReg(void *context, ULONG reg)
{
    return Rd16((UHC *)context, reg);
}
static void Wr16(UHC *u, ULONG r, USHORT v) { OsOut16(u->Io + r, v); }

/* ------------------------------------------------------------------ */
/* Skeleton                                                             */
/* ------------------------------------------------------------------ */

/* Controller lock held. */
static void QhLinkLocked(UHC *u, UQH *q)
{
    UQH *skel = &u->Skel[q->Kind];

    if (q->Linked) {
        return;
    }
    if (q->Kind == 0) {
        /* after its node of the tree (record 0021) */
        q->Qh[0] = u->Tree[q->Node][0];
        q->NodeNext = u->TreeFirst[q->Node];
        u->Tree[q->Node][0] = q->QhPhys | LINK_QH;
        u->TreeFirst[q->Node] = q;
    } else {
        q->Qh[0] = skel->Qh[0];
        skel->Qh[0] = q->QhPhys | LINK_QH;
    }
    q->Next = skel->Next;
    skel->Next = q;
    q->Linked = 1;
}

/* No controller lock held. */
static void QhLink(UHC *u, UQH *q)
{
    OS_IRQL irql = HsLock(u->Hc);
    QhLinkLocked(u, q);
    HsUnlock(u->Hc, irql);
}

/* Work context, no controller lock held. Wait for fetched TDs to write back. */
static void QhUnlink(UHC *u, UQH *q)
{
    UQH *prev = &u->Skel[q->Kind];
    OS_IRQL irql;

    if (!q->Linked) {
        return;
    }
    irql = HsLock(u->Hc);
    if (q->Kind == 0) {
        /* out of its node's chain: the word that points at it is the node's
           link or the link of the QH before it (record 0021) */
        ULONG *link = u->Tree[q->Node];
        UQH **pp = &u->TreeFirst[q->Node];
        while (*pp != NULL && *pp != q) {
            link = (*pp)->Qh;
            pp = &(*pp)->NodeNext;
        }
        if (*pp != NULL) {
            link[0] = q->Qh[0];
            *pp = q->NodeNext;
        }
    }
    while (prev != NULL && prev->Next != q) {
        prev = prev->Next;
    }
    if (prev != NULL) {
        if (q->Kind != 0) {
            prev->Qh[0] = q->Qh[0];
        }
        prev->Next = q->Next;
    }
    q->Linked = 0;
    HsUnlock(u->Hc, irql);
    HsSleepWhole(u->Hc, 2);
}

/* ------------------------------------------------------------------ */
/* Controller                                                           */
/* ------------------------------------------------------------------ */

/* Work context, no lock held, after a valid Command read. */
static void UhciWriteBusMaster(USB_HC *Hc, ULONG Command, BOOLEAN On)
{
    ULONG c = On ? (Command | 4) : (Command & ~4UL);
    RDCU_STATUS write = Hc->IrqCommand.Owned ? HsPciWrite(Hc, 4, c & 0xFF, 1) :
                                               HsPciWrite(Hc, 4, c, 2);

    if (write == RDCU_E_PCI_UNCOUNTED) {
        ULONG read = HsPciRead(Hc, 4, 2) & 0xFFFF;

        write = (read != 0xFFFF && !((read ^ c) & 4)) ? RDCU_OK : RDCU_E_IO;
    }
    if (write != RDCU_OK) {
        UsbLog(LOG_ERR, "uhci: PCI Command bus-master %s write failed\n",
               On ? "enable" : "disable");
    }
}

/*
 * PCI bus mastering (bit 2 of the Command register, offset 04h, PCI Local
 * Bus 2.x) turned on or off by a read-modify-write of that register; one
 * that reads all ones (the function gone) is not written. The start turns
 * it off once the core owns the controller (after any firmware hand-off,
 * whose schedule needs it until then) and on only after the halt and
 * reset; a start that fails after that turns it off again (design record
 * 0018, section 8). Work context, no lock held.
 */
static void UhciBusMaster(USB_HC *Hc, BOOLEAN On)
{
    ULONG c = UsbIrqReadCommand(Hc);

    if (c != 0xFFFF) {
        UhciWriteBusMaster(Hc, c, On);
    }
}

/* Excluded interrupt callbacks, and the work-only LEGSUP step. */
static RDCU_U32 UhciIrqOpen(void *Ctx);
static RDCU_U32 UhciIrqClose(void *Ctx);
static int UhciIrqPci(USB_HC *Hc, BOOLEAN On);

/* Work context, no controller lock held on entry. May wait. */
static int UhciStartUp(USB_HC *Hc)
{
    UHC *u;
    ULONG i;
    int port;
    RDCU_STATUS poll;

    /* each start reports afresh; what is owed stays (design record 0043,
       section 3) */
    Hc->Bios.Acquired = 0;
    Hc->Bios.Returned = 0;
    Hc->Bios.Outcome = 0;
    /* made at the create: UHC's row of the inventory reset field by field,
       never the whole state; kept are Hc and IsoFirst's memory, whose
       content is reset. The row and the started word in one hold of the
       lock, the two pending words, which the handler and the poll write by
       exchange, by exchange too, as OHCI's start (design record 0056,
       sections 5.4, 5.6 and 5.7; question 1183) */
    {
        OS_IRQL irql;

        u = (UHC *)Hc->Priv;
        u->Entered = 1;
        irql = HsLock(Hc);
        (void)RdcuSvcAtomicXchg(&u->FatalHse, 0);
        (void)RdcuSvcAtomicXchg(&u->FatalHcpe, 0);
        u->Io = 0;
        u->Frames = NULL;
        u->FramesPhys = 0;
        UsbMemSet(u->Skel, 0, sizeof(u->Skel));
        UsbMemSet(u->Tree, 0, sizeof(u->Tree));
        UsbMemSet(u->TreePhys, 0, sizeof(u->TreePhys));
        UsbMemSet(u->TreeFirst, 0, sizeof(u->TreeFirst));
        UsbMemSet(u->Load, 0, sizeof(u->Load));
        u->UseIrq = FALSE;
        u->IrqCauses = 0;
        u->LineOpen = FALSE;
        u->PirqOff = FALSE;
        u->IrqBuilt = FALSE;
        UsbMemSet(u->IsoFirst, 0, 1024 * sizeof(ULONG *));
        u->IsoList = NULL;
        u->Fatal = 0;
        u->BmeOn = 0;
        (void)RdcuSvcAtomicXchg(&u->HostHalt, 0);
        (void)RdcuSvcAtomicXchg(&u->CtlWriters, 0);
        (void)RdcuSvcAtomicXchg(&u->Asleep, 0);
        u->SleepIrqSaved = FALSE;
        u->StepFail = RDCU_OK;
        u->Started = 1;
        HsUnlock(Hc, irql);
    }
    u->Io = Hc->IoBase;
    /* the setting decides only the descriptors' interrupt-on-completion
       bits; the start enables nothing, whatever it says, and the mode is
       live only once the host's handler is connected and the switch made
       (design record 0052, section 3) */
    /* RdcUsbUseInterrupts is RDCU_START.IrqMode on the contract (design
       record 0056, section 6.2) */
    u->IrqBuilt = (BOOLEAN)(Hc->IrqMode != RDCU_IRQ_NONE);
    u->UseIrq = FALSE;
    u->LineOpen = FALSE;

    /* what the firmware had, read before the core's first write: any of
       LEGSUP's bits 4:0 set (the SMI on the USB interrupt and the four
       traps of ports 60h and 64h, UHCI 1.1, section 5.2.1) is the
       firmware's use of the controller, which this start takes, and the
       controller is then owed back to it; the first start notes the value
       once for the run (design record 0043, section 3) */
    {
        USHORT leg = (USHORT)HsPciRead(Hc, 0xC0, 2);
        BOOLEAN owned = (BOOLEAN)(leg != 0xFFFF && (leg & 0x001F) != 0);

        if (!Hc->Bios.Noted && leg != 0xFFFF) {
            Hc->Bios.Noted = 1;
            Hc->Bios.Saved = (UCHAR)owned;
            Hc->Bios.Legsup = leg;
        }
        if (owned) {
            Hc->Bios.Acquired = 1;
            Hc->Bios.Owed = 1;
        }
    }
    /* Stop SMI and keyboard emulation. Even a polled start owes a
       PCI mask if firmware's PIRQ enable could still be set. */
    {
        int attempt;
        USHORT leg;
        RDCU_STATUS write = RDCU_OK;

        for (attempt = 0; attempt < 3; attempt++) {
            write = HsPciWrite(Hc, 0xC0, 0x8F00, 2);
            leg = (USHORT)HsPciRead(Hc, 0xC0, 2);
            if (leg != 0xFFFF && !(leg & 0x2000)) {
                break;
            }
        }
        if (attempt == 3) {
            OS_IRQL irql = HsLock(Hc);
            Hc->Irq.Armed = 1;
            HsUnlock(Hc, irql);
            HsIrqSync(Hc, UhciIrqOpen, u);
            if (Hc->IrqMode == RDCU_IRQ_NONE && Hc->IrqCommand.Owned) {
                const char *proof = UsbIrqCommandOff(Hc);

                if (proof == NULL) {
                    Hc->IrqCommand.Masked = 1;
                }
                UsbLog(LOG_ERR, "%s at %02x:%02x.%u: PIRQ unproven after LEGSUP takeover (%s)\n",
                       Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn,
                       proof != NULL ? proof : "INTx contained by Interrupt Disable");
            } else {
                UsbLog(LOG_ERR, "%s at %02x:%02x.%u: PIRQ unproven after LEGSUP takeover\n",
                       Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn);
            }
        } else if (write != RDCU_OK && write != RDCU_E_PCI_UNCOUNTED) {
            /* PIRQ is clear, but the other takeover bits may not have changed. */
            UsbLog(LOG_ERR, "uhci: cannot write LEGSUP at takeover (%d)\n", write);
        }
    }

    Wr16(u, UR_USBCMD, 0);
    Wr16(u, UR_USBINTR, 0);
    /* the start's sleeps are of class B: the cancel word, which the host
       clears before the start, ends the start with HsAbandon's answer
       (design record 0056, section 4) */
    HsSleepB(Hc, UHCI_BEFORE_RESET_MS, return HsAbandon(Hc));
    /* the controller the core's and halted (its halt written, seen or
       not): bus mastering off until the reset, so that what is left of the
       firmware's schedule is not reached; cut only after the halt, since a
       controller whose bus mastering goes off mid-schedule may report a
       system error (UhciBusMaster) */
    UhciBusMaster(Hc, FALSE);
    /* the host's step after the firmware's hand-off and before the core's
       reset (design record 0056, section 6.4) */
    u->StepFail = RdcuSvcCtlStep(Hc->Host, RDCU_STEP_BEFORE_RESET);
    if (u->StepFail != RDCU_OK) {
        return USB_ERR_IO;
    }
    /* the global reset: reset signalled on the bus, so that every device
       on the root ports starts from its default state whoever had it
       before, then the controller's logic; cleared by software after at
       least 10 ms (UHCI 1.1, section 2.1.1), here 20 ms as WINUSB 1.2's
       uhci_start (design record 0043, section 8) */
    Wr16(u, UR_USBCMD, CMD_GRESET);
    HsSleepB(Hc, UHCI_GLOBAL_RESET_MS, return HsAbandon(Hc));
    Wr16(u, UR_USBCMD, 0);
    Wr16(u, UR_USBCMD, CMD_HCRESET);
    poll = HsPollRegOn(Hc->Host, UhciReadPollReg, u, UR_USBCMD, CMD_HCRESET, 0,
                        UHCI_RESET_WAIT_MS, Hc->StartPollStallUs);
    if (poll == RDCU_E_TIMEOUT) {
        UsbLog(LOG_ERR, "uhci: reset failed\n");
        return USB_ERR_IO;
    }
    if (poll != RDCU_OK)
        return (int)poll;
    /* bus mastering on only now, the controller halted and reset
       (UhciBusMaster) */
    UhciBusMaster(Hc, TRUE);
    u->BmeOn = 1;

    u->Frames = (ULONG *)HsDmaAlloc(Hc, UHCI_FRAME_BYTES, &u->FramesPhys);
    if (u->Frames == NULL || u->IsoFirst == NULL) {
        return USB_ERR_NOMEM;
    }
    for (i = 1; i <= UHCI_ASYNC_QHS; i++) {
        u->Skel[i].Qh = (ULONG *)HsDmaAlloc(Hc, UHCI_QH_SIZE, &u->Skel[i].QhPhys);
        if (u->Skel[i].Qh == NULL) {
            return USB_ERR_NOMEM;
        }
        u->Skel[i].Qh[1] = LINK_T;
        u->Skel[i].Kind = (UCHAR)i;
    }
    u->Skel[2].Qh[0] = LINK_T;
    u->Skel[1].Qh[0] = u->Skel[2].QhPhys | LINK_QH;
    /* the interrupt part: a static tree of 63 QHs whose element link has T
       set, which the controller passes through to their horizontal link
       (UHCI 1.1, section 3.3); each node links to its parent, the node of
       period one to the control skeleton, and frame list entry i points at
       leaf i mod 32 (record 0021, section 2, A) */
    for (i = 0; i < USB_SCHED_NODES; i++) {
        u->Tree[i] = (ULONG *)HsDmaAlloc(Hc, UHCI_QH_SIZE, &u->TreePhys[i]);
        if (u->Tree[i] == NULL) {
            return USB_ERR_NOMEM;
        }
        u->Tree[i][1] = LINK_T;
    }
    for (i = 0; i < USB_SCHED_NODES; i++) {
        u->Tree[i][0] = ((i == 0) ? u->Skel[1].QhPhys : u->TreePhys[UsbSchedParent(i)]) | LINK_QH;
    }
    for (i = 0; i < 1024; i++) {
        u->Frames[i] = u->TreePhys[UsbSchedLeaf(i)] | LINK_QH;
    }

    Wr16(u, UR_USBINTR, 0);
    Wr16(u, UR_FRNUM, 0);
    OsOut32(u->Io + UR_FRBASE, u->FramesPhys);
    OsOut8(u->Io + UR_SOFMOD, 64);
    Wr16(u, UR_USBSTS, 0x3F);
    Wr16(u, UR_USBCMD, CMD_RS | CMD_CF | CMD_MAXP);
    HsSleepB(Hc, UHCI_RUN_SETTLE_MS, return HsAbandon(Hc));
    if (Rd16(u, UR_USBSTS) & STS_HALTED) {
        UsbLog(LOG_ERR, "uhci: controller did not start\n");
        return USB_ERR_IO;
    }
    /* the host's step after the masked start: USBINTR written 0 above
       (design record 0056, section 6.4; record 0052) */
    u->StepFail = RdcuSvcCtlStep(Hc->Host, RDCU_STEP_BEFORE_ENABLE);
    if (u->StepFail != RDCU_OK) {
        return USB_ERR_IO;
    }

    /* UHCI has at least two ports; bit 7 always reads 1 on a real port */
    Hc->NumPorts = 0;
    for (port = 1; port <= 8; port++) {
        USHORT v = Rd16(u, UR_PORTSC(port));
        if (v == 0xFFFF || !(v & 0x0080)) {
            break;
        }
        Hc->NumPorts = (UCHAR)port;
    }
    if (Hc->NumPorts < 2) {
        Hc->NumPorts = 2;
    }
    Hc->MaxXfer = UHCI_MAX_XFER;
    Hc->IsoOk = 1;
    Hc->IsoMaxPackets = UISO_TDS;
    Hc->Running = 1;
    UsbLog(LOG_INFO, "uhci: %u ports at io %x\n", Hc->NumPorts, u->Io);
    return USB_OK;
}

/*
 * The start; one that fails after it has turned bus mastering on turns it
 * off again, so that a controller left set up but not running cannot
 * master memory the core no longer serves, and a later start finds it off
 * (design record 0018, section 8). Work context, no lock held.
 */
static int UhciStart(USB_HC *Hc)
{
    int r = UhciStartUp(Hc);
    UHC *u = (UHC *)Hc->Priv;

    if (r != USB_OK && u != NULL && u->BmeOn) {
        UhciBusMaster(Hc, FALSE);
        u->BmeOn = 0;
    }
    return r;
}

static void UhciStop(USB_HC *Hc)
{
    UHC *u = UHCP(Hc);

    if (u == NULL) {
        return;
    }
    /* a controller marked removed is not touched again (record 0012); its
       halt cannot be read, so its memory is kept, as the EHCI and interim
       xHCI cores keep theirs; one that reads all ones after the writes has
       gone from the bus unmarked, its halt as unreadable (design record
       0044) */
    if (Hc->Removed) {
        Hc->DmaKept = 1;
        UsbLog(LOG_ERR, "uhci: removed at the stop; its memory kept\n");
    } else {
        Wr16(u, UR_USBCMD, 0);
        Wr16(u, UR_USBINTR, 0);
        /* RdcuCtlStop answers whether the halt was proven and the release
           cannot fail, so the stop waits for Run/Stop read clear and
           HCHalted read set, within the halt's bound of 500 stalls of 100
           us and a last read after them, writing Run/Stop clear again at
           each read of it set, as UhciHalt does; not seen, or all ones,
           the memory kept (design record 0056, section 5.5, the proof) */
        {
            ULONG i;
            BOOLEAN seen = FALSE;

            for (i = 0; ; i++) {
                USHORT cmd = Rd16(u, UR_USBCMD);
                USHORT sts = Rd16(u, UR_USBSTS);
                if (cmd == 0xFFFF || sts == 0xFFFF) {
                    break;
                }
                if (!(cmd & CMD_RS) && (sts & STS_HALTED)) {
                    seen = TRUE;
                    break;
                }
                if (i >= 500) {
                    break;
                }
                if (cmd & CMD_RS) {
                    Wr16(u, UR_USBCMD, (USHORT)(cmd & ~CMD_RS));
                }
                OsStallUs(100);
            }
            if (!seen) {
                OS_IRQL irql = HsLock(Hc);
                Hc->DmaKept = 1;
                HsUnlock(Hc, irql);
                UsbLog(LOG_ERR, "uhci: its halt not seen at the stop; its memory kept\n");
            }
        }
    }
    Hc->Running = 0;
}

/* ------------------------------------------------------------------ */
/* Root ports                                                           */
/* ------------------------------------------------------------------ */

static ULONG UhciPortStatus(USB_HC *Hc, int Port)
{
    UHC *u = UHCP(Hc);
    USHORT sc;
    ULONG ps = PS_POWER;

    /* a controller marked removed has no port, whatever its registers read
       later, so that the worker removes every device behind it (record 0012);
       nor has one marked failed (record 0018) */
    if (Hc->Removed || Hc->Failed) {
        return 0;
    }
    sc = Rd16(u, UR_PORTSC(Port));
    if (sc == 0xFFFF) {
        return 0;
    }
    if (sc & PORT_CCS) ps |= PS_CONNECT;
    if (sc & PORT_PED) ps |= PS_ENABLE;
    if (sc & PORT_CSC) ps |= PS_CHANGE;
    ps |= (ULONG)((sc & PORT_LSDA) ? USB_SPEED_LOW : USB_SPEED_FULL) << PS_SPEED_SHIFT;
    return ps;
}

static void UhciPortClearChange(USB_HC *Hc, int Port)
{
    UHC *u = UHCP(Hc);
    USHORT sc = Rd16(u, UR_PORTSC(Port));

    Wr16(u, UR_PORTSC(Port), (USHORT)(sc & (PORT_PED | PORT_RWC)));
}

static int UhciPortReset(USB_HC *Hc, int Port, UCHAR *Speed)
{
    UHC *u = UHCP(Hc);
    USHORT sc;
    int i;

    Wr16(u, UR_PORTSC(Port), PORT_PR);
    /* class B (design record 0056, section 4): the cancel word abandons
       the reset, nothing more written; a port left in reset signalling
       ends with the stop's halt */
    HsSleepB(Hc, 50, return HsAbandon(Hc));
    Wr16(u, UR_PORTSC(Port), 0);
    OsStallUs(50);
    for (i = 0; i < 10; i++) {
        sc = Rd16(u, UR_PORTSC(Port));
        if (!(sc & PORT_CCS)) {
            return USB_ERR_NODEV;
        }
        if (sc & PORT_RWC) {
            Wr16(u, UR_PORTSC(Port), (USHORT)(PORT_RWC | (sc & PORT_PED)));
            continue;
        }
        if (sc & PORT_PED) {
            *Speed = (UCHAR)((sc & PORT_LSDA) ? USB_SPEED_LOW : USB_SPEED_FULL);
            HsSleepB(Hc, 10, return HsAbandon(Hc));
            return USB_OK;
        }
        Wr16(u, UR_PORTSC(Port), PORT_PED);
        HsSleepB(Hc, 10, return HsAbandon(Hc));
    }
    UsbLog(LOG_ERR, "uhci: port %d not enabled after reset\n", Port);
    return USB_ERR_IO;
}

static void UhciPortDisable(USB_HC *Hc, int Port)
{
    UHC *u = UHCP(Hc);

    Wr16(u, UR_PORTSC(Port), 0);
}

/* ------------------------------------------------------------------ */
/* Isochronous                                                          */
/* ------------------------------------------------------------------ */

#define TD_SWNEXT(t)    (*(ULONG **)&(t)[8])
#define TD_FRAME(t)     ((t)[5])

/* lock held: the frame counter for the axis (HCD_OPS.FrameRead, design
   record 0063, sections 4.1 and 5, step 3u). The axis's low bits are the
   counter's own, so a start that finds FRNUM at a nonzero value needs no
   offset (defect D1, section 2.1). UHCI counts no microframe. FALSE when
   the register reads all ones: the controller gone. */
static BOOLEAN UhciFrameRead(USB_HC *Hc, ULONG *Raw, ULONG *Mask, ULONG *Uf)
{
    UHC *u = UHCP(Hc);
    USHORT fr = Rd16(u, UR_FRNUM);

    if (fr == 0xFFFF) {
        return FALSE;
    }
    *Raw = fr & 0x7FF;
    *Mask = 0x7FF;
    *Uf = USB_NO_UFRAME;
    return TRUE;
}

static void IsoLink(UHC *u, ULONG *t, ULONG Phys, ULONG Frame)
{
    ULONG fi = Frame & 1023;

    TD_FRAME(t) = Frame;
    t[0] = u->Frames[fi];
    TD_SWNEXT(t) = u->IsoFirst[fi];
    u->IsoFirst[fi] = t;
    u->Frames[fi] = Phys;
}

static void IsoUnlink(UHC *u, ULONG *t)
{
    ULONG fi = TD_FRAME(t) & 1023;
    ULONG *prev = u->IsoFirst[fi];

    if (prev == t) {
        u->Frames[fi] = t[0];
        u->IsoFirst[fi] = TD_SWNEXT(t);
        return;
    }
    while (prev != NULL && TD_SWNEXT(prev) != t) {
        prev = TD_SWNEXT(prev);
    }
    if (prev != NULL) {
        prev[0] = t[0];
        TD_SWNEXT(prev) = TD_SWNEXT(t);
    }
}

static void IsoFree(USB_HC *Hc, UISO *iso)
{
    ULONG i;

    for (i = 0; i < UISO_TDS; i++) {
        if (iso->Td[i] != NULL) {
            HsDmaFree(Hc, iso->Td[i], TD_SIZE);
        }
    }
    OsFree(iso);
}

static int IsoOpen(UHC *u, USB_PIPE *Pipe)
{
    UISO *iso = (UISO *)OsAlloc(sizeof(UISO));
    ULONG i;
    OS_IRQL irql;
    UCHAR node;
    UCHAR smask;
    int r;

    if (iso == NULL) {
        return USB_ERR_NOMEM;
    }
    for (i = 0; i < UISO_TDS; i++) {
        iso->Td[i] = (ULONG *)HsDmaAlloc(u->Hc, TD_SIZE, &iso->TdPhys[i]);
        if (iso->Td[i] == NULL) {
            IsoFree(u->Hc, iso);
            return USB_ERR_NOMEM;
        }
    }
    iso->Pipe = Pipe;
    /* its bus time charged in every frame slot, since its frame is chosen
       at each submission; refused when it does not fit (record 0022,
       section 2.5, questions 1 and 3) */
    iso->Weight = UsbSchedBusTime(Pipe->Dev->Speed, TRUE, Pipe->DirIn, Pipe->MaxPacket, UHCI_HOST_DELAY_NS, TRUE);
    irql = HsLock(u->Hc);
    r = UsbSchedPlace(u->Load, 1, 8, 1, iso->Weight, USB_SCHED_FS_LIMIT, &node, &smask);
    if (r == USB_OK) {
        iso->Next = u->IsoList;
        u->IsoList = iso;
    }
    HsUnlock(u->Hc, irql);
    if (r != USB_OK) {
        UsbSchedLogNoBw(Pipe, FALSE);
        IsoFree(u->Hc, iso);
        return r;
    }
    Pipe->HcPriv = iso;
    return USB_OK;
}

/* Controller lock held. */
static void IsoUnlinkAll(UHC *u, UISO *iso)
{
    ULONG i;

    for (i = 0; i < iso->Used; i++) {
        ULONG *t = iso->Td[(iso->Head + UISO_TDS - iso->Used + i) % UISO_TDS];
        t[1] &= ~TD_ACTIVE;
        IsoUnlink(u, t);
    }
    iso->Used = 0;
    iso->Started = FALSE;
}

/* The pipe's transfers taken off the hardware by a cancel, marked in the
   lock hold that clears their descriptors: a poll before the caller ends
   them must not read those as sent. Lock held (record 0120). */
static void CancelOff(USB_PIPE *p)
{
    USB_XFER *x;

    for (x = p->Cur; x != NULL; x = x->QNext) {
        x->HwOff = 1;
    }
}

static void IsoPoll(UHC *u);

static void IsoCancel(UHC *u, UISO *iso)
{
    OS_IRQL irql;

    if (iso == NULL) {
        return;
    }
    irql = HsLock(u->Hc);
    /* what ended before this keeps its own status and count */
    if (!u->Hc->Removed && !u->Hc->Failed && !u->Hc->Sleeping) {
        IsoPoll(u);
    }
    CancelOff(iso->Pipe);
    IsoUnlinkAll(u, iso);
    HsUnlock(u->Hc, irql);
    HsSleepWhole(u->Hc, 2);
}

static void IsoClose(UHC *u, USB_PIPE *Pipe)
{
    UISO *iso = (UISO *)Pipe->HcPriv;
    UISO **pp;
    OS_IRQL irql;

    IsoCancel(u, iso);
    irql = HsLock(u->Hc);
    for (pp = &u->IsoList; *pp != NULL; pp = &(*pp)->Next) {
        if (*pp == iso) {
            *pp = iso->Next;
            break;
        }
    }
    UsbSchedFree(u->Load, 1, 0, 1, iso->Weight);
    HsUnlock(u->Hc, irql);
    Pipe->HcPriv = NULL;
    /* a controller whose halt was not seen may still reach the TDs: kept,
       not given back to the pool to be used again (record 0018) */
    if (!u->Hc->DmaKept) {
        IsoFree(u->Hc, iso);
    }
}

/* lock held: the placement of a transfer's packets by the shared layer's
   rules (design record 0063, section 4.4, step 3u). The axis is read by
   UsbIsoFrameNow; a packet whose frame has passed (RdcuIsoPlace's Late) is
   not linked and answered USB_ERR_FRAME; a start the rules refuse answers
   USB_ERR_FRAME with IsoFrame not written; a ring or a span reached
   answers USB_ERR_BUSY. */
static int IsoSubmit(UHC *u, USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    UISO *iso = (UISO *)p->HcPriv;
    ULONG per = p->IsoSlots / 8;
    ULONG n = X->IsoCount;
    RDCU_ISO_ASK ask;
    RDCU_ISO_PLAN plan;
    ULONG i;
    ULONG uf;
    int r;

    if (per == 0) {
        per = 1;
    }
    if (iso->Used + n > UISO_TDS) {
        return USB_ERR_BUSY;
    }
    ask.Policy = (X->IsoPolicy == USB_ISO_AT_FRAME) ? RDCU_ISOP_AT_FRAME : RDCU_ISOP_ASAP;
    ask.StartFrame = X->IsoStart;
    ask.Count = n;
    ask.Interval = p->IsoSlots;
    ask.Now = UsbIsoFrameNow(u->Hc, &uf);
    ask.NowUf = 0;              /* UHCI counts no microframe */
    ask.Lead = USB_ISO_LEAD_FRAMES;
    ask.Restart = USB_ISO_RESTART_FRAMES;
    ask.Ahead = USB_ISO_AHEAD_FRAMES;
    ask.Behind = USB_ISO_BEHIND_FRAMES;
    ask.Span = USB_ISO_SPAN_FRAMES;
    ask.Started = iso->Started ? 1UL : 0UL;
    ask.NextFrame = p->IsoNext;
    ask.NextUf = 0;
    r = RdcuIsoPlace(&ask, &plan);
    if (r == RDCU_ISOP_E_BUSY) {
        return USB_ERR_BUSY;
    }
    if (r == RDCU_ISOP_E_PARAM) {
        return USB_ERR_PARAM;
    }
    if (r != RDCU_ISOP_OK) {
        return USB_ERR_FRAME;
    }
    for (i = 0; i < n; i++) {
        ULONG k = (iso->Head + i) % UISO_TDS;
        ULONG *t = iso->Td[k];
        USB_ISO_PACKET *pk = &X->Iso[i];
        ULONG len = pk->Length;
        ULONG ctl = TD_ACTIVE | TD_IOS | 0x7FF;

        if (len > p->MaxPacket) {
            len = p->MaxPacket;
        }
        if (i < plan.Late) {
            /* late: not linked, its frame passed */
            t[1] = 0;
            pk->Actual = 0;
            pk->Status = USB_ERR_FRAME;
            continue;
        }
        if (u->IrqBuilt && i + 1 == n) {
            ctl |= TD_IOC;
        }
        t[1] = ctl;
        t[2] = (p->DirIn ? PID_IN : PID_OUT) | ((ULONG)p->Dev->Address << 8) | ((ULONG)p->Endpoint << 15) |
               (((len - 1) & 0x7FF) << 21);
        t[3] = len ? X->Phys + pk->Offset : 0;
        t[7] = i;
        pk->Actual = 0;
        pk->Status = USB_ERR_BUSY;
        IsoLink(u, t, iso->TdPhys[k], plan.Frame + i * per);
    }
    X->Hc[0] = plan.Frame;
    X->Hc[1] = iso->Head;
    X->Hc[2] = per;
    X->Hc[3] = plan.Late;
    X->IsoFrame = plan.Frame;
    iso->Head = (iso->Head + n) % UISO_TDS;
    iso->Used += n;
    iso->Started = TRUE;
    p->IsoNext = plan.NextFrame;
    if (plan.Restarted) {
        p->IsoLate = 1;
    }
    return USB_OK;
}

/* Controller lock held, with a retired TD's status word. */
static void IsoReadPacket(USB_ISO_PACKET *Packet, ULONG Ctl)
{
    Packet->Status = (Ctl & TD_ERRMASK) ? TdStatus(Ctl) : USB_OK;
    Packet->Actual = (USHORT)(((Ctl & 0x7FF) + 1) & 0x7FF);
}

/* lock held: completes transfers whose last frame has passed. The frame is
   the axis's; packets answered late at the submit (IsoSubmit's Hc[3], the
   first ones) are left with their USB_ERR_FRAME and not unlinked. */
static void IsoPoll(UHC *u)
{
    UISO *iso;
    ULONG uf;
    ULONG now;

    if (u->IsoList == NULL) {
        return;
    }
    now = UsbIsoFrameNow(u->Hc, &uf);
    for (iso = u->IsoList; iso != NULL; iso = iso->Next) {
        USB_PIPE *p = iso->Pipe;
        USB_XFER *X;
        while ((X = p->Cur) != NULL && X->Busy && !X->HwOff) {
            ULONG n = X->IsoCount;
            ULONG last = X->Hc[0] + (n - 1) * X->Hc[2];
            ULONG total = 0;
            ULONG i;
            if ((LONG)(now - (last + 1)) < 0) {
                break;
            }
            for (i = X->Hc[3]; i < n; i++) {
                ULONG *t = iso->Td[(X->Hc[1] + i) % UISO_TDS];
                ULONG ctl = t[1];
                USB_ISO_PACKET *pk = &X->Iso[i];
                if (ctl & TD_ACTIVE) {
                    t[1] = ctl & ~TD_ACTIVE;
                    pk->Status = USB_ERR_IO;
                } else {
                    IsoReadPacket(pk, ctl);
                }
                total += pk->Actual;
                IsoUnlink(u, t);
            }
            iso->Used -= (iso->Used >= n) ? n : iso->Used;
            UsbXferDone(X, USB_OK, total);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Pipes                                                                */
/* ------------------------------------------------------------------ */

static void QhFree(USB_HC *Hc, UQH *q)
{
    ULONG i;

    if (q->Td != NULL) {
        for (i = 0; i < q->NTd; i++) {
            HsDmaFree(Hc, q->Td[i], QH_TD_SIZE(q));
        }
        OsFree(q->Td);
    }
    if (q->TdPhys != NULL) {
        OsFree(q->TdPhys);
    }
    if (q->TdLen != NULL) {
        OsFree(q->TdLen);
    }
    if (q->Chain != NULL) {
        OsFree(q->Chain);
    }
    HsDmaFree(Hc, q->Qh, UHCI_QH_SIZE);
    OsFree(q);
}

static int UhciPipeOpen(USB_PIPE *Pipe)
{
    UHC *u = UHCP(Pipe->Dev->Hc);
    UQH *q;
    ULONG mp = Pipe->MaxPacket ? Pipe->MaxPacket : 8;
    ULONG n;
    ULONG i;

    if (Pipe->Type == USB_EP_ISOCH) {
        return IsoOpen(u, Pipe);
    }
    if (mp > 64) {
        mp = 64;
    }
    switch (Pipe->Type) {
    case USB_EP_CONTROL: n = UHCI_CONTROL_TDS; break;
    case USB_EP_BULK:
        /* USB 2.0, section 5.8.3: a full-speed bulk packet is at least
           eight bytes. Bound the allocation even for malformed endpoints. */
        n = UHCI_BULK_TDS(mp < UHCI_BULK_MIN_PACKET ? UHCI_BULK_MIN_PACKET : mp);
        break;
    default:             n = UHCI_INT_TDS; break;
    }
    q = (UQH *)OsAlloc(sizeof(UQH));
    if (q == NULL) {
        return USB_ERR_NOMEM;
    }
    q->Pipe = Pipe;
    q->Kind = (UCHAR)((Pipe->Type == USB_EP_INTERRUPT) ? 0 : (Pipe->Type == USB_EP_CONTROL) ? 1 : 2);
    q->Qh = (ULONG *)HsDmaAlloc(Pipe->Dev->Hc, UHCI_QH_SIZE, &q->QhPhys);
    q->Td = (ULONG **)OsAlloc(n * sizeof(ULONG *));
    q->TdPhys = (ULONG *)OsAlloc(n * sizeof(ULONG));
    q->TdLen = (USHORT *)OsAlloc(n * sizeof(USHORT));
    if (q->Qh == NULL || q->Td == NULL || q->TdPhys == NULL || q->TdLen == NULL) {
        QhFree(Pipe->Dev->Hc, q);
        return USB_ERR_NOMEM;
    }
    if (q->Kind != 1) {
        q->Chain = (USHORT *)OsAlloc(2 * n * sizeof(USHORT));
        if (q->Chain == NULL) {
            QhFree(Pipe->Dev->Hc, q);
            return USB_ERR_NOMEM;
        }
        q->Free = q->Chain + n;
        q->FreeN = n;
        for (i = 0; i < n; i++)
            q->Free[n - 1 - i] = (USHORT)i;
    }
    for (i = 0; i < n; i++) {
        q->Td[i] = (ULONG *)HsDmaAlloc(Pipe->Dev->Hc, QH_TD_SIZE(q), &q->TdPhys[i]);
        if (q->Td[i] == NULL) {
            q->NTd = i;
            QhFree(Pipe->Dev->Hc, q);
            return USB_ERR_NOMEM;
        }
    }
    q->NTd = n;
    q->Qh[1] = LINK_T;
    if (q->Kind == 0) {
        /* its node from its polling period, in the frame slots least loaded
           (record 0021, sections 3 and 4.1), its weight its bus time,
           refused when it fits in no phase; a hub's status endpoint is
           placed whatever the load, since every device behind the hub
           depends on it (record 0022, sections 3.1 and 4) */
        OS_IRQL irql;
        UCHAR smask;
        int r;
        ULONG per = UsbSchedPeriod(Pipe->Dev->Speed, Pipe->Interval);
        BOOLEAN forced = FALSE;
        q->Weight = UsbSchedBusTime(Pipe->Dev->Speed, FALSE, Pipe->DirIn, mp, UHCI_HOST_DELAY_NS, TRUE);
        irql = HsLock(Pipe->Dev->Hc);
        r = UsbSchedPlace(u->Load, 1, per, 1, q->Weight, USB_SCHED_FS_LIMIT, &q->Node, &smask);
        if (r == USB_ERR_NOBW && Pipe->Dev->IsHub) {
            forced = TRUE;
            r = UsbSchedPlace(u->Load, 1, per, 1, q->Weight, USB_SCHED_NO_LIMIT, &q->Node, &smask);
        }
        HsUnlock(Pipe->Dev->Hc, irql);
        if (r == USB_ERR_NOBW || forced) {
            UsbSchedLogNoBw(Pipe, forced);
        }
        if (r != USB_OK) {
            QhFree(Pipe->Dev->Hc, q);
            return r;
        }
    }
    Pipe->HcPriv = q;
    QhLink(u, q);
    return USB_OK;
}

static void UhciPipeClose(USB_PIPE *Pipe)
{
    UHC *u = UHCP(Pipe->Dev->Hc);
    UQH *q = (UQH *)Pipe->HcPriv;

    if (q == NULL) {
        return;
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        IsoClose(u, Pipe);
        return;
    }
    QhUnlink(u, q);
    if (q->Kind == 0) {
        OS_IRQL irql = HsLock(Pipe->Dev->Hc);
        UsbSchedFree(u->Load, 1, q->Node, 1, q->Weight);
        HsUnlock(Pipe->Dev->Hc, irql);
    }
    Pipe->HcPriv = NULL;
    /* a controller whose halt was not seen may still reach the queue head
       and its TDs: kept, not given back to the pool to be used again
       (record 0018) */
    if (!u->Hc->DmaKept) {
        QhFree(Pipe->Dev->Hc, q);
    }
}

/* Controller lock held, slot not reachable by hardware. */
static void FillTd(UQH *q, USB_PIPE *p, ULONG i, UCHAR Pid, ULONG Phys, ULONG Len, ULONG Toggle,
                   ULONG Link, ULONG Flags)
{
    volatile ULONG *t = q->Td[i];
    USB_DEV *d = p->Dev;
    ULONG ctl = TD_ACTIVE | TD_CERR3 | Flags;

    if (d->Speed == USB_SPEED_LOW) {
        ctl |= TD_LS;
    }
    t[0] = Link;
    t[1] = ctl | 0x7FF;
    t[2] = Pid | ((ULONG)d->Address << 8) | ((ULONG)p->Endpoint << 15) | ((Toggle & 1) << 19) |
           (((Len - 1) & 0x7FF) << 21);
    t[3] = Len ? Phys : 0;
    q->TdLen[i] = (USHORT)Len;
}

/* Lock held, at submit or after the QH terminated the previous batch.
   A transfer of up to 512 packets, which the pipe's TDs hold with SETUP
   and STATUS (every client transfer, MaxXfer at most, among them), is one
   chain sized for it: SETUP, one TD a packet and STATUS, linked depth
   first, queued once (design record 0055, section 11). Only the shared
   enumerator's configuration read of more packets goes in batches (design
   record 0089), the first of 512 data TDs, each later one of up to 513. Hc[0] is the next byte to queue,
   Hc[1] the count already received, Hc[2] the batch's first data offset.
   Reserve STATUS even in an intermediate batch so a short IN can branch
   to it without reusing TDs (UHCI 1.1, sections 3.2.1-3.2.3). */
static void QueueControl(UHC *u, UQH *q, USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    ULONG mp = p->MaxPacket ? p->MaxPacket : 8;
    ULONG done = X->Hc[0];
    ULONG toggle = 1 ^ ((done / mp) & 1);
    UCHAR pid = X->DirIn ? PID_IN : PID_OUT;
    ULONG n = 0;
    ULONG i;

    X->Hc[2] = done;
    if (done == 0) {
        FillTd(q, p, n++, PID_SETUP, X->SetupPhys, 8, 0, LINK_T, 0);
    }
    while (done < X->Length && n + 1 < q->NTd) {
        ULONG len = X->Length - done;
        if (len > mp) {
            len = mp;
        }
        FillTd(q, p, n++, pid, X->Phys + done, len, toggle, LINK_T,
               X->DirIn ? TD_SPD : 0);
        toggle ^= 1;
        done += len;
    }
    X->Hc[0] = done;
    q->StatusTd = n;
    FillTd(q, p, n, (UCHAR)((X->Length == 0 || !X->DirIn) ? PID_IN : PID_OUT), 0, 0, 1, LINK_T, 0);
    if (u->IrqBuilt) {
        q->Td[n][1] |= TD_IOC;
    }
    if (done == X->Length) {
        n++;
    } else if (u->IrqBuilt) {
        q->Td[n - 1][1] |= TD_IOC;
    }
    for (i = 0; i + 1 < n; i++) {
        q->Td[i][0] = q->TdPhys[i + 1] | LINK_VF;
    }
    q->Used = n;
    q->Qh[1] = q->TdPhys[0];
}

/* Controller lock held. Interrupt TDs yield to the next QH in the frame
   (UHCI 1.1, section 3.3). */
static ULONG QueueLink(UQH *q, ULONG slot)
{
    return q->TdPhys[slot] | (q->Kind == 2 ? LINK_VF : 0);
}

/* Controller lock held. The engine can have fetched terminate before append. */
static ULONG FirstActive(UQH *q)
{
    ULONG i;

    for (i = 0; i < q->Used; i++) {
        ULONG slot = q->Chain[i];
        if (*(volatile ULONG *)&q->Td[slot][1] & TD_ACTIVE)
            return q->TdPhys[slot];
    }
    return LINK_T;
}

/* Controller lock held. A terminated element is idle unless we are cancelling. */
static void QueueRestart(UQH *q)
{
    volatile ULONG *element = &q->Qh[1];

    if (!q->Stopped && !q->Cancelling && (*element & LINK_T) && q->Used)
        *element = FirstActive(q);
}

/* Controller lock held. A solo refill starts at the harvested offset. */
static void QueueBuild(UQH *q, USB_XFER *X, ULONG n, ULONG total, ULONG done)
{
    USB_PIPE *p = X->Pipe;
    UHC *u = UHCP(p->Dev->Hc);
    ULONG mp = p->MaxPacket ? p->MaxPacket : 8;
    ULONG start = q->Used;
    ULONG toggle = start ? q->TogQ : p->Toggle;
    ULONG i;
    UCHAR pid = p->DirIn ? PID_IN : PID_OUT;

    X->Hc[0] = start;
    X->Hc[1] = n;
    X->HwOff = 0;
    for (i = 0; i < n; ++i) {
        ULONG slot = q->Free[--q->FreeN];
        ULONG len = X->Length - done;
        ULONG link = LINK_T;
        ULONG flags = 0;

        if (len > mp)
            len = mp;
        q->Chain[start + i] = (USHORT)slot;
        /* A short on the last TD must advance the element on its own
           (UHCI 1.1, section 3.2.2). */
        if (p->DirIn && i + 1 < total)
            flags = TD_SPD;
        if (i + 1 < n)
            link = QueueLink(q, q->Free[q->FreeN - 1]);
        else if (u->IrqBuilt)
            flags |= TD_IOC;
        if (q->Solo && len == 0)
            X->Hc[3] = 0;
        FillTd(q, p, slot, pid, X->Phys + done, len, toggle, link, flags);
        toggle ^= 1;
        done += len;
    }
    q->TogQ = toggle;
    q->Used += n;
    HsOrder();
    if (start) {
        volatile ULONG *prev = q->Td[q->Chain[start - 1]];
        prev[0] = QueueLink(q, q->Chain[start]);
    }
    QueueRestart(q);
    UsbLog(LOG_TRACE, "uhci submit ep%u n=%u tog=%u frnum=%u\n",
           p->Endpoint, n, p->Toggle, Rd16(u, UR_FRNUM));
}

/* Controller lock held. */
static int UhciSubmit(USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    UQH *q = (UQH *)p->HcPriv;
    UHC *u = UHCP(p->Dev->Hc);
    ULONG mp = p->MaxPacket ? p->MaxPacket : 8;
    ULONG n, total;
    BOOLEAN zlp;

    if (q == NULL)
        return USB_ERR_NODEV;
    if (p->Type == USB_EP_ISOCH)
        return IsoSubmit(u, X);
    if (p->Type == USB_EP_CONTROL) {
        X->Hc[0] = 0;
        X->Hc[1] = 0;
        QueueControl(u, q, X);
        return USB_OK;
    }
    if (X->Length > p->Dev->Hc->MaxXfer)
        return USB_ERR_PARAM;
    zlp = UsbXferZlp(X);
    total = (X->Length ? 1 + (X->Length - 1) / mp : 1) + zlp;
    n = total;
    if (n > q->NTd) {
        if (q->Kind != 0)
            return USB_ERR_PARAM;
        if (q->Depth || q->Cancelling)
            return USB_ERR_BUSY;
        n = q->NTd;
    }
    if (q->Solo)
        return USB_ERR_BUSY;
    if (n > q->FreeN)
        return USB_ERR_BUSY;

    if (total > n) {
        q->Solo = 1;
        X->Hc[2] = 0;
        X->Hc[3] = zlp;
    }
    if (++q->Depth > q->Peak)
        q->Peak = q->Depth;
    QueueBuild(q, X, n, total, 0);
    return USB_OK;
}

static int TdStatus(ULONG ctl)
{
    if (ctl & TD_BABBLE) {
        return USB_ERR_BABBLE;
    }
    if (ctl & TD_STALLED) {
        if (ctl & (TD_CRCTO | TD_BITSTUFF | TD_DBERR)) {
            return USB_ERR_IO;
        }
        return USB_ERR_STALL;
    }
    return USB_ERR_IO;
}

/* Controller lock held, control pipe only. */
static void CheckControl(UQH *q)
{
    USB_PIPE *p = q->Pipe;
    USB_XFER *X = p->Cur;
    ULONG actual;
    ULONG i;

    if (X == NULL || q->Used == 0) {
        return;
    }
    actual = X->Hc[1];
    for (i = 0; i < q->Used; i++) {
        ULONG ctl = q->Td[i][1];
        ULONG got;
        if (ctl & TD_ACTIVE) {
            return;
        }
        if (ctl & TD_ERRMASK) {
            q->Qh[1] = LINK_T;
            UsbXferDone(X, TdStatus(ctl), actual);
            return;
        }
        got = ((ctl & 0x7FF) + 1) & 0x7FF;
        if (i != q->StatusTd && (i != 0 || X->Hc[2] != 0)) {
            actual += got;
        }
        if (got < q->TdLen[i] && i != q->StatusTd) {
            X->Hc[0] = X->Length;
            q->Used = q->StatusTd + 1;
            if (q->Td[q->StatusTd][1] & TD_ACTIVE) {
                if (!q->Cancelling && (q->Qh[1] & ~0xFUL) != q->TdPhys[q->StatusTd]) {
                    q->Qh[1] = q->TdPhys[q->StatusTd];
                }
                return;
            }
            i = q->StatusTd - 1;
        }
    }
    if (X->Hc[0] < X->Length) {
        /* Wait for the element writeback before reusing the TDs the
           controller just read (UHCI 1.1, page 29, section 3.4.1.3,
           step 9). */
        if (!q->Cancelling && (q->Qh[1] & LINK_T)) {
            X->Hc[1] = actual;
            QueueControl(UHCP(p->Dev->Hc), q, X);
        }
        return;
    }
    q->Qh[1] = LINK_T;
    UsbLog(LOG_TRACE, "uhci done ep%u actual=%u ctl=%08x\n", p->Endpoint, actual, q->Td[0][1]);
    UsbXferDone(X, USB_OK, actual);
}

/* Controller lock held. Hardware cannot reach these slots. */
static void QueueReturn(UQH *q, ULONG first, ULONG end, BOOLEAN deactivate)
{
    ULONG i;

    for (i = first; i < end; ++i) {
        ULONG slot = q->Chain[i];
        if (deactivate)
            q->Td[slot][1] &= ~TD_ACTIVE;
        q->Free[q->FreeN++] = (USHORT)slot;
    }
}

/* Controller lock held. The queue element is stopped or unlinked. */
static ULONG QueueRetoggle(UQH *q, ULONG first, ULONG end, ULONG toggle)
{
    ULONG i;

    for (i = first; i < end; ++i) {
        ULONG *td = q->Td[q->Chain[i]];
        td[2] = (td[2] & ~(1UL << 19)) | (toggle << 19);
        toggle ^= 1;
    }
    return toggle;
}

/* Controller lock held. Harvest oldest first. A successful last TD's
   status can be visible before its element writeback (UHCI 1.1, section
   3.4.1.3). Leave the element to the controller in that case. */
static void CheckQueue(UQH *q, BOOLEAN unlinked)
{
    USB_PIPE *p = q->Pipe;
    USB_XFER *x = p->Cur;
    ULONG first = 0;
    ULONG i;
    volatile ULONG *element = &q->Qh[1];

    while (!q->Stopped && (first < q->Used || q->Solo) && x != NULL) {
        ULONG actual = 0;
        ULONG end;
        int status = USB_OK;
        BOOLEAN shorted = FALSE;
        BOOLEAN endedShort = FALSE;

        USB_XFER *next = x->QNext;

        /* HwPart ends detached marks after the core drops the lock. A
           poll in that gap must only inspect the descriptors still queued. */
        if (x->HwOff) {
            x = next;
            continue;
        }
        end = first + x->Hc[1];
        for (i = first; i < end; ++i) {
            ULONG slot = q->Chain[i];
            volatile ULONG *td = q->Td[slot];
            ULONG ctl = td[1];
            ULONG got;

            if (ctl & TD_ACTIVE)
                break;
            p->Toggle = (UCHAR)((td[2] >> 19) & 1);
            if (ctl & TD_ERRMASK) {
                status = TdStatus(ctl);
                break;
            }
            p->Toggle ^= 1;
            got = ((ctl & 0x7FF) + 1) & 0x7FF;
            actual += got;
            if (got < q->TdLen[slot]) {
                endedShort = TRUE;
                if (i + 1 < end || (q->Solo && (ctl & TD_SPD))) {
                    shorted = TRUE;
                    break;
                }
            }
        }
        if (i < end && !shorted && status == USB_OK)
            break;
        if (q->Solo) {
            USB_HC *hc = p->Dev->Hc;

            /* A full part can still own the element after status writeback. */
            if (!shorted && status == USB_OK && !unlinked && *element != LINK_T)
                break;
            if (shorted || status != USB_OK || unlinked)
                *element = LINK_T;
            QueueReturn(q, first, end, (BOOLEAN)(shorted || status != USB_OK));
            q->Used = 0;
            x->Hc[0] = 0;
            x->Hc[1] = 0;
            x->Hc[2] += actual;
            if (!endedShort && status == USB_OK &&
                (x->Hc[2] < x->Length || x->Hc[3])) {
                if (!q->Cancelling && !x->Marked && hc->Running && !hc->Sleeping &&
                    !hc->Shut && !hc->Closed && !hc->Removed && !hc->Failed &&
                    !hc->Retired && !UHCP(hc)->HostHalt && p->Opened && !p->Closing &&
                    !p->Dev->Gone) {
                    ULONG mp = p->MaxPacket ? p->MaxPacket : 8;
                    ULONG total = (x->Length - x->Hc[2] + mp - 1) / mp + x->Hc[3];
                    ULONG n = total > q->NTd ? q->NTd : total;

                    QueueBuild(q, x, n, total, x->Hc[2]);
                }
                break;
            }
            q->Solo = 0;
            --q->Depth;
            UsbXferDone(x, status, x->Hc[2]);
            break;
        }
        if (shorted || status != USB_OK) {
            *element = LINK_T;
            q->TogQ = QueueRetoggle(q, end, q->Used, p->Toggle);
            q->Stopped = (UCHAR)(status != USB_OK && end < q->Used);
        }
        QueueReturn(q, first, end, (BOOLEAN)(shorted || status != USB_OK));
        first = end;
        --q->Depth;
        UsbXferDone(x, status, actual);
        x = next;
        if (shorted)
            break;
    }
    if (first) {
        q->Used -= first;
        for (i = 0; i < q->Used; ++i)
            q->Chain[i] = q->Chain[first + i];
        for (x = p->Cur; x != NULL; x = x->QNext) {
            if (!x->HwOff)
                x->Hc[0] -= first;
        }
    }
    if (!q->Depth)
        q->Stopped = 0;
    QueueRestart(q);
}

/* Controller lock held. */
static void CheckQh(UQH *q)
{
    if (q->Kind == 1)
        CheckControl(q);
    else
        CheckQueue(q, FALSE);
}

/*
 * A fatal controller error, Host System Error or Host Controller Process
 * Error (UHCI 1.1, section 2.1.2: the controller clears Run/Stop itself).
 * Logged once, its interrupts masked, halted within 2 ms, counted in
 * stalls since the lock is held, or its memory kept (DmaKept); marked
 * failed, and every transfer on its schedule ended with USB_ERR_IO (UHCI
 * takes no client pages). Its ports then read empty, so the worker removes
 * every device behind it. No recovery (record 0018). Why NULL for those
 * errors, their bits in Sts; else the cause the poll found, a frame
 * counter that stopped (design record 0074, section 4). Deferred context,
 * lock held (the poll).
 */
static void UhciFailPipe(USB_PIPE *p)
{
    if (p->Type == USB_EP_INTERRUPT) {
        UQH *q = (UQH *)p->HcPriv;

        if (q != NULL && q->Solo) {
            q->Solo = 0;
            --q->Depth;
        }
    }
    while (p->Cur != NULL) {
        UsbXferDone(p->Cur, USB_ERR_IO, 0);
    }
}

/* Any context. The USBSTS causes an USBINTR value lets through: the two
   registers encode different bits (UHCI 1.1, sections 2.1.2 and 2.1.3),
   and IOC and Short Packet share USB Interrupt. */
static USHORT UhciIrqCauses(USHORT Intr)
{
    return (USHORT)(((Intr & 0x1) ? STS_ERR : 0) |
                    ((Intr & 0x2) ? STS_RD : 0) |
                    ((Intr & 0xC) ? STS_USBINT : 0));
}

/* Interrupt context under exclusion, controller lock held. Leave the
   transaction claim gate open if USBINTR can still assert the line. */
static RDCU_U32 UhciIrqMask(void *Ctx)
{
    UHC *u = (UHC *)Ctx;
    USHORT intr;

    Wr16(u, UR_USBINTR, 0);
    intr = Rd16(u, UR_USBINTR);
    if (intr == 0xFFFF) {
        return FALSE;
    }
    u->IrqCauses = UhciIrqCauses(intr);
    if (intr != 0) {
        return FALSE;
    }
    u->UseIrq = FALSE;
    return TRUE;
}

/* Deferred context, controller lock held, poll and staging locks absent. */
static void UhciFail(UHC *u, USHORT Sts, const char *Why)
{
    USB_HC *hc = u->Hc;
    BOOLEAN halted = FALSE;
    USHORT cmd;
    ULONG i;
    UQH *q;
    UISO *iso;
    int k;

    if (Why != NULL) {
        UsbLog(LOG_ERR, "uhci: %s (status %04x); controller failed\n", Why, Sts);
    } else {
        UsbLog(LOG_ERR, "uhci: %s%s%s (status %04x); controller failed\n",
               (Sts & STS_HSE) ? "host system error" : "",
               (Sts & STS_HSE) && (Sts & STS_HCPE) ? " and " : "",
               (Sts & STS_HCPE) ? "process error" : "", Sts);
    }
    HsIrqSync(hc, UhciIrqMask, u);
    cmd = Rd16(u, UR_USBCMD);
    if (cmd != 0xFFFF) {
        Wr16(u, UR_USBCMD, (USHORT)(cmd & ~1));
        for (i = 0; i <= 20; i++) {
            USHORT s = Rd16(u, UR_USBSTS);
            if (s == 0xFFFF) {
                break;
            }
            if (s & STS_HALTED) {
                halted = TRUE;
                break;
            }
            OsStallUs(100);
        }
    }
    if (!halted) {
        hc->DmaKept = 1;
        UsbLog(LOG_ERR, "uhci: did not halt after the error; its memory kept\n");
    }
    hc->Failed = 1;
    for (k = 0; k < 3; k++) {
        for (q = u->Skel[k].Next; q != NULL; q = q->Next) {
            UhciFailPipe(q->Pipe);
        }
    }
    for (iso = u->IsoList; iso != NULL; iso = iso->Next) {
        UhciFailPipe(iso->Pipe);
    }
}

/* The frame counter's watch (design record 0074, section 4): FRNUM counts
   each frame while Run/Stop is set, the controller not halted and not in
   global suspend, entered or being resumed from (UHCI 1.1, sections 2.1.1,
   2.1.2 and 2.1.4); on such passes its reading unchanged over 250 ms
   that the passes saw, and over the stalls of three of them (design record
   0125), is a controller that stopped without saying so, which no status
   bit reports. TRUE then, logged; the poll fails the controller. Gone: a
   read of all ones in those stalls.
   Deferred context, lock held (the poll). */
static BOOLEAN UhciFrameStopped(UHC *u, USHORT Sts, BOOLEAN *Gone)
{
    USHORT cmd = Rd16(u, UR_USBCMD);
    USHORT fr = Rd16(u, UR_FRNUM);
    USHORT again;
    BOOLEAN counts;
    BOOLEAN moved = FALSE;
    int i;

    counts = (BOOLEAN)(cmd != 0xFFFF && fr != 0xFFFF && (cmd & CMD_RS) && !(cmd & (CMD_EGSM | CMD_FGR)) &&
                       !(Sts & STS_HALTED));
    if (!UsbFrameWatch(&u->Hc->FrameWatch, counts, (ULONG)(fr & 0x7FF), OsTimeMs())) {
        return FALSE;
    }
    for (i = 0; i < USB_FRAME_STALLS && !moved; i++) {
        OsStallUs(100);
        again = Rd16(u, UR_FRNUM);
        if (again == 0xFFFF) {
            /* gone: this pass does nothing more, the next one reads it in
               the status */
            *Gone = TRUE;
            u->Hc->FrameWatch.Synced = 0;
            return FALSE;
        }
        moved = (BOOLEAN)((again & 0x7FF) != (fr & 0x7FF));
    }
    if (!UsbFrameProved(&u->Hc->FrameWatch, moved)) {
        return FALSE;
    }
    UsbLog(LOG_ERR, "uhci: frame counter stopped at %03x for %u ms (command %04x)\n", fr & 0x7FF,
           (unsigned)u->Hc->FrameWatch.Seen, cmd);
    return TRUE;
}

/* Interrupt context inside HsIrqSync, controller lock already held.
   Re-read because the ISR may have acknowledged the earlier snapshot. */
static RDCU_U32 UhciPollFatal(void *Ctx)
{
    UHC *u = (UHC *)Ctx;
    USHORT sts = Rd16(u, UR_USBSTS);
    USHORT fatal = (USHORT)(sts & (STS_HSE | STS_HCPE));

    if (sts == 0xFFFF) {
        return 0;
    }
    if (fatal != 0) {
        Wr16(u, UR_USBSTS, fatal);
    }
    return fatal;
}

/* Deferred context, controller lock held, poll and staging locks absent. */
static void UhciPoll(USB_HC *Hc)
{
    BOOLEAN gone = FALSE;
    UHC *u = UHCP(Hc);
    int k;
    UQH *q;
    USHORT sts;
    USHORT fatal;
    USHORT polled;

    if (u == NULL || Hc->Removed || Hc->Failed || Hc->Sleeping) {
        return;
    }
    /* USBSTS reading all ones is the conventional sign of a controller
       that no longer answers (removed, powered off, or its I/O decoding
       disabled): bits 15:6 are reserved (UHCI 1.1, section 2.1.2). The
       controller is marked removed, as a removal marks it, and left alone,
       instead of taking the read for a controller error at every poll; from
       then on its ports read empty, so the worker removes every device
       behind it. It is marked kept in the same hold of the lock: its halt
       cannot be read, and the pipe closes of those removals, or of a stop
       already past its own mark, give memory back to the pool only
       while DmaKept is clear (design record 0041, question 202) */
    sts = Rd16(u, UR_USBSTS);
    if (sts == 0xFFFF) {
        Hc->Removed = 1;
        Hc->DmaKept = 1;
        UsbLog(LOG_ERR, "uhci: controller gone (status %04x)\n", sts);
        return;
    }
    fatal = (USHORT)(sts & (STS_HSE | STS_HCPE));
    if (fatal != 0 && u->LineOpen) {
        fatal = (USHORT)HsIrqSync(Hc, UhciPollFatal, u);
    }
    if (RdcuSvcAtomicXchg(&u->FatalHse, 0) != 0) {
        fatal = (USHORT)(fatal | STS_HSE);
    }
    if (RdcuSvcAtomicXchg(&u->FatalHcpe, 0) != 0) {
        fatal = (USHORT)(fatal | STS_HCPE);
    }
    /* Leave eligible causes to the ISR while the line is open. */
    polled = (USHORT)(STS_TRANSACTION & ~(u->LineOpen ? u->IrqCauses : 0));
    if (fatal != 0) {
        sts &= u->LineOpen ? polled : (USHORT)(polled | STS_HSE | STS_HCPE);
        if (sts != 0) {
            Wr16(u, UR_USBSTS, sts);
        }
        UhciFail(u, fatal, NULL);
        return;
    }
    if (UhciFrameStopped(u, sts, &gone)) {
        UhciFail(u, sts, "frame counter stopped");
        return;
    }
    if (gone) {
        return;
    }
    for (k = 0; k < 3; k++) {
        for (q = u->Skel[k].Next; q != NULL; q = q->Next) {
            CheckQh(q);
        }
    }
    IsoPoll(u);
    sts &= polled;
    if (sts != 0) {
        Wr16(u, UR_USBSTS, sts);
    }
}

/* Interrupt context, no lock taken. */
static BOOLEAN UhciInterrupt(USB_HC *Hc)
{
    UHC *u = UHCP(Hc);
    USHORT sts;
    USHORT mask;

    if (u == NULL || Hc->Removed || Hc->Retired) {
        return FALSE;
    }
    /* The fatal causes bypass USBINTR while PIRQ is open (UHCI 1.1,
       sections 2.1.3, 4.2.2 and 4.2.3). Once closed, pending causes belong
       to the poll even if another controller asserts this line. */
    if (!u->LineOpen) {
        return FALSE;
    }
    mask = (USHORT)(u->IrqCauses | STS_HSE | STS_HCPE);
    sts = Rd16(u, UR_USBSTS);
    if (sts == 0xFFFF || !(sts & mask)) {
        return FALSE;
    }
    Wr16(u, UR_USBSTS, (USHORT)(sts & mask));
    /* a fatal error kept for the poll to log (record 0012, question 2) */
    /* each cause its own word, by an exchange: the contract has no atomic
       OR, and the poll's take of one cannot lose the other (design record
       0056, section 5.4) */
    if (sts & STS_HSE) {
        (void)RdcuSvcAtomicXchg(&u->FatalHse, 1);
    }
    if (sts & STS_HCPE) {
        (void)RdcuSvcAtomicXchg(&u->FatalHcpe, 1);
    }
    return TRUE;
}

/* Controller lock held, the QH off the schedule. A controller that failed
   while the QH was unlinked: UhciFail walked the skeleton without it, so
   its transfers end here as UhciFail ends the others', and it stays off
   the failed controller's schedule. TRUE then. */
static BOOLEAN UnlinkedFail(UQH *q)
{
    if (!q->Pipe->Dev->Hc->Failed)
        return FALSE;
    UhciFailPipe(q->Pipe);
    q->Cancelling = 0;
    return TRUE;
}

/* Work context, no lock held. Unlink owns the 2 ms wait. Repair and
   publish the element while the QH is still off the schedule. */
static void CancelQueue(UHC *u, UQH *q, BOOLEAN marked)
{
    USB_HC *hc = u->Hc;
    USB_XFER *x;
    OS_IRQL irql;
    ULONG kept = 0;
    ULONG toggle = 0;
    BOOLEAN retoggle = FALSE;
    BOOLEAN gap = FALSE;

    irql = HsLock(hc);
    q->Cancelling = 1;
    HsUnlock(hc, irql);
    QhUnlink(u, q);
    irql = HsLock(hc);
    if (UnlinkedFail(q)) {
        HsUnlock(hc, irql);
        return;
    }
    CheckQueue(q, TRUE);
    for (x = q->Pipe->Cur; x != NULL; x = x->QNext) {
        ULONG first = x->Hc[0];
        ULONG end = first + x->Hc[1];
        ULONG i;

        if (x->HwOff)
            continue;
        if (!marked || x->Marked) {
            if (!retoggle) {
                toggle = q->Pipe->Toggle;
                /* The first still active packet was never accepted. */
                for (i = first; i < end; ++i) {
                    ULONG *td = q->Td[q->Chain[i]];
                    if (td[1] & TD_ACTIVE) {
                        toggle = (td[2] >> 19) & 1;
                        break;
                    }
                }
                retoggle = TRUE;
            }
            if (q->Solo) {
                q->Pipe->Toggle = (UCHAR)toggle;
                q->Solo = 0;
            }
            QueueReturn(q, first, end, TRUE);
            x->HwOff = 1;
            --q->Depth;
            gap = TRUE;
        } else {
            if (gap && kept)
                q->Td[q->Chain[kept - 1]][0] = QueueLink(q, q->Chain[first]);
            if (retoggle)
                toggle = QueueRetoggle(q, first, end, toggle);
            x->Hc[0] = kept;
            for (i = first; i < end; ++i)
                q->Chain[kept++] = q->Chain[i];
            gap = FALSE;
        }
    }
    if (gap && kept)
        q->Td[q->Chain[kept - 1]][0] = LINK_T;
    if (retoggle)
        q->TogQ = toggle;
    q->Used = kept;
    if (!q->Depth)
        q->Stopped = 0;
    q->Qh[1] = q->Stopped ? LINK_T : FirstActive(q);
    HsOrder();
    QhLinkLocked(u, q);
    q->Cancelling = 0;
    HsUnlock(hc, irql);
}

/* Work context, no lock held. */
static void UhciCancel(USB_PIPE *Pipe)
{
    UQH *q = (UQH *)Pipe->HcPriv;
    USB_DEV *d = Pipe->Dev;
    UHC *u = UHCP(d->Hc);
    OS_IRQL irql;
    ULONG i;
    BOOLEAN bounced;

    if (q == NULL) {
        return;
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        IsoCancel(UHCP(Pipe->Dev->Hc), (UISO *)Pipe->HcPriv);
        return;
    }
    if (q->Kind != 1) {
        CancelQueue(u, q, FALSE);
        return;
    }
    irql = HsLock(Pipe->Dev->Hc);
    bounced = (BOOLEAN)(Pipe->Cur == &d->CtlXfer && d->CtlBounce != NULL &&
                        d->CtlXfer.Buf == d->CtlBounce);
    q->Cancelling = 1;
    q->Qh[1] = LINK_T;
    HsUnlock(d->Hc, irql);
    /* A fetched TD can write the element back over terminate. Keep a
       bounced read off the schedule for the QH retirement wait. */
    if (bounced) {
        QhUnlink(u, q);
    } else {
        HsSleepWhole(d->Hc, 2);
    }
    irql = HsLock(d->Hc);
    if (bounced && UnlinkedFail(q)) {
        HsUnlock(d->Hc, irql);
        return;
    }
    CheckQh(q);
    q->Qh[1] = LINK_T;
    for (i = 0; i < q->Used; i++) {
        q->Td[i][1] &= ~TD_ACTIVE;
    }
    q->Used = 0;
    q->Cancelling = 0;
    if (bounced) {
        QhLinkLocked(u, q);
    }
    HsUnlock(d->Hc, irql);
}

/* Work context, no lock held. Control and isochronous pipes retain
   their existing whole-hardware-queue stop. */
static void UhciCancelMarked(USB_PIPE *Pipe)
{
    USB_HC *hc = Pipe->Dev->Hc;
    OS_IRQL irql;
    USB_XFER *x;

    if (Pipe->Type == USB_EP_BULK || Pipe->Type == USB_EP_INTERRUPT) {
        if (Pipe->HcPriv != NULL)
            CancelQueue(UHCP(hc), (UQH *)Pipe->HcPriv, TRUE);
        return;
    }
    UhciCancel(Pipe);
    irql = HsLock(hc);
    for (x = Pipe->Cur; x != NULL; x = x->QNext)
        x->HwOff = 1;
    HsUnlock(hc, irql);
}

static int UhciPipeReset(USB_PIPE *Pipe)
{
    UQH *q = (UQH *)Pipe->HcPriv;

    if (Pipe->Type == USB_EP_ISOCH) {
        return USB_OK;
    }
    if (q != NULL) {
        q->Qh[1] = LINK_T;
    }
    Pipe->Toggle = 0;
    return USB_OK;
}

static int UhciDevInit(USB_DEV *Dev)
{
    (void)Dev;
    return USB_OK;
}

static int UhciDevUpdate(USB_DEV *Dev)
{
    (void)Dev;
    return USB_OK;
}

static void UhciDevFree(USB_DEV *Dev)
{
    (void)Dev;
}

/* Called only after every device/pipe is detached. Verify that DMA is
 * halted before returning private allocations. Work context, no lock held. */
static int UhciRelease(USB_HC *Hc)
{
    UHC *u = UHCP(Hc);
    int i;
    USHORT sts;
    if (u == NULL) return USB_OK;
    /* removed, reading all ones, or its halt not seen: the controller may
       still master this memory, which is kept for the rest of the run,
       nothing freed, as the EHCI and interim xHCI cores keep theirs
       (records 0012 and 0044) */
    if (Hc->Removed || Hc->DmaKept) {
        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);
    }
    if (Hc->Running) return UsbCtlKeepRelease(Hc, USB_ERR_IO);
    sts = Rd16(u, UR_USBSTS);
    if (sts == 0xFFFF) {
        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);
    }
    /* Without a halt proof the refusal latches DmaKept for this run. */
    if (!(sts & STS_HALTED)) return UsbCtlKeepRelease(Hc, USB_ERR_IO);
    if (u->IsoList != NULL) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);
    for (i = 0; i < 3; i++) if (u->Skel[i].Next != NULL) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);
    for (i = 1; i <= UHCI_ASYNC_QHS; i++) HsDmaFree(Hc, u->Skel[i].Qh, UHCI_QH_SIZE);
    for (i = 0; i < USB_SCHED_NODES; i++) HsDmaFree(Hc, u->Tree[i], UHCI_QH_SIZE);
    HsDmaFree(Hc, u->Frames, UHCI_FRAME_BYTES);
    /* the state stays, made at the create, IsoFirst's memory with it
       (design record 0056, section 5.6): the start ended, its blocks back
       in the pool, whose pages the shared layer gives back */
    {
        OS_IRQL irql = HsLock(Hc);
        u->Started = 0;
        HsUnlock(Hc, irql);
    }
    return USB_OK;
}

/*
 * The halt at the host's request (UsbHaltController; record 0018, section
 * 7): Run/Stop cleared and the halt waited for in 500 stalls of 100 us, counted, not
 * timed. No lock is taken and no memory touched: the worker may be inside
 * any call on this controller. A read-modify-write of the command register
 * by such a call can set Run/Stop again; each pass that reads it set writes
 * it clear again, and the halt is taken only with Run/Stop read clear.
 * USB_OK when seen; else DmaKept set, USB_ERR_DMAKEPT. Any thread that may
 * stall, no lock held.
 */
static int UhciHalt(USB_HC *Hc)
{
    UHC *u = UHCP(Hc);
    ULONG i;

    if (u == NULL) {
        return USB_OK;
    }
    if (!UsbCtlHaltEnter(Hc)) {
        /* The power stop can already have proved the halt. */
        if (!Hc->Running && !Hc->DmaKept) {
            return USB_OK;
        }
        Hc->DmaKept = 1;
        return USB_ERR_DMAKEPT;
    }
    (void)RdcuSvcAtomicXchg(&u->HostHalt, 1);
    for (i = 0; u->CtlWriters != 0 && i < 100; i++) {
        OsStallUs(10);
    }
    if (!Hc->Removed && !u->Asleep && u->CtlWriters == 0) {
        for (i = 0; i <= 500 && !u->Asleep; i++) {
            USHORT cmd = Rd16(u, UR_USBCMD);
            USHORT sts = Rd16(u, UR_USBSTS);
            if (cmd == 0xFFFF || sts == 0xFFFF) {
                break;
            }
            if (!(cmd & CMD_RS) && (sts & STS_HALTED)) {
                UsbCtlHaltLeave(Hc);
                return USB_OK;
            }
            if (cmd & 1) {
                Wr16(u, UR_USBCMD, (USHORT)(cmd & ~1));
            }
            OsStallUs(100);
        }
    }
    Hc->DmaKept = 1;
    UsbCtlHaltLeave(Hc);
    UsbLog(LOG_ERR, "uhci: did not halt at the host's request; its memory kept\n");
    return USB_ERR_DMAKEPT;
}

/*
 * The controller given back to its firmware (UsbBiosReturn; design record
 * 0043, section 5.1): HCRESET, each root port's enable and change bits
 * cleared, the Command register put back, then LEGSUP's status bits
 * cleared and every SMI and trap enable left clear, USBPIRQDEN as the
 * firmware had it. UHCI defines no hand-shake with the firmware's SMM code
 * (UHCI 1.1, section 5), so the firmware is not told; and nothing points
 * the controller at the firmware's schedule again, whose memory has no
 * stated lifetime after the take-over, nor are its traps enabled on a
 * halted controller. A reset that does not complete offers nothing, LEGSUP
 * left as the take-over left it, and turns bus mastering off. With nothing
 * owed nothing is written; a read of all ones, at the start, in the
 * reset's wait or of the Command register, refuses, nothing written from there on and the
 * controller still owed (question 362). Called with the controller stopped and released, its I/O window
 * still decoded; work context, no lock held; HCRESET waited for in 1,000
 * stalls of 100 us, counted, never a sleep (question 365).
 */
static int UhciBiosReturn(USB_HC *Hc)
{
    ULONG io = Hc->IoBase;
    ULONG i;
    USHORT cmd;
    int port;
    int r;

    if (!Hc->Bios.Owed) {
        Hc->Bios.Outcome = USB_BIOS_NOT_ACQUIRED;
        return USB_ERR_NODEV;
    }
    if (OsIn16(io + UR_USBCMD) == 0xFFFF) {
        goto gone;
    }
    OsOut16(io + UR_USBCMD, CMD_HCRESET);
    for (i = 0; ((cmd = OsIn16(io + UR_USBCMD)) & CMD_HCRESET) != 0; i++) {
        if (cmd == 0xFFFF) {
            goto gone;
        }
        if (i >= 1000) {
            /* bus mastering off; the Command register read as all ones
               refuses here as at every other read (question 362) */
            ULONG pc = HsPciRead(Hc, 4, 2) & 0xFFFF;
            if (pc == 0xFFFF) {
                goto gone;
            }
            UhciWriteBusMaster(Hc, pc, FALSE);
            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;
            return USB_ERR_TIMEOUT;
        }
        OsStallUs(100);
    }
    /* the address the core gave each device is no longer enabled on the
       bus: Port Enabled cleared, the two change bits written one, which
       clears them (WINUSB 1.2's uhci_stop) */
    for (port = 1; port <= Hc->NumPorts; port++) {
        OsOut16(io + UR_PORTSC(port), PORT_CSC | PORT_PEDC);
    }
    /* HCRESET masked USBINTR. PIRQ can still be open if the previous
       LEGSUP write failed, so prove it before reopening the line. */
    r = UsbIrqBiosCommand(Hc, 0, TRUE,
                          (BOOLEAN)(!Hc->Irq.Armed || (Hc->IrqCommand.Owned &&
                                    UhciIrqPci(Hc, FALSE) == USB_OK)));
    if (r == USB_ERR_NODEV) {
        goto gone;
    }
    if (r != USB_OK) {
        Hc->Bios.Outcome = USB_BIOS_REFUSED;
        UsbLog(LOG_ERR, "uhci: PCI Command restore failed at the hand-back\n");
        return r;
    }
    /* every write-clear status bit cleared and every enable 0, then
       USBPIRQDEN (bit 13) alone as the firmware had it (UHCI 1.1, section
       5.2.1) */
    HsPciWrite(Hc, 0xC0, 0x8F00, 2);
    HsPciWrite(Hc, 0xC0, Hc->Bios.Legsup & 0x2000, 2);
    Hc->Bios.Owed = 0;
    Hc->Bios.Returned = 1;
    Hc->Bios.Outcome = USB_BIOS_NO_PROTOCOL;
    return USB_OK;
gone:
    Hc->Bios.Outcome = USB_BIOS_REFUSED;
    UsbLog(LOG_ERR, "uhci: reads all ones at the hand-back; nothing more written\n");
    return USB_ERR_NODEV;
}

/* Set and verify LEGSUP. Work context with no lock held.
   Bit 13 permits PIRQ (UHCI 1.1, section 5.2.1). */
static int UhciIrqPci(USB_HC *Hc, BOOLEAN On)
{
    RDCU_STATUS write = HsPciWrite(Hc, 0xC0, On ? 0x2000 : 0x8F00, 2);
    USHORT leg = (USHORT)HsPciRead(Hc, 0xC0, 2);

    /* An uncounted write can be verified. Other write failures and
       incomplete reads still owe a mask, even if PCI remains reachable. */
    if ((write != RDCU_OK && write != RDCU_E_PCI_UNCOUNTED) || leg == 0xFFFF) {
        return USB_ERR_IO;
    }
    return ((leg & 0x2000) != 0) == On ? USB_OK : USB_ERR_IO;
}

/* Interrupt context inside HsIrqSync, controller lock held during a
   running switch. At polled takeover the poll cannot run yet. */
static RDCU_U32 UhciIrqOpen(void *Ctx)
{
    UHC *u = (UHC *)Ctx;

    u->PirqOff = FALSE;
    u->LineOpen = TRUE;
    return 0;
}

/* Interrupt context inside HsIrqSync with the controller lock held.
   PIRQ is proven off. */
static RDCU_U32 UhciIrqClose(void *Ctx)
{
    UHC *u = (UHC *)Ctx;

    u->LineOpen = FALSE;
    return 0;
}

/* The PCI steps run in work context with no lock held on entry.
   ON, OFF and PENDING run under interrupt exclusion with the
   controller lock held (records 0052 and 0109). */
static int UhciIrqStep(USB_HC *Hc, int Step)
{
    UHC *u = (UHC *)Hc->Priv;
    USHORT sts;
    USHORT intr;
    OS_IRQL irql;
    int r;

    if (u == NULL) {
        return USB_ERR_NODEV;
    }
    if (!u->Started) {
        return (Step == USB_IRQ_OFF || Step == USB_IRQ_PCI_OFF ||
                Step == USB_IRQ_PCI_OFF_MASKED || Step == USB_IRQ_SLEEP_OFF) ?
               USB_OK : USB_ERR_NODEV;
    }
    switch (Step) {
    case USB_IRQ_PCI_ON:
        if (!u->IrqBuilt) {
            return USB_ERR_PARAM;
        }
        irql = HsLock(Hc);
        if (Hc->Removed || Hc->Retired) {
            HsUnlock(Hc, irql);
            return USB_ERR_NODEV;
        }
        HsIrqSync(Hc, UhciIrqOpen, u);
        HsUnlock(Hc, irql);
        return UhciIrqPci(Hc, TRUE);
    case USB_IRQ_ON:
        if (Rd16(u, UR_USBSTS) == 0xFFFF) {
            return USB_ERR_NODEV;
        }
        /* A transaction cause already in USBSTS raises the line as soon as
           USBINTR enables it, and the handler claims it. */
        intr = (USHORT)(u->SleepIrqSaved ? u->SleepIrq : 0x000F);
        u->IrqCauses = UhciIrqCauses(intr);
        Wr16(u, UR_USBINTR, intr);
        u->SleepIrqSaved = FALSE;
        u->UseIrq = TRUE;
        return USB_OK;
    case USB_IRQ_RESUME_OFF:
    case USB_IRQ_SLEEP_OFF:
    case USB_IRQ_OFF:
        if (Step == USB_IRQ_RESUME_OFF || (Step == USB_IRQ_OFF && Hc->IrqWindowClosed)) {
            /* A reopened window must service any causes whose masks
               have not been proved in this turn. */
            u->LineOpen = (BOOLEAN)(Hc->IrqCommand.StartedLine && !u->PirqOff);
            u->UseIrq = u->LineOpen;
            u->IrqCauses = STS_TRANSACTION;
        }
        /* With PIRQ still unproven, service the unmaskable fatal causes. */
        if (u->PirqOff) {
            u->LineOpen = FALSE;
        }
        if (Rd16(u, UR_USBSTS) == 0xFFFF) {
            return USB_ERR_NODEV;
        }
        if (Step == USB_IRQ_SLEEP_OFF && Hc->Irq.Live) {
            USHORT saved = Rd16(u, UR_USBINTR);
            if (saved == 0xFFFF) {
                return USB_ERR_IO;
            }
            u->SleepIrq = (USHORT)(saved & 0x000F);
            u->SleepIrqSaved = TRUE;
        }
        return UhciIrqMask(u) ? USB_OK : USB_ERR_IO;
    case USB_IRQ_PCI_OFF:
    case USB_IRQ_PCI_OFF_MASKED:
    case USB_IRQ_RESUME_PCI_OFF:
        r = UhciIrqPci(Hc, FALSE);
        if (r == USB_OK) {
            u->PirqOff = TRUE;
            if (Step != USB_IRQ_PCI_OFF) {
                irql = HsLock(Hc);
                HsIrqSync(Hc, UhciIrqClose, u);
                HsUnlock(Hc, irql);
            }
        } else if (Step == USB_IRQ_PCI_OFF && Hc->IrqWindowClosed) {
            /* A powered stop cannot rely on the earlier suspend proof. */
            u->PirqOff = FALSE;
        }
        return r;
    case USB_IRQ_PENDING:
        /* the live mask, as the handler reads it, acknowledging nothing;
           the poll acknowledges none of these while live */
        sts = Rd16(u, UR_USBSTS);
        if (sts == 0xFFFF) {
            return 0;
        }
        return (sts & (STS_USBINT | STS_ERR | STS_RD | STS_HSE | STS_HCPE)) ? 1 : 0;
    default:
        return USB_ERR_PARAM;
    }
}

/*
 * Retirement's part of the core (usbnt.h, HCD_OPS.Retire; design record
 * 0056, section 5.5), called by the stop after the halt or the fence.
 * Proven: every queue head's element link terminated and its TDs made
 * inactive, every isochronous TD made inactive and unlinked from the frame
 * list, none of them the controller's now, so that the transfers the
 * shared layer then ends leave nothing behind; no wait and no register
 * access. Not proven: each pipe's queue head, or isochronous ring, kept
 * where it is on the schedule, the controller possibly still reading it,
 * and no longer named by its pipe, so that the detach frees nothing of it
 * (the state, and so its lists, kept for the run). Work context, no lock
 * held on entry.
 */
static void UhciRetire(USB_HC *Hc, BOOLEAN Proven)
{
    UHC *u = UHCP(Hc);
    OS_IRQL irql;
    UQH *q;
    UISO *iso;
    ULONG i;
    int k;

    if (u == NULL) {
        return;
    }
    irql = HsLock(Hc);
    for (k = 0; k < 3; k++) {
        for (q = u->Skel[k].Next; q != NULL; q = q->Next) {
            if (Proven) {
                q->Qh[1] = LINK_T;
                if (q->Kind == 1) {
                    for (i = 0; i < q->Used; i++)
                        q->Td[i][1] &= ~TD_ACTIVE;
                } else {
                    QueueReturn(q, 0, q->Used, TRUE);
                    q->Depth = 0;
                    q->Solo = 0;
                    q->Stopped = 0;
                }
                q->Used = 0;
            } else if (q->Pipe != NULL) {
                q->Pipe->HcPriv = NULL;
            }
        }
    }
    for (iso = u->IsoList; iso != NULL; iso = iso->Next) {
        if (Proven) {
            for (i = 0; i < iso->Used; i++) {
                ULONG *t = iso->Td[(iso->Head + UISO_TDS - iso->Used + i) % UISO_TDS];
                t[1] &= ~TD_ACTIVE;
                IsoUnlink(u, t);
            }
            iso->Used = 0;
            iso->Started = FALSE;
        } else if (iso->Pipe != NULL) {
            iso->Pipe->HcPriv = NULL;
        }
    }
    HsUnlock(Hc, irql);
}

const HCD_OPS UhciOps = {
    "UHCI",
    UhciStart,
    UhciStop,
    UhciPortStatus,
    UhciPortClearChange,
    UhciPortReset,
    UhciPortDisable,
    UhciDevInit,
    NULL,
    UhciDevUpdate,
    UhciDevFree,
    UhciPipeOpen,
    UhciPipeClose,
    UhciSubmit,
    UhciCancel,
    UhciPipeReset,
    UhciPoll,
    UhciInterrupt,
    NULL,
    UhciRelease,
    UhciHalt,
    NULL,
    NULL,
    NULL,
    UhciBiosReturn,
    UhciIrqStep
    ,
    UhciRetire
    ,
    UhciFrameRead,
    UhciCancelMarked
};

/* ------------------------------------------------------------------ */
/* The core's table on the host contract (design record 0056, step 6;   */
/* record 0057, section 4): each member the front calls for its entry   */
/* (rdcuhost.h states each one's form, context and answers), over the   */
/* shared layer's part (src/common/rdcuctl.c)                           */
/* ------------------------------------------------------------------ */

/* The RDCU_CTL the core gives out is the address of USB_HC's head, its
   first member */
#define CTL_HC(ctl)     ((USB_HC *)(void *)(ctl))

/* The state made once (section 5.6): the shared layer's, then UHC and
   IsoFirst's 1,024 pointers */
static RDCU_STATUS UhciCtlCreate(RDCU_HOST *host, const RDCU_PCI_ID *id, RDCU_CTL **ctl)
{
    USB_HC *hc;
    UHC *u;

    if (UsbCtlNew(host, id, &RdcuCoreUhci, &UhciOps, HC_UHCI, &hc) != USB_OK) {
        return RDCU_E_NOMEM;
    }
    u = (UHC *)OsAlloc(sizeof(UHC));
    if (u == NULL) {
        UsbCtlFree(hc);
        return RDCU_E_NOMEM;
    }
    UsbMemSet(u, 0, sizeof(UHC));
    u->IsoFirst = (ULONG **)OsAlloc(1024 * sizeof(ULONG *));
    if (u->IsoFirst == NULL) {
        OsFree(u);
        UsbCtlFree(hc);
        return RDCU_E_NOMEM;
    }
    UsbMemSet(u->IsoFirst, 0, 1024 * sizeof(ULONG *));
    u->Hc = hc;
    hc->Priv = u;
    hc->QueueOk = 1;
    *ctl = (RDCU_CTL *)(void *)&hc->Head;
    return RDCU_OK;
}

/* A failed start stops the controller, its halt proven or its memory kept
   (rdcuhost.h, RdcuCtlStart); a host's step that failed answers the
   host's own status. Work context, power gate held, no contract lock
   held on entry. May wait. */
static RDCU_STATUS UhciCtlStart(RDCU_CTL *ctl, const RDCU_START *start, RDCU_STARTED *started)
{
    USB_HC *hc = CTL_HC(ctl);
    UHC *u = (UHC *)hc->Priv;
    int r;

    if (start == RDCU_NULL || started == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    u->StepFail = RDCU_OK;
    u->Entered = 0;
    r = UsbCtlStart(hc, start);
    /* an interrupt mode: the switch inside the start, after the masked
       start and RDCU_STEP_BEFORE_ENABLE, by whose return the host's
       handler is connected (design record 0056, section 6.1; record 0052),
       as the OHCI and EHCI cores make it */
    if (r == USB_OK && hc->IrqMode != RDCU_IRQ_NONE) {
        r = UsbControllerInterrupts(hc);
    }
    if (r != USB_OK) {
        /* a start refused before the bring-up touched nothing: a running
           controller is left running (rdcuhost.h, RdcuCtlStart) */
        if (!u->Entered) {
            return UsbCtlStatus(r);
        }
        /* stopped, its halt proven or its memory kept, bus mastering off
           unless kept (the start's own failures have turned it off),
           admission closed */
        if (u->Started) {
            int attempt;

            /* The failed-start handshake offers no exclusion after return. */
            for (attempt = 0; attempt < 3 && !hc->Removed && !hc->Retired &&
                 (hc->Irq.Armed || hc->Irq.Live); attempt++) {
                (void)UsbIrqQuiesce(hc);
            }
            UhciStop(hc);
            if (!hc->DmaKept && u->BmeOn) {
                UhciBusMaster(hc, FALSE);
                u->BmeOn = 0;
            }
        }
        {
            OS_IRQL irql = HsLock(hc);
            hc->Running = 0;
            hc->Shut = 1;
            HsUnlock(hc, irql);
        }
        UsbCtlTell(hc);
        return u->StepFail != RDCU_OK ? u->StepFail : UsbCtlStatus(r);
    }
    started->DeferredPeriodMs = 10;
    started->WorkPeriodMs = 100;
    started->TimerCount = 0;
    started->WorkStackBytes = 0;
    return RDCU_OK;
}

/* Interrupt context, no lock taken. */
static RDCU_BOOL UhciCtlInterrupt(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);

    if (!UsbInterruptController(hc)) {
        return RDCU_FALSE;
    }
    if (hc->Running) {
        HsKick(hc);
    }
    return RDCU_TRUE;
}

/* the seam's two entries of record 0052 under one mode (record 0057,
   question 551), their statuses mapped */
static RDCU_STATUS UhciCtlDelivery(RDCU_CTL *ctl, RDCU_U32 mode)
{
    USB_HC *hc = CTL_HC(ctl);
    int r;

    if (mode == RDCU_IRQ_NONE) {
        r = UsbControllerPolled(hc);
    } else if (mode == hc->IrqMode) {
        r = UsbControllerInterrupts(hc);
    } else {
        return RDCU_E_PARAM;
    }
    switch (r) {
    case USB_OK:        return RDCU_OK;
    case USB_ERR_PARAM: return RDCU_E_PARAM;
    case USB_ERR_NODEV: return RDCU_E_GONE;
    case USB_ERR_BUSY:  return RDCU_E_BUSY;
    default:            return RDCU_E_FAILED;
    }
}

static void UhciCtlDeferred(RDCU_CTL *ctl)
{
    UsbCtlDeferred(CTL_HC(ctl));
}

static RDCU_U32 UhciCtlWork(RDCU_CTL *ctl, RDCU_U32 *not_before)
{
    return UsbCtlWork(CTL_HC(ctl), not_before);
}

/* Work context with the power gate held. Serialize a command write with
   the host's out-of-band halt (record 0056, section 5.7). */
static BOOLEAN UhciPowerCommand(UHC *u, USHORT Cmd)
{
    BOOLEAN allowed;

    (void)RdcuSvcAtomicAdd(&u->CtlWriters, 1);
    allowed = (BOOLEAN)(!u->HostHalt && !u->Hc->Removed);
    if (allowed) {
        Wr16(u, UR_USBCMD, Cmd);
    }
    (void)RdcuSvcAtomicAdd(&u->CtlWriters, -1);
    return allowed;
}

/* Work context, no lock held. UHCI 1.1 sections 2.1.1 and 2.1.2. */
static int UhciPowerWait(UHC *u, USHORT Command, BOOLEAN Halted, ULONG Stalls)
{
    ULONG i;

    for (i = 0; i <= Stalls; i++) {
        USHORT cmd = Rd16(u, UR_USBCMD);
        USHORT sts = Rd16(u, UR_USBSTS);

        if (cmd == 0xFFFF || sts == 0xFFFF) {
            return USB_ERR_NODEV;
        }
        if (u->HostHalt || u->FatalHse || u->FatalHcpe || (sts & (STS_HSE | STS_HCPE))) {
            return USB_ERR_IO;
        }
        if (cmd == Command && ((sts & STS_HALTED) != 0) == Halted) {
            return USB_OK;
        }
        if (i < Stalls) {
            OsStallUs(100);
        }
    }
    return USB_ERR_IO;
}

/* Serialized work, no lock held on entry. */
static int UhciSuspend(UHC *u)
{
    USB_HC *hc = u->Hc;
    OS_IRQL irql;
    USHORT cmd;
    int r;
    USHORT sts;
    USHORT intr;
    ULONG base;
    UISO *iso;
    UQH *q;
    int k;

    r = UsbIrqQuiesceSleep(hc);
    if (r != USB_OK) {
        return hc->Removed || Rd16(u, UR_USBSTS) == 0xFFFF ? USB_ERR_NODEV : USB_ERR_IO;
    }
    irql = HsLock(hc);
    if (hc->Removed || hc->Failed || hc->DmaKept || u->HostHalt) {
        HsUnlock(hc, irql);
        return hc->Removed ? USB_ERR_NODEV : USB_ERR_IO;
    }
    UsbCtlSleepMarks(hc, USB_SLEEP_KEPT);
    HsUnlock(hc, irql);

    cmd = Rd16(u, UR_USBCMD);
    if (cmd == 0xFFFF) {
        return USB_ERR_NODEV;
    }
    u->SleepCmd = (USHORT)(cmd & (CMD_CF | CMD_MAXP));
    if (!UhciPowerCommand(u, u->SleepCmd)) {
        return USB_ERR_IO;
    }
    r = UhciPowerWait(u, u->SleepCmd, TRUE, 500);
    if (r != USB_OK) {
        return r;
    }
    u->SleepFrame = Rd16(u, UR_FRNUM);
    u->SleepSof = OsIn8(u->Io + UR_SOFMOD);
    if (u->SleepFrame == 0xFFFF || u->SleepSof == 0xFF) {
        return USB_ERR_NODEV;
    }
    /* EGSM suspends the bus. Leaving the ports out of selective suspend
       lets Force Global Resume signal them (UHCI 1.1, sections 2.1.1
       and 2.1.7.1). */
    if (!UhciPowerCommand(u, (USHORT)(u->SleepCmd | CMD_EGSM))) {
        return USB_ERR_IO;
    }
    cmd = Rd16(u, UR_USBCMD);
    if (cmd == 0xFFFF) {
        return USB_ERR_NODEV;
    }
    if ((cmd & (CMD_RS | CMD_EGSM)) != CMD_EGSM) {
        return USB_ERR_IO;
    }
    irql = HsLock(hc);
    if (u->FatalHse || u->FatalHcpe) {
        HsUnlock(hc, irql);
        return USB_ERR_IO;
    }
    for (k = 0; k < 3; k++) {
        for (q = u->Skel[k].Next; q != NULL; q = q->Next) {
            CheckQh(q);
        }
    }
    for (iso = u->IsoList; iso != NULL; iso = iso->Next) {
        USB_XFER *x;

        /* Unlinking clears TD_ACTIVE, which still identifies unfinished packets. */
        while ((x = iso->Pipe->Cur) != NULL && x->Busy) {
            ULONG total = 0;
            ULONG i;
            int status = USB_OK;

            for (i = x->Hc[3]; i < x->IsoCount; i++) {
                ULONG ctl = iso->Td[(x->Hc[1] + i) % UISO_TDS][1];

                if (ctl & TD_ACTIVE) {
                    status = USB_ERR_ABORTED;
                } else {
                    IsoReadPacket(&x->Iso[i], ctl);
                    total += x->Iso[i].Actual;
                }
            }
            UsbXferDone(x, status, total);
        }
        IsoUnlinkAll(u, iso);
    }
    HsUnlock(hc, irql);
    /* USB devices have to enter suspend before a following resume. */
    HsSleepB(hc, 10, return HsAbandon(hc));
    irql = HsLock(hc);
    if (hc->Removed) {
        HsUnlock(hc, irql);
        return USB_ERR_NODEV;
    }
    cmd = Rd16(u, UR_USBCMD);
    sts = Rd16(u, UR_USBSTS);
    intr = Rd16(u, UR_USBINTR);
    base = OsIn32(u->Io + UR_FRBASE);
    if (cmd == 0xFFFF || sts == 0xFFFF || intr == 0xFFFF || base == 0xFFFFFFFFUL) {
        r = USB_ERR_NODEV;
    } else if ((cmd & ~CMD_FGR) != (u->SleepCmd | CMD_EGSM) ||
               !(sts & STS_HALTED) || (sts & (STS_HSE | STS_HCPE)) ||
               intr != 0 || base != u->FramesPhys || u->FatalHse || u->FatalHcpe) {
        r = USB_ERR_IO;
    } else {
        UsbIrqCloseWindow(hc);
        (void)RdcuSvcAtomicXchg(&u->Asleep, 1);
        r = u->HostHalt || hc->DmaKept ? USB_ERR_IO : USB_OK;
    }
    HsUnlock(hc, irql);
    return r;
}

/* Serialized work, no lock held. UHCI 1.1 sections 2.1.1 and 2.1.7. */
static int UhciResume(UHC *u)
{
    USB_HC *hc = u->Hc;
    USHORT cmd;
    USHORT sts;
    ULONG base;
    ULONG i;
    ULONG keep = 0;
    OS_IRQL irql;
    int port;
    int r;

    if (hc->Removed) {
        return USB_ERR_NODEV;
    }
    /* D0 can reopen PIRQ even after a polled start. An all-ones
       sample also owes the mask until a write and read-back prove it. */
    u->PirqOff = (BOOLEAN)((HsPciRead(hc, 0xC0, 2) & 0x2000) == 0);
    if (!u->PirqOff) {
        irql = HsLock(hc);
        hc->Irq.Armed = 1;
        HsUnlock(hc, irql);
    }
    r = UsbIrqQuiesceResume(hc);
    if (r != USB_OK) {
        return hc->Removed || Rd16(u, UR_USBSTS) == 0xFFFF ? USB_ERR_NODEV : USB_ERR_IO;
    }
    (void)RdcuSvcAtomicXchg(&u->Asleep, 0);
    if (u->HostHalt || hc->Failed || hc->DmaKept) {
        return USB_ERR_IO;
    }
    cmd = Rd16(u, UR_USBCMD);
    sts = Rd16(u, UR_USBSTS);
    base = OsIn32(u->Io + UR_FRBASE);
    if (cmd == 0xFFFF || sts == 0xFFFF || base == 0xFFFFFFFFUL) {
        return USB_ERR_NODEV;
    }
    if ((cmd & (CMD_RS | CMD_CF | CMD_EGSM | CMD_GRESET | CMD_HCRESET)) !=
        (CMD_CF | CMD_EGSM) || !(sts & STS_HALTED) || base != u->FramesPhys) {
        /* The halt marks itself before it changes USBCMD. */
        return u->HostHalt ? USB_ERR_IO : USB_ERR_LOST;
    }
    if (sts & (STS_HSE | STS_HCPE)) {
        return USB_ERR_IO;
    }
    /* Restore framing while halted. Issue only SOFs during recovery. */
    OsOut32(u->Io + UR_FRBASE, u->FramesPhys);
    Wr16(u, UR_FRNUM, (USHORT)(u->SleepFrame & 0x07FF));
    OsOut8(u->Io + UR_SOFMOD, (UCHAR)(u->SleepSof & 0x7F));
    for (i = 0; i < 1024; i++) {
        u->Frames[i] = LINK_T;
    }
    if (!UhciPowerCommand(u, (USHORT)(u->SleepCmd | CMD_EGSM | CMD_FGR))) {
        return USB_ERR_IO;
    }
    cmd = Rd16(u, UR_USBCMD);
    if (cmd == 0xFFFF) {
        return USB_ERR_NODEV;
    }
    if (!(cmd & CMD_FGR)) {
        return USB_ERR_IO;
    }
    HsSleepB(hc, 20, return HsAbandon(hc));
    r = UhciPowerWait(u, (USHORT)(u->SleepCmd | CMD_EGSM | CMD_FGR), TRUE, 0);
    if (r != USB_OK) {
        return r;
    }
    if (!UhciPowerCommand(u, u->SleepCmd)) {
        return USB_ERR_IO;
    }
    r = UhciPowerWait(u, u->SleepCmd, TRUE, 20);
    if (r != USB_OK) {
        return r;
    }
    if (!UhciPowerCommand(u, (USHORT)(u->SleepCmd | CMD_RS))) {
        return USB_ERR_IO;
    }
    r = UhciPowerWait(u, (USHORT)(u->SleepCmd | CMD_RS), FALSE, 500);
    if (r != USB_OK) {
        return r;
    }
    HsSleepB(hc, 10, return HsAbandon(hc));
    for (port = 1; port <= hc->NumPorts && port <= USB_MAX_PORTS; port++) {
        USHORT sc = Rd16(u, UR_PORTSC(port));

        if (sc == 0xFFFF) {
            return USB_ERR_NODEV;
        }
        if ((sc & (PORT_CCS | PORT_PED | PORT_RWC | PORT_SUSP | PORT_RD | PORT_PR)) ==
            (PORT_CCS | PORT_PED)) {
            keep |= 1UL << (port - 1);
        }
    }
    UsbCtlResumeDevices(hc, keep);
    if (hc->DmaKept) {
        return USB_ERR_IO;
    }
    r = UhciPowerWait(u, (USHORT)(u->SleepCmd | CMD_RS), FALSE, 0);
    if (r != USB_OK) {
        return r;
    }
    if (u->HostHalt) {
        return USB_ERR_IO;
    }
    for (i = 0; i < 1024; i++) {
        u->Frames[i] = u->TreePhys[UsbSchedLeaf(i)] | LINK_QH;
    }
    if (u->HostHalt) {
        return USB_ERR_IO;
    }
    UsbCtlWakeDevices(hc);
    /* Check after publishing wake so a halt racing the sleep marks
       fails resume. A later halt belongs to the running controller. */
    return u->HostHalt ? USB_ERR_IO : USB_OK;
}

/* Serialized work, no lock held. */
static RDCU_STATUS UhciCtlSuspend(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);
    UHC *u = UHCP(hc);
    int r;

    if (hc->Removed) {
        return RDCU_E_GONE;
    }
    if (!hc->Running || hc->Sleeping || u == NULL) {
        return RDCU_E_BUSY;
    }
    r = hc->Failed || hc->DmaKept ? USB_ERR_IO : UhciSuspend(u);
    if (r != USB_OK) {
        return UsbCtlSleepFailed(hc, r);
    }
    HsPollAfter(hc);
    return RDCU_OK;
}

/* Serialized work, no lock held. */
static RDCU_STATUS UhciCtlResume(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);
    UHC *u = UHCP(hc);
    int r;

    if (hc->Sleeping != USB_SLEEP_KEPT) {
        return hc->Removed ? RDCU_E_GONE : RDCU_E_BUSY;
    }
    r = UhciResume(u);
    return r == USB_OK ? RDCU_OK : UsbCtlSleepFailed(hc, r);
}

static RDCU_BOOL UhciCtlStop(RDCU_CTL *ctl, RDCU_BOOL gone)
{
    return UsbCtlStop(CTL_HC(ctl), (BOOLEAN)(gone != RDCU_FALSE)) ? RDCU_TRUE : RDCU_FALSE;
}

/* No controller lock is held or taken. Resume sets Run/Stop through
   UhciPowerCommand, which counts its writer and refuses the write once
   HostHalt is set. UhciHalt waits for counted writers before checking the
   halt. Report kept memory here because UsbCtlTell takes the lock. */
static RDCU_BOOL UhciCtlHalt(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);

    if (UhciHalt(hc) == USB_OK) {
        return RDCU_TRUE;
    }
    /* once for the run with UsbCtlTell (USB_HC.KeptTold; design record
       0056, question 1133) */
    if (RdcuSvcAtomicXchg(&hc->KeptTold, 1) == 0) {
        RdcuSvcDmaKeep(hc->Host);
    }
    return RDCU_FALSE;
}

static void UhciCtlClose(RDCU_CTL *ctl)
{
    UsbCtlClose(CTL_HC(ctl));
}

static void UhciCtlRelease(RDCU_CTL *ctl)
{
    UsbCtlRelease(CTL_HC(ctl));
}

/* the hand-back (record 0057, question 552): after the release; its
   outcome is USB_HC.Bios.Outcome, and NOT_ACQUIRED and NO_CAPABILITY,
   nothing to relinquish, answer RDCU_OK */
static RDCU_STATUS UhciCtlBiosReturn(RDCU_CTL *ctl, RDCU_U32 *outcome)
{
    USB_HC *hc = CTL_HC(ctl);
    int r;

    if (outcome == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    if (hc->DmaKept) {
        *outcome = RDCU_BIOS_REFUSED;
        return RDCU_E_FAILED;
    }
    if (hc->Running || UHCP(hc) != NULL) {
        *outcome = RDCU_BIOS_REFUSED;
        return RDCU_E_BUSY;
    }
    r = UhciBiosReturn(hc);
    *outcome = hc->Bios.Outcome;
    if (r == USB_OK) {
        return RDCU_OK;
    }
    if (r == USB_ERR_TIMEOUT) {
        return RDCU_E_TIMEOUT;
    }
    if (*outcome == RDCU_BIOS_NOT_ACQUIRED || *outcome == RDCU_BIOS_NO_CAPABILITY) {
        return RDCU_OK;
    }
    if (*outcome == RDCU_BIOS_REFUSED) {
        return RDCU_E_REFUSED;
    }
    return RDCU_E_FAILED;
}

/* UHC, IsoFirst's memory and the shared state freed, nothing of a
   controller whose halt was not proven (section 5.6) */
static void UhciCtlDestroy(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);
    UHC *u = (UHC *)hc->Priv;

    if (!hc->DmaKept) {
        OsFree(u->IsoFirst);
        OsFree(u);
        hc->Priv = NULL;
    }
    UsbCtlFree(hc);
}

static RDCU_BOOL UhciCtlShutdown(RDCU_CTL *ctl)
{
    (void)ctl;
    return RDCU_FALSE;
}

/* The snapshot's UHCI part (design record 0072, section 2), the lock
   held: USBCMD to SOFMOD and each PORTSC (UHCI 1.1, section 2.1), none of
   which a read changes, while the core has started the controller; and
   the schedule's heads its start built, each pointer tested first */
static BOOLEAN UhciSnapRegs(USB_HC *Hc, ULONG *Out)
{
    UHC *u = UHCP(Hc);
    int port;

    if (u == NULL) {
        return FALSE;
    }
    Out[0] = Rd16(u, UR_USBCMD);
    Out[1] = Rd16(u, UR_USBSTS);
    Out[2] = Rd16(u, UR_USBINTR);
    Out[3] = Rd16(u, UR_FRNUM);
    Out[4] = OsIn32(u->Io + UR_FRBASE);
    Out[5] = OsIn8(u->Io + UR_SOFMOD);
    for (port = 1; port <= Hc->NumPorts && port <= USB_MAX_PORTS; port++) {
        Out[5 + port] = Rd16(u, UR_PORTSC(port));
    }
    return TRUE;
}

static BOOLEAN UhciSnapSched(USB_HC *Hc, ULONG *Out)
{
    /* the started word: the release frees the schedule before it clears
       it, and the state outlives the release (record 0072, section 2) */
    UHC *u = UHCP(Hc);
    int i;

    if (u == NULL) {
        return FALSE;
    }
    Out[0] = u->Frames != NULL ? u->FramesPhys : RDCU_SNAP_NONE;
    Out[1] = u->Frames != NULL ? u->Frames[0] : RDCU_SNAP_NONE;
    Out[2] = u->Tree[0] != NULL ? u->TreePhys[0] : RDCU_SNAP_NONE;
    for (i = 1; i < 3; i++) {
        Out[1 + 2 * i] = u->Skel[i].Qh != NULL ? u->Skel[i].QhPhys : RDCU_SNAP_NONE;
        Out[2 + 2 * i] = u->Skel[i].Qh != NULL ? u->Skel[i].Qh[0] : RDCU_SNAP_NONE;
    }
    return TRUE;
}

static const USB_SNAP_CORE UhciSnap = { 6, 7, UhciSnapRegs, UhciSnapSched };

static RDCU_STATUS UhciCtlSnapshot(RDCU_CTL *ctl, void *buffer, RDCU_SIZE max, RDCU_SIZE *bytes)
{
    return UsbCtlSnapshot(ctl, &UhciSnap, buffer, max, bytes);
}

/* The log's part, its root ports read by the same readers */
static RDCU_STATUS UhciCtlLogPart(RDCU_CTL *ctl, RDCU_LOG_PART *part)
{
    return UsbCtlLogPart(ctl, part, &UhciSnap);
}

/* The device layer's entries and a client's transfers are the shared
   layer's (src/common/rdcudev.c; record 0056, step 7), RdcuDevSelectAlt
   and RdcuDevReset among them since step 7's rest (question 1234),
   RdcuDevSelectConfig since record 0071, section 10 */

/* The pool packs same-size descriptors into page-aligned runs. The
   shared layer's configuration read can take a 16-bit length, aligned
   to the next power of two and contained within that boundary. */
#define UHCI_DMA_PAGES(bytes) (((bytes) + USB_PAGE_SIZE - 1) / USB_PAGE_SIZE)
#define UHCI_DMA_CONFIG_CAP 0x10000UL
#define UHCI_DMA_CONFIG_PAGES UHCI_DMA_PAGES(UHCI_DMA_CONFIG_CAP)
#define UHCI_DMA_BASE_PAGES (UHCI_DMA_PAGES(UHCI_FRAME_BYTES) + \
    UHCI_DMA_PAGES((USB_SCHED_NODES + UHCI_ASYNC_QHS) * UHCI_QH_SIZE))

/* Work context, serialized with start and stop, no lock or wait. */
static RDCU_STATUS UhciCtlDmaNeed(RDCU_CTL *ctl, RDCU_DMA_NEED *need)
{
    USB_HC *hc = CTL_HC(ctl);
    UHC *u = UHCP(hc);

    if (hc->Removed || (u != NULL && hc->Running && !hc->Sleeping &&
                        !hc->Retired && Rd16(u, UR_USBCMD) == 0xFFFF))
        return RDCU_E_GONE;

    need->Base = UHCI_DMA_BASE_PAGES;
    /* Scratch, default QH, its TDs, and the bounce run with alignment
       slack. For a bulk pipe size for the smallest packet the open takes. */
    need->PerDevice = 2 + UHCI_DMA_PAGES(UHCI_CONTROL_TDS * UHCI_CTL_TD_SIZE) +
                      2 * UHCI_DMA_CONFIG_PAGES - 1;
    need->PerBulkPipe = 1 + UHCI_DMA_PAGES(UHCI_BULK_TDS(UHCI_BULK_MIN_PACKET) * TD_SIZE);
    need->PerIntPipe = 1 + UHCI_DMA_PAGES(UHCI_INT_TDS * TD_SIZE);
    need->Align = UHCI_DMA_CONFIG_CAP;
    need->Boundary = UHCI_DMA_CONFIG_CAP;
    need->Margin = (UHCI_DMA_CONFIG_PAGES - 1) * USB_MAX_DEVICES;
    need->Exact = u != NULL ? RDCU_TRUE : RDCU_FALSE;
    return RDCU_OK;
}

const RDCU_CORE RdcuCoreUhci = {
    RDCU_CONTRACT_VERSION, RDCU_PCI_CLASS_UHCI,
    UhciCtlCreate, UhciCtlStart, UhciCtlInterrupt, UhciCtlDelivery, UhciCtlDeferred, UhciCtlWork,
    UhciCtlSuspend, UhciCtlResume, UhciCtlStop, UhciCtlHalt, UhciCtlClose, UhciCtlRelease,
    UhciCtlBiosReturn, UhciCtlDestroy, UhciCtlShutdown, UhciCtlSnapshot,
    UsbDlXferSubmit, UsbDlXferCancelRequest, UsbDlXferCancel, UsbDlPipeClose, UsbDlPipeReset,
    UsbDlDevControl, UsbDlDevControlData, UsbDlDevInfo, UsbDlDevPipe0,
    UsbDlPipeOpen, UsbDlDevSelectAlt, UsbDlDevReset,
    USB_LOGX_ENTRIES, UhciCtlLogPart, UsbCtlLogClear,
    UsbDlCtlFrame, UsbDlPipeIsoInfo, UsbDlXferCancelOne, UsbDlDevSelectConfig,
    UsbCtlBiosRecord, UhciCtlDmaNeed
};
