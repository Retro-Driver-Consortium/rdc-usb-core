/*
 * hcohci.c - OHCI host controller driver (low and full speed).
 *
 * Each pipe owns an endpoint descriptor on the control, bulk or
 * interrupt list. Completion is detected by comparing the ED head with
 * its tail, once the done queue has returned the descriptors the
 * controller retired (design record 0024). Each start notes whether the
 * firmware had the controller and waits out a hand-back's request still
 * outstanding; a stopped controller is offered back to the firmware by
 * UsbBiosReturn (design record 0043).
 */

#include "usbnt.h"

#define OR_REVISION     0x00
#define OR_CONTROL      0x04
#define OR_CMDSTATUS    0x08
#define OR_INTSTATUS    0x0C
#define OR_INTENABLE    0x10
#define OR_INTDISABLE   0x14
#define OR_HCCA         0x18
#define OR_CTRLHEAD     0x20
#define OR_CTRLCUR      0x24
#define OR_BULKHEAD     0x28
#define OR_BULKCUR      0x2C
#define OR_DONEHEAD     0x30
#define OR_FMINTERVAL   0x34
#define OR_FMREMAINING  0x38
#define OR_FMNUMBER     0x3C
#define OR_PERIODICSTART 0x40
#define OR_LSTHRESHOLD  0x44
#define OR_RHDESCA      0x48
#define OR_RHDESCB      0x4C
#define OR_RHSTATUS     0x50
#define OR_RHPORT(n)    (0x54 + 4 * ((n) - 1))

#define CTL_CBSR3       0x00000003
#define CTL_PLE         0x00000004
#define CTL_IE          0x00000008
#define CTL_CLE         0x00000010
#define CTL_BLE         0x00000020
#define CTL_HCFS_MASK   0x000000C0
#define CTL_HCFS_RESET  0x00000000
#define CTL_HCFS_OPER   0x00000080
#define CTL_HCFS_RESUME 0x00000040  /* OpenHCI 1.0a, section 7.1.2 */
#define CTL_HCFS_SUSP   0x000000C0
#define CTL_LISTS       (CTL_PLE | CTL_IE | CTL_CLE | CTL_BLE)
#define CTL_IR          0x00000100

#define CS_HCR          0x00000001
#define CS_CLF          0x00000002
#define CS_BLF          0x00000004
#define CS_OCR          0x00000008

#define FMI_FIT         0x80000000UL  /* OpenHCI 1.0a, section 7.3.1 */
#define FMR_FRT         0x80000000UL  /* OpenHCI 1.0a, section 7.3.2 */

#define INT_SO          0x00000001
#define INT_WDH         0x00000002
#define INT_SF          0x00000004
#define INT_UE          0x00000010
#define INT_RHSC        0x00000040
#define INT_OC          0x40000000
#define INT_MIE         0x80000000
/* OpenHCI 1.0a, sections 7.1.4 and 7.1.5. */
#define INT_CAUSES      (0x7FUL | INT_OC)

#define RH_CCS          0x00000001
#define RH_PES          0x00000002
#define RH_PSS          0x00000004  /* OpenHCI 1.0a, section 7.4.4 */
#define RH_POCI         0x00000008
#define RH_PRS          0x00000010
#define RH_PPS          0x00000100
#define RH_LSDA         0x00000200
#define RH_CSC          0x00010000
#define RH_PSSC         0x00040000
#define RH_PRSC         0x00100000
#define RH_CHANGES      0x001F0000

#define ED_SKIP         0x00004000
#define ED_ISO          0x00008000
#define ED_DIR_OUT      0x00000800
#define ED_DIR_IN       0x00001000
#define ED_LOWSPEED     0x00002000
#define ED_HALTED       0x00000001
#define ED_CARRY        0x00000002

#define TD_ROUNDING     0x00040000
#define TD_DP_SETUP     0x00000000
#define TD_DP_OUT       0x00080000
#define TD_DP_IN        0x00100000
#define TD_DI_6         0x00C00000
#define TD_NOINT        0x00E00000
#define TD_T_DATA0      0x02000000
#define TD_T_DATA1      0x03000000
#define TD_CC_NOTACC    0xF0000000

#define CC_NOERROR      0
#define CC_CRC          1
#define CC_STALL        4
#define CC_NORESPONSE   5
#define CC_DATAOVERRUN  8
#define CC_DATAUNDERRUN 9

#define OHCI_MAX_TDS    12
#define OHCI_QUEUE_TDS  32

/* Host_Delay of USB 2.0, section 5.11.3, the time the controller takes
   beyond the bus protocol for each transaction. OHCI 1.0a gives no figure
   (its MAXIMUM_OVERHEAD of 210 bit times, section 5.4, is the
   controller's own end-of-frame margin, not a per-transaction delay);
   1,000 ns is an assumption (an ED, a TD and its data fetched across PCI),
   to be tuned by record (record 0022, question 4) */
#define OHCI_HOST_DELAY_NS  1000UL
#define OHCI_HCCA_SIZE  256
#define OHCI_ED_SIZE    32
#define OHCI_HEAD_EDS   3
#define OHCI_MAX_XFER   0x10000UL
#define TD_SIZE         32
/* a general TD's word 7, past the 16 bytes the controller reads and
   writes: 1 while the TD is the controller's, from QueueTds until the done
   queue returns it or software takes it back unretired (record 0024) */
#define TD_OWN          7

/*
 * The OUT packet budget (the setting RdcUsbOhciOutPackets, read once when
 * the controller starts; 0, the default, is no budget). With a budget, an
 * OUT transfer is queued on its ED in parts of at most that many service
 * steps, the next part queued by CheckEd when the last TD of a part has
 * retired; a control transfer stays one transfer (its SETUP once, its
 * STATUS after the last data), its SETUP and STATUS counted in its parts.
 * Every part but the last is a multiple of the packet size and a part after
 * the first takes its data toggle from the ED's toggle carry, so the
 * packets are those of one transfer. It is for QEMU's OHCI emulation, which
 * stops the controller when one pass of a list services one ED more than 33
 * times, and moves an OUT TD one packet a step (hw/usb/hcd-ohci.c,
 * ohci_service_ed_list, since QEMU commit
 * 98e5a8eb4fb9145e9dc336b297ec14390ce88ff9). With no budget the TDs are
 * built as USBNT 1.3 builds them.
 */
#define OHCI_OUT_MIN    3               /* SETUP, one data packet, STATUS */

typedef struct _OED {
    ULONG      *Ed;
    ULONG       EdPhys;
    ULONG      *Td[OHCI_QUEUE_TDS];
    ULONG       TdPhys[OHCI_QUEUE_TDS];
    ULONG       TdStart[OHCI_QUEUE_TDS];
    ULONG       TdLen[OHCI_QUEUE_TDS];
    UCHAR       Chain[OHCI_QUEUE_TDS];
    UCHAR       NTd;
    UCHAR       Solo;
    UCHAR       Stopped;
    UCHAR       Depth;
    UCHAR       Peak;
    UCHAR       Used;
    UCHAR       Dummy;
    UCHAR       Kind;           /* 0 int, 1 control, 2 bulk */
    UCHAR       Linked;
    UCHAR       DataIdx;        /* control: position of data TD or 0xFF */
    UCHAR       Cancelling;     /* OhciCancel running: no next part is queued */
    UCHAR       Node;           /* interrupt: its node of the tree (record 0021) */
    UCHAR       Pad;
    USB_PIPE   *Pipe;
    struct _OED *Next;
    struct _OED *NodeNext;      /* interrupt: the next ED under the same node */
    ULONG       Weight;         /* interrupt: what its placement charged */
} OED;

typedef struct _OHC {
    USB_HC     *Hc;
    UCHAR      *Regs;
    ULONG      *Hcca;
    ULONG       HccaPhys;
    OED         Head[1 + OHCI_HEAD_EDS];        /* interrupt, control, bulk, isochronous; Head[0] has no ED, only the list of interrupt EDs by Next */
    ULONG      *Tree[USB_SCHED_NODES];     /* the tree's EDs, skipped (record 0021) */
    ULONG       TreePhys[USB_SCHED_NODES];
    struct _OED *TreeFirst[USB_SCHED_NODES];   /* the interrupt EDs under each node, by NodeNext */
    ULONG       Load[USB_SCHED_FRAMES];    /* the interrupt load of each frame slot */
    ULONG       IrqCauses;      /* claim eligibility at ON, reopen, or valid OFF read-back */
    BOOLEAN     IrqBuilt;       /* RdcUsbUseInterrupts at the start: the last TDs interrupt on completion (design record 0052) */
    BOOLEAN     WdhMasked;      /* ISR temporarily disabled WDH, under interrupt exclusion */
    UCHAR       WdhSeen;        /* live: the poll has seen WritebackDoneHead set and enabled, not walked (design record 0052, section 7.2) */
    ULONG       WdhSince;       /* OsTimeMs at that first sight */
    ULONG       PollTook;       /* done queues the live poll walked and acknowledged itself, under the lock */
    ULONG       PollSeen;       /* PollTook as USB_IRQ_PENDING last reported it */
    ULONG       IsoQueueMs;   /* replaces the old byte-sized fatal latch and its padding */
    struct _OISO *IsoList;
    ULONG       OutPackets;     /* OUT packet budget per part, 0 none */
    struct _OED *Zombie;        /* closed EDs with TDs the done queue has not returned, by Next (record 0024) */
    UCHAR       DoneBad;        /* a done queue address of no descriptor of ours, logged once */
    UCHAR       DoneWait;       /* walks that found the done queue's next address unknown (record 0024) */
    UCHAR       HaltMark;       /* stopped by the core (OhciFail, OhciHalt): no list enable or state set again; under the lock (record 0018) */
    UCHAR       BmeOn;          /* the start turned bus mastering on (record 0018, section 8) */
    struct _OISO *IsoZombie;    /* closed isochronous pipes with ITDs the done queue has not returned, by IsoNext (record 0024) */
    /* the contract build alone (design record 0056, sections 5.4 to 5.7,
       step 5c). HostHalt: RdcuCtlHalt's mark, its first act, by
       RdcuSvcAtomicXchg; cleared by the next start alone. CoreHalt:
       OhciFail's, under the lock; cleared by the next start alone. The two
       stand for HaltMark, which this build does not read. CtlWriters: the
       turns of HcControl's read-modify-writes in progress, by
       RdcuSvcAtomicAdd under the lock. FatalWord: the handler's pending
       UnrecoverableError, written by it and taken by the poll, each by
       RdcuSvcAtomicXchg. Started: made by the start,
       ended by the release, under the lock; OHCP answers NULL without it.
       StepFail: the host's status of a step that failed the start.
       Entered: the start's bring-up reached, cleared by OhciCtlStart
       before it, so that a start refused before it stops nothing */
    volatile RDCU_U32 HostHalt;
    volatile RDCU_U32 CtlWriters;
    volatile RDCU_U32 Asleep;  /* the host may now remove register power */
    volatile RDCU_U32 FatalWord;
    UCHAR       CoreHalt;
    ULONG       SleepControl, SleepInterval, SleepPeriodic, SleepThreshold;
    ULONG       SleepIrq;
    BOOLEAN     SleepIrqSaved;
    UCHAR       Started;
    UCHAR       Entered;
    UCHAR       Pad5;
    RDCU_STATUS StepFail;
} OHC;

/*
 * Isochronous pipe: an ED on the isochronous list (behind the interrupt
 * EDs of the periodic list) with a ring of isochronous TDs. The ring entry
 * at Head is the ED's dummy tail; ITDs are linked in ring order.
 */
#define OISO_MAX_PACKETS 512
#define OISO_DEFAULT_PACKETS 63

typedef struct _OISO {
    OED         Q;              /* Ed, EdPhys, Kind 3, Linked, Next */
    ULONG       Head;
    ULONG       Used;
    BOOLEAN     Started;
    USHORT      Tds;     /* fits in the padding after Started */
    USB_PIPE   *Pipe;
    struct _OISO *IsoNext;
} OISO;

/* Variable ring arrays follow the header in alignment order. The first
 * packet index needs a second byte only above the small ring's limit.
 * These address helpers use immutable sizing and may run in any context. */
#define OISO_TD(Iso)      ((ULONG **)((Iso) + 1))
#define OISO_PHYS(Iso)    ((ULONG *)(OISO_TD(Iso) + (Iso)->Tds))
#define OISO_FIRST(Iso)   ((UCHAR *)(OISO_PHYS(Iso) + (Iso)->Tds))
#define OISO_FIRST_BYTES(Tds) ((Tds) > 256 ? sizeof(USHORT) : sizeof(UCHAR))
#define OISO_COUNT(Iso)   (OISO_FIRST(Iso) + (Iso)->Tds * OISO_FIRST_BYTES((Iso)->Tds))
#define OISO_OWN(Iso)     (OISO_COUNT(Iso) + (Iso)->Tds)

static ULONG IsoFirst(OISO *Iso, ULONG Idx)
{
    return Iso->Tds > 256 ? ((USHORT *)OISO_FIRST(Iso))[Idx] :
                            OISO_FIRST(Iso)[Idx];
}

/* the state is made at the create and kept across starts (design record
   0056, section 5.6): a test of the started word stands for the seam's test
   of a NULL state */
#define OHCP(hc)    (((OHC *)(hc)->Priv)->Started ? (OHC *)(hc)->Priv : (OHC *)0)

static ULONG Rd(OHC *o, ULONG r) { return MmioRd32(o->Regs + r); }

/* Work context, no lock held. One MMIO read for the start's ownership polls. */
static ULONG OhciPollRead(void *context, ULONG reg)
{
    return Rd((OHC *)context, reg);
}
static void  Wr(OHC *o, ULONG r, ULONG v) { MmioWr32(o->Regs + r, v); }

/* ------------------------------------------------------------------ */
/* Lists                                                                */
/* ------------------------------------------------------------------ */

static void EdLink(OHC *o, OED *q)
{
    OED *head = &o->Head[q->Kind];
    OS_IRQL irql;

    if (q->Linked) {
        return;
    }
    irql = HsLock(o->Hc);
    if (q->Kind == 0) {
        /* after its node of the tree (record 0021) */
        q->Ed[3] = o->Tree[q->Node][3];
        q->NodeNext = o->TreeFirst[q->Node];
        o->Tree[q->Node][3] = q->EdPhys;
        o->TreeFirst[q->Node] = q;
    } else {
        q->Ed[3] = head->Ed[3];
        head->Ed[3] = q->EdPhys;
    }
    q->Next = head->Next;
    head->Next = q;
    q->Linked = 1;
    HsUnlock(o->Hc, irql);
}

/*
 * Zombie: the ED goes on the controller's Zombie list in the same locked
 * step that takes it off its list, so that a done queue walked at any
 * moment finds its TDs (record 0024). The read-modify-writes of HcControl
 * are made under the lock and not at all once the core has stopped the
 * controller (HaltMark, set under the lock): a functional state read
 * before the stop and written back after it would run the controller again
 * after the stop was reported (record 0018, section 7.2); so the list
 * enables are given back on a new read, not by writing back the value read
 * before the sleep. Worker context, no lock held.
 */
static void EdUnlink(OHC *o, OED *q, BOOLEAN Zombie)
{
    OED *prev = &o->Head[q->Kind];
    OS_IRQL irql;

    ULONG ctl = 0;

    if (!q->Linked) {
        return;
    }
    q->Ed[0] |= ED_SKIP;
    /* Removed and sleeping controllers can only be unlinked in memory.
       Resume resets the current EDs before it enables either list. */
    if ((q->Kind == 1 || q->Kind == 2) && !o->Hc->Removed) {
        irql = HsLock(o->Hc);
        /* a turn (design record 0056, section 5.7): counted before the
           marks are read, so that a halt either waits for it or is seen */
        (void)RdcuSvcAtomicAdd(&o->CtlWriters, 1);
        if (!o->HostHalt && !o->CoreHalt && !o->Asleep) {
            ctl = Rd(o, OR_CONTROL);
            Wr(o, OR_CONTROL, ctl & ~(CTL_CLE | CTL_BLE));
        }
        (void)RdcuSvcAtomicAdd(&o->CtlWriters, -1);
        HsUnlock(o->Hc, irql);
    }
    HsSleepWhole(o->Hc, 2);
    irql = HsLock(o->Hc);
    if (q->Kind == 0) {
        /* out of its node's chain: the word that points at it is the node's
           NextED or that of the ED before it (record 0021) */
        ULONG *link = o->Tree[q->Node];
        OED **pp = &o->TreeFirst[q->Node];
        while (*pp != NULL && *pp != q) {
            link = (*pp)->Ed;
            pp = &(*pp)->NodeNext;
        }
        if (*pp != NULL) {
            link[3] = q->Ed[3];
            *pp = q->NodeNext;
        }
    }
    while (prev != NULL && prev->Next != q) {
        prev = prev->Next;
    }
    if (prev != NULL) {
        if (q->Kind != 0) {
            prev->Ed[3] = q->Ed[3];
        }
        prev->Next = q->Next;
    }
    q->Linked = 0;
    if (Zombie) {
        q->Next = o->Zombie;
        o->Zombie = q;
    }
    HsUnlock(o->Hc, irql);
    if (o->Hc->Removed) {
        return;
    }
    if (q->Kind == 1 || q->Kind == 2) {
        irql = HsLock(o->Hc);
        /* the second half, a turn of its own (section 5.7) */
        (void)RdcuSvcAtomicAdd(&o->CtlWriters, 1);
        if (!o->HostHalt && !o->CoreHalt && !o->Asleep) {
            Wr(o, OR_CTRLCUR, 0);
            Wr(o, OR_BULKCUR, 0);
            Wr(o, OR_CONTROL, Rd(o, OR_CONTROL) | (ctl & (CTL_CLE | CTL_BLE)));
            Wr(o, OR_CMDSTATUS, CS_CLF | CS_BLF);
        }
        (void)RdcuSvcAtomicAdd(&o->CtlWriters, -1);
        HsUnlock(o->Hc, irql);
    } else {
        HsSleepWhole(o->Hc, 2);
    }
}

/* ------------------------------------------------------------------ */
/* Controller                                                           */
/* ------------------------------------------------------------------ */

/*
 * PCI bus mastering (bit 2 of the Command register, offset 04h, PCI Local
 * Bus 2.x) turned on or off by a read-modify-write of that register; one
 * that reads all ones (the function gone) is not written. The start turns
 * it off once the core owns the controller (after any firmware hand-off,
 * whose schedule needs it until then) and on only after USBRESET
 * is proven; a start that fails after that turns it off again (design record
 * 0018, section 8). Work context, no lock held.
 */
static void OhciBusMaster(USB_HC *Hc, BOOLEAN On)
{
    ULONG c = UsbIrqReadCommand(Hc);
    RDCU_STATUS write;

    if (c != 0xFFFF) {
        c = On ? (c | 4) : (c & ~4UL);
        write = Hc->IrqCommand.Owned ? HsPciWrite(Hc, 4, c & 0xFF, 1) :
                                       HsPciWrite(Hc, 4, c, 2);
        if (write == RDCU_E_PCI_UNCOUNTED) {
            ULONG read = HsPciRead(Hc, 4, 2) & 0xFFFF;

            write = (read != 0xFFFF && !((read ^ c) & 4)) ? RDCU_OK : RDCU_E_IO;
        }
        if (write != RDCU_OK) {
            UsbLog(LOG_ERR, "ohci: PCI Command bus-master %s write failed\n",
                   On ? "enable" : "disable");
        }
    }
}

/* OHC's row of section 5.6's inventory (design record 0056): what each
   start resets, field by field; Hc, Started, Entered and StepFail are not
   in it (the create's, the start's and OhciCtlStart's). The lists are
   empty and CtlWriters 0 by then, the release having run. Lock held: the
   row and the started word are written in one hold; the three words the
   halt and the handler read and write by exchange or atomic add (HostHalt,
   CtlWriters, FatalWord) are written by exchange too (sections 5.4 and
   5.7) */
static void OhciStartReset(OHC *o)
{
    o->Regs = NULL;
    o->Hcca = NULL;
    o->HccaPhys = 0;
    UsbMemSet(o->Head, 0, sizeof(o->Head));
    UsbMemSet(o->Tree, 0, sizeof(o->Tree));
    UsbMemSet(o->TreePhys, 0, sizeof(o->TreePhys));
    UsbMemSet(o->TreeFirst, 0, sizeof(o->TreeFirst));
    UsbMemSet(o->Load, 0, sizeof(o->Load));
    o->IrqCauses = 0;
    o->IrqBuilt = FALSE;
    o->WdhSeen = 0;
    o->WdhMasked = FALSE;
    o->WdhSince = 0;
    o->PollTook = 0;
    o->PollSeen = 0;
    o->IsoQueueMs = 0;
    o->IsoList = NULL;
    o->OutPackets = 0;
    o->Zombie = NULL;
    o->DoneBad = 0;
    o->DoneWait = 0;
    o->HaltMark = 0;
    o->BmeOn = 0;
    o->IsoZombie = NULL;
    (void)RdcuSvcAtomicXchg(&o->HostHalt, 0);
    (void)RdcuSvcAtomicXchg(&o->CtlWriters, 0);
    (void)RdcuSvcAtomicXchg(&o->Asleep, 0);
    (void)RdcuSvcAtomicXchg(&o->FatalWord, 0);
    o->CoreHalt = 0;
    o->SleepIrqSaved = FALSE;
}

/* Work context, no lock held. Build the schedule before taking the
   reset-to-operational window (OpenHCI 1.0a, section 5.1.1.4). */
static int OhciMakeSchedule(OHC *o)
{
    USB_HC *Hc = o->Hc;
    ULONG i;

    o->Hcca = (ULONG *)HsDmaAlloc(Hc, OHCI_HCCA_SIZE, &o->HccaPhys);
    if (o->Hcca == NULL) {
        return USB_ERR_NOMEM;
    }
    for (i = 1; i <= OHCI_HEAD_EDS; i++) {
        o->Head[i].Ed = (ULONG *)HsDmaAlloc(Hc, OHCI_ED_SIZE, &o->Head[i].EdPhys);
        if (o->Head[i].Ed == NULL) {
            return USB_ERR_NOMEM;
        }
        o->Head[i].Ed[0] = ED_SKIP;
        o->Head[i].Kind = (UCHAR)i;
    }
    /* periodic list: interrupt EDs, then the isochronous EDs. The interrupt
       part is a static tree of 63 skipped EDs (OHCI 1.0a, section 5.2.7.2,
       Figures 5-4 and 5-5): each node's NextED its parent, the node of
       period one's the isochronous head, and HccaInterruptTable entry i
       (section 4.4.2.1) leaf i (record 0021, section 2, A) */
    for (i = 0; i < USB_SCHED_NODES; i++) {
        o->Tree[i] = (ULONG *)HsDmaAlloc(Hc, OHCI_ED_SIZE, &o->TreePhys[i]);
        if (o->Tree[i] == NULL) {
            return USB_ERR_NOMEM;
        }
        o->Tree[i][0] = ED_SKIP;
    }
    for (i = 0; i < USB_SCHED_NODES; i++) {
        o->Tree[i][3] = (i == 0) ? o->Head[3].EdPhys : o->TreePhys[UsbSchedParent(i)];
    }
    for (i = 0; i < 32; i++) {
        o->Hcca[i] = o->TreePhys[UsbSchedLeaf(i)];
    }
    return USB_OK;
}

/* Work context, no lock held. Only the ownership polls park. */
static int OhciStartUp(USB_HC *Hc)
{
    OHC *o;
    ULONG fi;
    ULONG ctl;
    ULONG desc;
    ULONG i;
    ULONG ports;
    RDCU_STATUS wait;

    /* each start reports afresh; what is owed, and a request still
       outstanding, stay (design record 0043, section 3) */
    Hc->Bios.Acquired = 0;
    Hc->Bios.Returned = 0;
    Hc->Bios.Outcome = 0;
    /* made at the create: OHC's row of the inventory reset field by
       field, Hc kept, the marks with it before the first register write;
       the row and the started word in one hold of the lock (design record
       0056, sections 5.6 and 5.7; question 1173) */
    o = (OHC *)Hc->Priv;
    o->Entered = 1;
    {
        OS_IRQL irql = HsLock(Hc);
        OhciStartReset(o);
        o->Started = 1;
        HsUnlock(Hc, irql);
    }
    o->Regs = Hc->Mmio;
    /* the setting decides only the descriptors' interrupt-on-completion
       bits; the start enables nothing, whatever it says, and the mode is
       live only once the host's handler is connected and the switch made
       (design record 0052, section 3) */
    /* RdcUsbUseInterrupts is RDCU_START.IrqMode on the contract (design
       record 0056, section 6.2) */
    o->IrqBuilt = (BOOLEAN)(Hc->IrqMode != RDCU_IRQ_NONE);
    o->IrqCauses = 0;
    o->IsoQueueMs = HsGetConfig(Hc, RDCU_SET_ISO_QUEUE_MS, "RdcUsbIsoQueueMs",
                               RDCU_SET_ISO_QUEUE_MS_DEFAULT);
    o->OutPackets = HsGetConfig(Hc, RDCU_SET_OHCI_OUT_PACKETS, "RdcUsbOhciOutPackets", 0);
    if (o->OutPackets != 0 && o->OutPackets < OHCI_OUT_MIN) {
        o->OutPackets = OHCI_OUT_MIN;
    }
    if (Rd(o, OR_REVISION) == 0xFFFFFFFF) {
        return USB_ERR_NODEV;
    }

    ctl = Rd(o, OR_CONTROL);
    /* what the firmware had when first found: InterruptRouting set
       (design record 0043, section 3) */
    if (!Hc->Bios.Noted) {
        Hc->Bios.Noted = 1;
        Hc->Bios.Saved = (UCHAR)((ctl & CTL_IR) ? 1 : 0);
    }
    /* a hand-back's OwnershipChangeRequest still outstanding: the read
       above proves nothing, since the firmware may answer it between that
       read and a write of the core's, and would then be setting up a
       controller the start writes. So only OwnershipChangeRequest, which
       an OS driver may write whoever owns the controller (OpenHCI 1.0a,
       section 5.1.1.3), is written until InterruptRouting reads set, within
       the take-over's own bound; set, the ordinary ownership change below
       takes the controller; not set after two requests, the firmware is
       taken as not answering and the start goes on as from
       InterruptRouting clear (design record 0043, section 5.2) */
    if (Hc->Bios.Offered) {
#define OHCI_FIRMWARE_WAIT_MS 1000UL
        Wr(o, OR_CMDSTATUS, CS_OCR);
        wait = HsPollRegOn(Hc->Host, OhciPollRead, o, OR_CONTROL, CTL_IR, CTL_IR,
                           OHCI_FIRMWARE_WAIT_MS, Hc->StartPollStallUs);
        if (wait == RDCU_E_CANCELLED || wait == RDCU_E_GONE)
            return (int)wait;
        ctl = Rd(o, OR_CONTROL);
        if (wait == RDCU_E_TIMEOUT) {
            Hc->Bios.Offered = 0;
            UsbLog(LOG_ERR, "ohci: the firmware did not answer an outstanding ownership request; taking the controller\n");
        }
    }
    if (!(ctl & CTL_IR)) {
        Wr(o, OR_INTDISABLE, INT_MIE);
    }
    if (ctl & CTL_IR) {
        /* an SMM driver owns the controller (OHCI 1.0a, section 5.1.1.3.3);
           its SMI on the ownership change is raised only while
           MasterInterruptEnable and OwnershipChange are enabled (sections
           6.5, 6.5.8, 7.1.4, 7.1.5), so MasterInterruptEnable is left as it
           is until the change and OwnershipChange is enabled for it */
#define OHCI_SMM_WAIT_MS 1000UL
        Wr(o, OR_INTENABLE, INT_OC);
        Wr(o, OR_CMDSTATUS, CS_OCR);
        wait = HsPollRegOn(Hc->Host, OhciPollRead, o, OR_CONTROL, CTL_IR, 0,
                           OHCI_SMM_WAIT_MS, Hc->StartPollStallUs);
        if (wait == RDCU_E_CANCELLED || wait == RDCU_E_GONE)
            return (int)wait;
        /* masked before the routing changes and before anything is logged:
           with InterruptRouting clear, an event the firmware left enabled
           would reach the host bus's interrupt line (section 7.1.2), which
           no handler of the core's serves yet; the read back makes sure the
           mask has reached the controller */
        Wr(o, OR_INTDISABLE, INT_MIE);
        (void)Rd(o, OR_INTENABLE);
        if (Rd(o, OR_CONTROL) & CTL_IR) {
            Wr(o, OR_CONTROL, Rd(o, OR_CONTROL) & ~CTL_IR);
            UsbLog(LOG_ERR, "ohci: BIOS did not release controller, forcing\n");
        } else {
            UsbLog(LOG_INFO, "ohci: BIOS handoff done\n");
        }
        /* the controller the core's, released or forced: taken from the
           firmware, and owed back to it; a request of a hand-back is no
           longer outstanding (design record 0043, sections 3 and 5.2) */
        Hc->Bios.Acquired = 1;
        Hc->Bios.Owed = 1;
        Hc->Bios.Offered = 0;
    } else if ((ctl & CTL_HCFS_MASK) != CTL_HCFS_RESET) {
        Wr(o, OR_CONTROL, CTL_HCFS_RESET);
#define OHCI_RESET_SLEEP_MS 50UL
        HsSleepB(Hc, OHCI_RESET_SLEEP_MS, return HsAbandon(Hc));
    }
    /* the controller the core's, any SMM driver's ownership handed over
       (its schedule needed bus mastering until then) and a BIOS driver's
       stopped by USBRESET: bus mastering off until the reset, cut only
       after the stop, since a controller whose bus mastering goes off
       mid-schedule may report a system error (OhciBusMaster) */
    OhciBusMaster(Hc, FALSE);
    /* the host's step after the firmware's hand-off and before the core's
       reset (design record 0056, section 6.4) */
    o->StepFail = RdcuSvcCtlStep(Hc->Host, RDCU_STEP_BEFORE_RESET);
    if (o->StepFail != RDCU_OK) {
        return USB_ERR_IO;
    }

    fi = Rd(o, OR_FMINTERVAL) & 0x3FFF;
    if (fi < 11000 || fi > 13000) {
        fi = 11999;
    }
    if (OhciMakeSchedule(o) != USB_OK)
        return USB_ERR_NOMEM;

    /* PCI configuration may wait. Prove that the firmware's schedule
       cannot run before re-enabling bus mastering ahead of HCR. */
    ctl = Rd(o, OR_CONTROL);
    if ((ctl & CTL_HCFS_MASK) != CTL_HCFS_RESET) {
        Wr(o, OR_CONTROL, CTL_HCFS_RESET);
        ctl = Rd(o, OR_CONTROL);
        if (ctl == 0xFFFFFFFFUL)
            return USB_ERR_NODEV;
        if ((ctl & CTL_HCFS_MASK) != CTL_HCFS_RESET)
            return USB_ERR_IO;
    }
    if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE)
        return HsAbandon(Hc);
    OhciBusMaster(Hc, TRUE);
    o->BmeOn = 1;
    if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE)
        return HsAbandon(Hc);

    /* OpenHCI 1.0a, section 5.1.1.4: HCR normally clears within 10 us.
       Once it clears, only MMIO is allowed until USBOPERATIONAL. */
#define OHCI_HCR_STALL_US 10UL
#define OHCI_HCR_WAIT_US  RDCU_START_SEG_STALL_US
    Wr(o, OR_CMDSTATUS, CS_HCR);
    for (i = 0;; i += OHCI_HCR_STALL_US) {
        if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE)
            return HsAbandon(Hc);
        if (!(Rd(o, OR_CMDSTATUS) & CS_HCR))
            break;
        if (i >= OHCI_HCR_WAIT_US) {
            UsbLog(LOG_ERR, "ohci: reset failed\n");
            return USB_ERR_IO;
        }
        OsStallUs(OHCI_HCR_STALL_US);
    }

    Wr(o, OR_HCCA, o->HccaPhys);
    Wr(o, OR_CTRLHEAD, o->Head[1].EdPhys);
    Wr(o, OR_BULKHEAD, o->Head[2].EdPhys);
    Wr(o, OR_CTRLCUR, 0);
    Wr(o, OR_BULKCUR, 0);
    Wr(o, OR_INTDISABLE, 0xC000007F);
    Wr(o, OR_INTSTATUS, 0xC000007F);
    Wr(o, OR_FMINTERVAL, ((((fi - 210) * 6) / 7) << 16) | fi | ((Rd(o, OR_FMINTERVAL) & 0x80000000) ^ 0x80000000));
    Wr(o, OR_PERIODICSTART, (fi * 9) / 10);
    Wr(o, OR_LSTHRESHOLD, 0x628);
    Wr(o, OR_CONTROL, CTL_HCFS_OPER | CTL_PLE | CTL_IE | CTL_CLE | CTL_BLE | CTL_CBSR3);
#define OHCI_OPER_SLEEP_MS 2UL
    HsSleepB(Hc, OHCI_OPER_SLEEP_MS, return HsAbandon(Hc));
    if ((Rd(o, OR_CONTROL) & CTL_HCFS_MASK) != CTL_HCFS_OPER) {
        UsbLog(LOG_ERR, "ohci: controller did not become operational\n");
        return USB_ERR_IO;
    }
    /* the host's step after the masked start: every cause disabled above
       (design record 0056, section 6.4; record 0052) */
    o->StepFail = RdcuSvcCtlStep(Hc->Host, RDCU_STEP_BEFORE_ENABLE);
    if (o->StepFail != RDCU_OK) {
        return USB_ERR_IO;
    }

    desc = Rd(o, OR_RHDESCA);
    ports = desc & 0xFF;
    if (ports > USB_MAX_PORTS) {
        ports = USB_MAX_PORTS;
    }
    if (ports > 15) {
        ports = 15;
    }
    if (!(desc & 0x200)) {
        Wr(o, OR_RHSTATUS, 0x10000);
        if (desc & 0x100) {
            for (i = 1; i <= ports; i++) {
                Wr(o, OR_RHPORT(i), RH_PPS);
            }
        }
#define OHCI_POWER_UNIT_MS 2UL
#define OHCI_POWER_MIN_MS 20UL
        i = ((desc >> 24) & 0xFF) * OHCI_POWER_UNIT_MS;
        HsSleepB(Hc, i < OHCI_POWER_MIN_MS ? OHCI_POWER_MIN_MS : i, return HsAbandon(Hc));
    }
    Hc->NumPorts = (UCHAR)ports;
    Hc->MaxXfer = OHCI_MAX_XFER;
    Hc->IsoOk = 1;
    /* the isochronous slice's MaxPackets (design record 0063, section 5,
       step 3o): one packet to an ITD, with a dummy tail */
    Hc->IsoMaxPackets = OISO_DEFAULT_PACKETS;
    Hc->Running = 1;
    UsbLog(LOG_INFO, "ohci: %u ports, revision %x\n", ports, Rd(o, OR_REVISION) & 0xFF);
    if (o->OutPackets != 0) {
        UsbLog(LOG_INFO, "ohci: OUT transfers in parts of at most %u packets\n", o->OutPackets);
    }
    return USB_OK;
}

/*
 * The start; one that fails after it has turned bus mastering on turns it
 * off again, so that a controller left set up but not running cannot
 * master memory the core no longer serves, and a later start finds it off
 * (design record 0018, section 8). Work context, no lock held.
 */
static int OhciStart(USB_HC *Hc)
{
    int r = OhciStartUp(Hc);
    OHC *o = (OHC *)Hc->Priv;

    if (r != USB_OK && o != NULL && o->BmeOn) {
        OhciBusMaster(Hc, FALSE);
        o->BmeOn = 0;
    }
    return r;
}

static void OhciStop(USB_HC *Hc)
{
    OHC *o = OHCP(Hc);

    if (o == NULL) {
        return;
    }
    /* a controller marked removed is not touched again (record 0012); its
       halt cannot be read, so its memory is kept, as the EHCI and interim
       xHCI cores keep theirs; one that reads all ones after the writes has
       gone from the bus unmarked, its halt as unreadable (design record
       0044) */
    if (Hc->Removed) {
        Hc->DmaKept = 1;
        UsbLog(LOG_ERR, "ohci: removed at the stop; its memory kept\n");
    } else {
        Wr(o, OR_INTDISABLE, INT_MIE);
        (void)Rd(o, OR_INTENABLE);
        Wr(o, OR_CONTROL, CTL_HCFS_RESET);
        /* RdcuCtlStop answers whether the halt was proven and the release
           cannot fail, so the stop waits for USBRESET read, within the
           halt's bound of 500 stalls of 100 us, writing it again at each
           read of another state but the last; not seen, or all ones, the
           memory kept
           (design record 0056, section 5.5, the proof) */
        {
            ULONG i;
            ULONG ctl = 0xFFFFFFFF;

            for (i = 0; i <= 500; i++) {
                ctl = Rd(o, OR_CONTROL);
                if (ctl == 0xFFFFFFFF || (ctl & CTL_HCFS_MASK) == CTL_HCFS_RESET || i == 500) {
                    break;
                }
                Wr(o, OR_CONTROL, CTL_HCFS_RESET);
                OsStallUs(100);
            }
            if (ctl == 0xFFFFFFFF || (ctl & CTL_HCFS_MASK) != CTL_HCFS_RESET) {
                OS_IRQL irql = HsLock(Hc);
                Hc->DmaKept = 1;
                HsUnlock(Hc, irql);
                UsbLog(LOG_ERR, "ohci: its halt not seen at the stop; its memory kept\n");
            }
        }
    }
    Hc->Running = 0;
}

/* ------------------------------------------------------------------ */
/* Root ports                                                           */
/* ------------------------------------------------------------------ */

static ULONG OhciPortStatus(USB_HC *Hc, int Port)
{
    OHC *o = OHCP(Hc);
    ULONG sc;
    ULONG ps = 0;

    /* a controller marked removed has no port, whatever its registers read
       later, so that the worker removes every device behind it (record 0012);
       nor has one marked failed (record 0018) */
    if (Hc->Removed || Hc->Failed) {
        return 0;
    }
    sc = Rd(o, OR_RHPORT(Port));
    if (sc == 0xFFFFFFFF) {
        return 0;
    }
    if (sc & RH_CCS) ps |= PS_CONNECT;
    if (sc & RH_PES) ps |= PS_ENABLE;
    if (sc & RH_CSC) ps |= PS_CHANGE;
    if (sc & RH_PPS) ps |= PS_POWER;
    /* PortOverCurrentIndicator (OHCI 1.0a, section 7.4.4), for the port's
       change line and the snapshot (design record 0072, section 6) */
    if (sc & RH_POCI) ps |= PS_OVERCURRENT;
    ps |= (ULONG)((sc & RH_LSDA) ? USB_SPEED_LOW : USB_SPEED_FULL) << PS_SPEED_SHIFT;
    return ps;
}

static void OhciPortClearChange(USB_HC *Hc, int Port)
{
    OHC *o = OHCP(Hc);

    Wr(o, OR_RHPORT(Port), RH_CHANGES & ~RH_PRSC);
}

/* A reset already running on the port, one the firmware started before
   the hand-over (the cause of xHCI98 issue 15, on OHCI; design record
   0074, section 2): PortResetStatus is ended by the controller, which then
   sets PortResetStatusChange (OHCI 1.0a, section 7.4.4); that the start's
   resets end it is not relied on. So it is waited out, up to the bound of
   the core's own reset, and the PortResetStatusChange it left, or any
   earlier one still standing, cleared before the core's own reset, whose
   end that bit must then mean. The bound is a budget of 10 ms sleeps,
   not an exact time. Work context, no lock held; the cancel word abandons
   the wait as it abandons the reset (class B), nothing more written. */
static int OhciPortReset(USB_HC *Hc, int Port, UCHAR *Speed)
{
    OHC *o = OHCP(Hc);
    ULONG sc;
    ULONG start;
    HS_SEEN seen;

    sc = Rd(o, OR_RHPORT(Port));
    if (sc == 0xFFFFFFFF) {
        return USB_ERR_NODEV;
    }
    if (sc & RH_PRS) {
        start = OsTimeMs();
        HsSeenStart(&seen, start);
        while (sc & RH_PRS) {
            if (HsSeenMs(&seen, OsTimeMs(), 200 + 1) > 200) {
                UsbLog(LOG_ERR, "ohci: port %d reset found running did not end (status %08x)\n", Port, sc);
                return USB_ERR_TIMEOUT;
            }
            HsSleepB(Hc, 10, return HsAbandon(Hc));
            sc = Rd(o, OR_RHPORT(Port));
            if (sc == 0xFFFFFFFF) {
                return USB_ERR_NODEV;
            }
        }
        UsbLog(LOG_INFO, "ohci: port %d reset found running, waited out in %u ms\n", Port,
               (unsigned)(OsTimeMs() - start));
    }
    if (sc & RH_PRSC) {
        Wr(o, OR_RHPORT(Port), RH_PRSC);
    }
    Wr(o, OR_RHPORT(Port), RH_PRS);
    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        /* class B (design record 0056, section 4): the cancel word abandons
           the reset, nothing more written; a port left in reset signalling
           ends with the stop's halt */
        HsSleepB(Hc, 10, return HsAbandon(Hc));
        sc = Rd(o, OR_RHPORT(Port));
        if (sc == 0xFFFFFFFF) {
            return USB_ERR_NODEV;   /* gone in the reset */
        }
        if (sc & RH_PRSC) {
            break;
        }
        if (HsSeenMs(&seen, OsTimeMs(), 200 + 1) > 200) {
            UsbLog(LOG_ERR, "ohci: port %d reset timeout\n", Port);
            return USB_ERR_TIMEOUT;
        }
    }
    Wr(o, OR_RHPORT(Port), RH_PRSC);
    HsSleepB(Hc, 10, return HsAbandon(Hc));
    sc = Rd(o, OR_RHPORT(Port));
    if (sc == 0xFFFFFFFF || !(sc & RH_CCS)) {
        return USB_ERR_NODEV;
    }
    if (!(sc & RH_PES)) {
        return USB_ERR_IO;
    }
    *Speed = (UCHAR)((sc & RH_LSDA) ? USB_SPEED_LOW : USB_SPEED_FULL);
    return USB_OK;
}

static void OhciPortDisable(USB_HC *Hc, int Port)
{
    OHC *o = OHCP(Hc);

    Wr(o, OR_RHPORT(Port), RH_CCS);
}

/* ------------------------------------------------------------------ */
/* Isochronous                                                          */
/* ------------------------------------------------------------------ */

#define ITD_CC_NOTACC   0xF0000000

static int CcStatus(ULONG cc);
#define PSW_NOTACC      0xE000

/* lock held: the frame counter read for the axis (design record 0063,
   sections 4.1 and 5, step 3o). OHCI counts no microframes; FALSE for a
   controller that reads all ones, gone but not yet marked removed */
static BOOLEAN OhciFrameRead(USB_HC *Hc, ULONG *Raw, ULONG *Mask, ULONG *Uf)
{
    OHC *o = OHCP(Hc);
    ULONG raw;

    if (o == NULL) {
        return FALSE;
    }
    raw = Rd(o, OR_FMNUMBER);
    if (raw == 0xFFFFFFFFUL) {
        return FALSE;
    }
    *Raw = raw & 0xFFFF;
    *Mask = 0xFFFF;
    *Uf = USB_NO_UFRAME;
    return TRUE;
}

/* Work context, no lock held. */
static void IsoFree(USB_HC *Hc, OISO *iso)
{
    ULONG i;

    for (i = 0; i < iso->Tds; i++) {
        if (OISO_TD(iso)[i] != NULL) {
            HsDmaFree(Hc, OISO_TD(iso)[i], TD_SIZE);
        }
    }
    if (iso->Q.Ed != NULL) {
        HsDmaFree(Hc, iso->Q.Ed, OHCI_ED_SIZE);
    }
    OsFree(iso);
}

/* Worker context, no lock held. */
static int IsoOpen(OHC *o, USB_PIPE *Pipe)
{
    OISO *iso;
    ULONG packets = OISO_DEFAULT_PACKETS;
    ULONG slots = Pipe->IsoSlots;
    ULONG tds, i;
    OS_IRQL irql;
    UCHAR smask;
    int r;

    if (o->IsoQueueMs != 0) {
        /* Clamp before multiplying an arbitrary setting by eight. */
        if (o->IsoQueueMs > (OISO_MAX_PACKETS - 8) * (slots / 8)) {
            packets = OISO_MAX_PACKETS;
        } else {
            packets = (o->IsoQueueMs * 8 + slots - 1) / slots + 8;
            if (packets < OISO_DEFAULT_PACKETS) {
                packets = OISO_DEFAULT_PACKETS;
            }
        }
    }
    tds = packets + 1;  /* one dummy tail */
    iso = (OISO *)OsAlloc(sizeof(*iso) + tds * (sizeof(ULONG *) +
                          sizeof(ULONG) + OISO_FIRST_BYTES(tds) +
                          2 * sizeof(UCHAR)));
    if (iso == NULL) {
        return USB_ERR_NOMEM;
    }
    iso->Tds = (USHORT)tds;
    iso->Q.Ed = (ULONG *)HsDmaAlloc(o->Hc, OHCI_ED_SIZE, &iso->Q.EdPhys);
    if (iso->Q.Ed == NULL) {
        IsoFree(o->Hc, iso);
        return USB_ERR_NOMEM;
    }
    for (i = 0; i < iso->Tds; i++) {
        OISO_TD(iso)[i] = (ULONG *)HsDmaAlloc(o->Hc, TD_SIZE, &OISO_PHYS(iso)[i]);
        if (OISO_TD(iso)[i] == NULL) {
            IsoFree(o->Hc, iso);
            return USB_ERR_NOMEM;
        }
    }
    for (i = 0; i < iso->Tds; i++) {
        OISO_TD(iso)[i][2] = OISO_PHYS(iso)[(i + 1) % iso->Tds];
    }
    iso->Pipe = Pipe;
    iso->Q.Pipe = Pipe;
    iso->Q.Kind = 3;
    iso->Q.Ed[0] = Pipe->Dev->Address | ((ULONG)Pipe->Endpoint << 7) | (Pipe->DirIn ? ED_DIR_IN : ED_DIR_OUT) |
                   ED_ISO | ((ULONG)(Pipe->MaxPacket & 0x7FF) << 16);
    iso->Q.Ed[1] = OISO_PHYS(iso)[0];
    iso->Q.Ed[2] = OISO_PHYS(iso)[0];
    /* its bus time charged in every frame slot, since its frame is chosen
       at each submission; refused when it does not fit (record 0022,
       section 2.5, questions 1 and 3) */
    iso->Q.Weight = UsbSchedBusTime(Pipe->Dev->Speed, TRUE, Pipe->DirIn, Pipe->MaxPacket & 0x7FF,
                                    OHCI_HOST_DELAY_NS, TRUE);
    irql = HsLock(o->Hc);
    r = UsbSchedPlace(o->Load, 1, 8, 1, iso->Q.Weight, USB_SCHED_FS_LIMIT, &iso->Q.Node, &smask);
    if (r == USB_OK) {
        iso->IsoNext = o->IsoList;
        o->IsoList = iso;
    }
    HsUnlock(o->Hc, irql);
    if (r != USB_OK) {
        UsbSchedLogNoBw(Pipe, FALSE);
        IsoFree(o->Hc, iso);
        return r;
    }
    Pipe->IsoMaxPackets = packets;
    Pipe->HcPriv = iso;
    EdLink(o, &iso->Q);
    return USB_OK;
}

/* Controller lock held, after the ED gives up its ring. A retired
   ITD can still be a link in a done queue the HC has yet to hand off. */
static void IsoReturnUnretired(OISO *iso)
{
    ULONG k;

    for (k = 0; k < iso->Tds; k++) {
        if (OISO_OWN(iso)[k] && (OISO_TD(iso)[k][0] >> 28) >= 0xE) {
            OISO_OWN(iso)[k] = 0;
        }
    }
}

/* Controller lock held and list processing quiesced. The done queue
   still owns any ITD it has yet to return. */
static void IsoTakeBack(OISO *iso)
{
    iso->Q.Ed[2] = OISO_PHYS(iso)[iso->Head];
    iso->Q.Ed[1] = OISO_PHYS(iso)[iso->Head];
    IsoReturnUnretired(iso);
    iso->Used = 0;
    iso->Started = FALSE;
}

static void IsoPoll(OHC *o, BOOLEAN Quiesced);

/* Serialized work, no lock held on entry. */
static void IsoCancel(OISO *iso)
{
    USB_HC *hc = iso->Pipe->Dev->Hc;
    USB_XFER *x;
    OS_IRQL irql = HsLock(hc);

    iso->Q.Ed[0] |= ED_SKIP;
    /* Suspend already disabled the lists and drained the done queue. */
    if (!OHCP(hc)->Asleep) {
        HsUnlock(hc, irql);
        HsSleepWhole(hc, 2);
        irql = HsLock(hc);
        /* what retired by now keeps its own status and count */
        if (!hc->Removed && !hc->Failed)
            IsoPoll(OHCP(hc), FALSE);
    }
    /* In the hold that takes the ring back: a poll before the caller ends
       these must not read them as finished (record 0120). */
    for (x = iso->Pipe->Cur; x != NULL; x = x->QNext)
        x->HwOff = 1;
    IsoTakeBack(iso);
    iso->Q.Ed[0] &= ~ED_SKIP;
    HsUnlock(hc, irql);
}

/*
 * The ring of a closed isochronous pipe, as a closed pipe's ED (record
 * 0024): its ITDs the controller never retired (condition code still
 * NotAccessed) are software's again, the ED unlinked; while one it retired
 * has not come back through the done queue, the ring goes on IsoZombie, in
 * the same locked step that takes it off IsoList, so that a done queue
 * naming that ITD, and the TDs of other pipes behind it, is still walked;
 * ZombieReap frees it once they are back. A controller whose stop was not
 * seen may still reach the ring: kept, not given back to the pool to
 * be used again (record 0018). Worker context, no lock held.
 */
static void IsoClose(OHC *o, USB_PIPE *Pipe)
{
    OISO *iso = (OISO *)Pipe->HcPriv;
    OISO **pp;
    OS_IRQL irql;
    BOOLEAN out = FALSE;
    ULONG k;

    EdUnlink(o, &iso->Q, FALSE);
    irql = HsLock(o->Hc);
    for (pp = &o->IsoList; *pp != NULL; pp = &(*pp)->IsoNext) {
        if (*pp == iso) {
            *pp = iso->IsoNext;
            break;
        }
    }
    UsbSchedFree(o->Load, 1, iso->Q.Node, 1, iso->Q.Weight);
    if (!o->Hc->DmaKept) {
        IsoReturnUnretired(iso);
    }
    for (k = 0; k < iso->Tds; k++) {
        if (OISO_OWN(iso)[k]) {
            out = TRUE;
        }
    }
    if (out && !o->Hc->DmaKept) {
        iso->IsoNext = o->IsoZombie;
        o->IsoZombie = iso;
    }
    HsUnlock(o->Hc, irql);
    Pipe->HcPriv = NULL;
    if (!out && !o->Hc->DmaKept) {
        IsoFree(o->Hc, iso);
    }
}

/* Submit context, controller lock held. The first packet's length has
   already been checked. Return the exclusive packet end and the buffer end. */
static ULONG IsoGroupEnd(USB_XFER *X, ULONG Per, ULONG First, ULONG MaxPacket, ULONG *Last)
{
    ULONG first = X->Phys + X->Iso[First].Offset;
    ULONG j = First + 1;

    *Last = first + X->Iso[First].Length - 1;
    while (Per == 1 && j < X->IsoCount && j - First < 8 &&
           X->Iso[j].Length != 0 && X->Iso[j].Length <= MaxPacket &&
           X->Iso[j].Offset == X->Iso[j - 1].Offset + X->Iso[j - 1].Length) {
        ULONG end = X->Phys + X->Iso[j].Offset + X->Iso[j].Length - 1;

        if ((end >> 12) - (first >> 12) > 1) {
            break;
        }
        *Last = end;
        j++;
    }
    return j;
}

/*
 * A submit's context (RdcuXferSubmit), controller lock held, never waits.
 * The transfer is placed by the shared layer's rules
 * (RdcuIsoPlace, design record 0063, section 4.4, step 3o): its start from
 * the policy and the frame asked, its leading packets before now + Lead
 * late, a refused start and a full span answered. Its packets go into ITDs
 * of up to 8 frames whose data is contiguous and touches at most two pages.
 */
static int IsoSubmit(OHC *o, USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    OISO *iso = (OISO *)p->HcPriv;
    ULONG per = p->IsoSlots / 8;
    ULONG n = X->IsoCount;
    ULONG start;
    ULONG i, j, k, slot, td, ntd = 0;
    ULONG now;
    ULONG uf;
    RDCU_ISO_ASK ask;
    RDCU_ISO_PLAN plan;
    int placed;

    if (per == 0) {
        per = 1;
    }
    now = UsbIsoFrameNow(o->Hc, &uf);
    ask.Policy = X->IsoPolicy;
    ask.StartFrame = X->IsoStart;
    ask.Count = n;
    ask.Interval = p->IsoSlots;
    ask.Now = now;
    ask.NowUf = 0;               /* OHCI counts no microframes */
    ask.Lead = USB_ISO_LEAD_FRAMES;
    ask.Restart = USB_ISO_RESTART_FRAMES;
    ask.Ahead = USB_ISO_AHEAD_FRAMES;
    ask.Behind = USB_ISO_BEHIND_FRAMES;
    ask.Span = USB_ISO_SPAN_FRAMES;
    ask.Started = iso->Started;
    ask.NextFrame = p->IsoNext;
    ask.NextUf = 0;
    placed = RdcuIsoPlace(&ask, &plan);
    if (placed == RDCU_ISOP_E_FRAME) {
        return USB_ERR_FRAME;
    }
    if (placed == RDCU_ISOP_E_BUSY) {
        return USB_ERR_BUSY;
    }
    if (placed != RDCU_ISOP_OK) {
        return USB_ERR_PARAM;
    }
    start = plan.Frame;
    /* Frame completion returns capacity before the done queue returns
       ownership. Check the entire span before writing even its first ITD. */
    for (i = plan.Late; i < n; i = j) {
        ULONG first = X->Phys + X->Iso[i].Offset;
        ULONG last;

        if (X->Iso[i].Length == 0 || X->Iso[i].Length > p->MaxPacket) {
            return USB_ERR_PARAM;
        }
        slot = (iso->Head + ntd) % iso->Tds;
        if (iso->Used + ntd + 2 > iso->Tds || OISO_OWN(iso)[slot]) {
            return USB_ERR_BUSY;
        }
        j = IsoGroupEnd(X, per, i, p->MaxPacket, &last);
        if ((last >> 12) - (first >> 12) > 1) {
            return USB_ERR_PARAM;
        }
        ntd++;
    }
    if (plan.Restarted) {
        p->IsoLate = 1;
    }
    for (i = 0; i < n; i++) {
        X->Iso[i].Actual = 0;
        X->Iso[i].Status = (i < plan.Late) ? USB_ERR_FRAME : USB_ERR_BUSY;
    }
    for (td = 0, i = plan.Late; td < ntd; td++, i = j) {
        ULONG bp0 = (X->Phys + X->Iso[i].Offset) & ~0xFFFUL;
        ULONG last;
        ULONG *t;

        j = IsoGroupEnd(X, per, i, p->MaxPacket, &last);
        slot = (iso->Head + td) % iso->Tds;
        t = OISO_TD(iso)[slot];
        /* DI=7 still queues the retired ITD but leaves the done counter
           unchanged. DI=6 ensures a handoff even if cancel removes every
           later ITD (OpenHCI 1.0a, sections 4.3.2 and 6.4.4.6). */
        t[0] = ((start + i * per) & 0xFFFF) | ((ULONG)(j - i - 1) << 24) | ITD_CC_NOTACC |
               ((o->IrqBuilt && j == n) ? 0 : TD_DI_6);
        t[1] = bp0;
        t[2] = OISO_PHYS(iso)[(slot + 1) % iso->Tds];
        t[3] = last;
        for (k = 0; k < 4; k++) {
            ULONG a = i + 2 * k, b = i + 2 * k + 1;
            ULONG lo = (a < j) ? (PSW_NOTACC | ((X->Phys + X->Iso[a].Offset - bp0) & 0x1FFF)) : 0;
            ULONG hi = (b < j) ? (PSW_NOTACC | ((X->Phys + X->Iso[b].Offset - bp0) & 0x1FFF)) : 0;
            t[4 + k] = lo | (hi << 16);
        }
        if (iso->Tds > 256) {
            ((USHORT *)OISO_FIRST(iso))[slot] = (USHORT)i;
        } else {
            OISO_FIRST(iso)[slot] = (UCHAR)i;
        }
        OISO_COUNT(iso)[slot] = (UCHAR)(j - i);
    }
    X->Hc[0] = start;
    X->Hc[1] = iso->Head;
    X->Hc[2] = per;
    X->Hc[3] = ntd;
    X->IsoFrame = start;
    iso->Head = (iso->Head + ntd) % iso->Tds;
    iso->Used += ntd;
    iso->Started = TRUE;
    p->IsoNext = plan.NextFrame;
    /* The done walk must see ownership for every ITD the new tail exposes. */
    for (td = 0; td < ntd; td++) {
        OISO_OWN(iso)[(X->Hc[1] + td) % iso->Tds] = 1;
    }
    iso->Q.Ed[1] = OISO_PHYS(iso)[iso->Head];
    return USB_OK;
}

/* Deferred or worker context, controller lock held. After quiescing, an ITD still owned by the
   controller may contain both finished packets and untouched offsets. */
static BOOLEAN IsoReadItd(OISO *Iso, USB_XFER *X, ULONG Idx, BOOLEAN KeepPending, ULONG *Total)
{
    ULONG *t = OISO_TD(Iso)[Idx];
    ULONG first = IsoFirst(Iso, Idx);
    ULONG i;
    BOOLEAN complete = TRUE;

    for (i = 0; i < OISO_COUNT(Iso)[Idx]; i++) {
        USB_ISO_PACKET *pk = &X->Iso[first + i];
        ULONG psw = (t[4 + i / 2] >> ((i & 1) * 16)) & 0xFFFF;
        ULONG cc = psw >> 12;

        if (cc >= 0xE) {
            if (KeepPending) {
                complete = FALSE;
                continue;
            }
            pk->Status = USB_ERR_IO;
            pk->Actual = 0;
        } else if (cc == CC_NOERROR || cc == CC_DATAUNDERRUN) {
            pk->Status = USB_OK;
            pk->Actual = (USHORT)(X->Pipe->DirIn ? (psw & 0x7FF) : pk->Length);
        } else {
            pk->Status = CcStatus(cc);
            pk->Actual = (USHORT)(X->Pipe->DirIn ? (psw & 0x7FF) : 0);
        }
        *Total += pk->Actual;
    }
    return complete;
}

/* Deferred context, or the suspend's worker context for Quiesced;
   controller lock held. A quiesced schedule with the done queues drained
   can collect returned ITDs using ownership while the shared clock is idle. */
static void IsoPoll(OHC *o, BOOLEAN Quiesced)
{
    OISO *iso;
    ULONG now;
    ULONG uf;

    if (o->IsoList == NULL) {
        return;
    }
    now = Quiesced ? 0 : UsbIsoFrameNow(o->Hc, &uf);
    for (iso = o->IsoList; iso != NULL; iso = iso->IsoNext) {
        USB_PIPE *p = iso->Pipe;
        USB_XFER *X;
        while ((X = p->Cur) != NULL && X->Busy && !X->HwOff) {
            ULONG n = X->IsoCount;
            ULONG last = X->Hc[0] + (n - 1) * X->Hc[2];
            ULONG ntd = X->Hc[3];
            ULONG head = iso->Q.Ed[2] & ~0xFUL;
            ULONG total = 0;
            ULONG k;
            BOOLEAN out = FALSE;
            if (!Quiesced && (LONG)(now - (last + 1)) < 0) {
                break;
            }
            for (k = 0; k < ntd; k++) {
                ULONG idx = (X->Hc[1] + k) % iso->Tds;

                if (OISO_PHYS(iso)[idx] == head || (Quiesced && OISO_OWN(iso)[idx])) {
                    out = TRUE;
                }
            }
            if (out) {
                /* Not retired yet. The controller retires an expired ITD
                   at its next visit of the ED. An ED it does not visit
                   keeps its requests until a cancel or close: a poll
                   cannot wait for the proof that the controller is not
                   inside an ITD (record 0024, section 6). */
                break;
            }
            for (k = 0; k < ntd; k++) {
                (void)IsoReadItd(iso, X, (X->Hc[1] + k) % iso->Tds, FALSE, &total);
            }
            iso->Used -= (iso->Used >= ntd) ? ntd : iso->Used;
            UsbXferDone(X, USB_OK, total);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Pipes                                                                */
/* ------------------------------------------------------------------ */

static void EdSetEndpoint(OED *q, USB_PIPE *p)
{
    ULONG v = p->Dev->Address | ((ULONG)p->Endpoint << 7) | ((ULONG)p->MaxPacket << 16);

    if (p->Dev->Speed == USB_SPEED_LOW) {
        v |= ED_LOWSPEED;
    }
    q->Ed[0] = (q->Ed[0] & ED_SKIP) | v;
}

static void EdFree(USB_HC *Hc, OED *q)
{
    int i;

    for (i = 0; i < q->NTd; i++) {
        HsDmaFree(Hc, q->Td[i], TD_SIZE);
    }
    HsDmaFree(Hc, q->Ed, OHCI_ED_SIZE);
    OsFree(q);
}

typedef struct _DONE_ENTRY {
    ULONG  Phys;
    ULONG *Td;
    UCHAR *IsoOwn;
} DONE_ENTRY;

typedef struct _DONE_INDEX {
    DONE_ENTRY *Entries;
    ULONG       Slots;
} DONE_INDEX;

static BOOLEAN DoneWalk(OHC *o, const DONE_INDEX *Index);

/*
 * The TD of q whose address is Phys, or -1. Lock held.
 */
static int EdTdAt(OED *q, ULONG Phys)
{
    int k;

    for (k = 0; k < q->NTd; k++) {
        if (q->TdPhys[k] == Phys) {
            return k;
        }
    }
    return -1;
}

/* Lock held. The tail is immediately after the last queued TD. */
static int EdHeadPos(const OED *q, ULONG head)
{
    int k;

    for (k = 0; k < q->Used; k++) {
        if (q->TdPhys[q->Chain[k]] == (head & ~0xFUL))
            break;
    }
    return k;
}

/* ED stopped and lock held. Retired TDs remain owned by the done queue
 * (OHCI 1.0a, section 4.4.2). The bound is the transfer's end in Chain. */
static void EdTakeBack(OED *q, int head, int end)
{
    int k;

    for (k = head; k < end; k++)
        q->Td[q->Chain[k]][TD_OWN] = 0;
}

/* Lock held. Move the retained suffix and adjust its transfer records. */
static void EdRemove(OED *q, int first, int end, USB_XFER *next)
{
    int k;
    int count = end - first;

    if (!count)
        return;
    for (k = end; k < q->Used; k++)
        q->Chain[k - count] = q->Chain[k];
    q->Used -= (UCHAR)count;
    for (; next != NULL; next = next->QNext) {
        if (!next->HwOff)
            next->Hc[4] -= count;
    }
}

/* TRUE while a TD of q is the controller's */
static BOOLEAN EdOut(OED *q)
{
    int k;

    for (k = 0; k < q->NTd; k++) {
        if (q->Td[k][TD_OWN] != 0) {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * Waits up to 10 ms, in 1 ms sleeps, walking the done queue under the lock
 * each time, until retired TDs removed from Chain have come back
 * (record 0024). The surviving queue does not extend this wait. Worker context,
 * no lock held.
 */
static void EdWaitBack(OHC *o, OED *q)
{
    HS_SEEN seen;
    OS_IRQL irql;
    BOOLEAN out;

    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        irql = HsLock(o->Hc);
        if (o->Asleep) {
            HsUnlock(o->Hc, irql);
            return;
        }
        (void)DoneWalk(o, NULL);
        {
            UCHAR queued[OHCI_QUEUE_TDS];
            int k;

            UsbMemSet(queued, 0, sizeof(queued));
            for (k = 0; k < q->Used; k++)
                queued[q->Chain[k]] = 1;
            out = FALSE;
            for (k = 0; k < q->NTd; k++) {
                if (!queued[k] && q->Td[k][TD_OWN]) {
                    out = TRUE;
                    break;
                }
            }
        }
        HsUnlock(o->Hc, irql);
        if (!out || o->Hc->Removed || HsSeenMs(&seen, OsTimeMs(), 10 + 1) > 10) {
            return;
        }
        /* class P (design record 0056, section 4): where the cancel word
           ends the sleep, 100 us are stalled in its place, so that the loop
           goes on to its own bound with time passing */
        if (!HsCancelled(HsSleep(o->Hc, 1))) { } else { OsStallUs(100); }
    }
}

/*
 * Frees the closed EDs whose TDs have all come back (record 0024): taken off
 * the list under the lock, freed after it, since the sub-pool's free takes
 * the lock itself. All, when All is set (the controller halted and reset,
 * at the release). None but at the release on a controller whose stop was
 * not seen (DmaKept), which may still reach them (record 0018). Worker
 * context, no lock held.
 */
static void ZombieReap(OHC *o, BOOLEAN All)
{
    OED *ready = NULL;
    OED **pp;
    OISO *isoReady = NULL;
    OISO **ip;
    OS_IRQL irql;

    if (!All && o->Hc->DmaKept) {
        return;
    }
    irql = HsLock(o->Hc);
    pp = &o->Zombie;
    while (*pp != NULL) {
        OED *q = *pp;
        if (All || !EdOut(q)) {
            *pp = q->Next;
            q->Next = ready;
            ready = q;
        } else {
            pp = &q->Next;
        }
    }
    /* the closed isochronous rings likewise, once no ITD is out */
    ip = &o->IsoZombie;
    while (*ip != NULL) {
        OISO *iso = *ip;
        ULONG k;
        BOOLEAN out = FALSE;
        for (k = 0; k < iso->Tds && !All; k++) {
            if (OISO_OWN(iso)[k]) {
                out = TRUE;
            }
        }
        if (!out) {
            *ip = iso->IsoNext;
            iso->IsoNext = isoReady;
            isoReady = iso;
        } else {
            ip = &iso->IsoNext;
        }
    }
    HsUnlock(o->Hc, irql);
    while (ready != NULL) {
        OED *q = ready;
        ready = q->Next;
        EdFree(o->Hc, q);
    }
    while (isoReady != NULL) {
        OISO *iso = isoReady;
        isoReady = iso->IsoNext;
        IsoFree(o->Hc, iso);
    }
}

static int OhciPipeOpen(USB_PIPE *Pipe)
{
    OHC *o = OHCP(Pipe->Dev->Hc);
    OED *q;
    int i;

    if (Pipe->Type == USB_EP_ISOCH) {
        return IsoOpen(o, Pipe);
    }
    q = (OED *)OsAlloc(sizeof(OED));
    if (q == NULL) {
        return USB_ERR_NOMEM;
    }
    q->Pipe = Pipe;
    q->Kind = (UCHAR)((Pipe->Type == USB_EP_INTERRUPT) ? 0 : (Pipe->Type == USB_EP_CONTROL) ? 1 : 2);
    q->NTd = q->Kind == 1 ? OHCI_MAX_TDS : OHCI_QUEUE_TDS;
    q->Ed = (ULONG *)HsDmaAlloc(Pipe->Dev->Hc, OHCI_ED_SIZE, &q->EdPhys);
    if (q->Ed == NULL) {
        OsFree(q);
        return USB_ERR_NOMEM;
    }
    for (i = 0; i < q->NTd; i++) {
        q->Td[i] = (ULONG *)HsDmaAlloc(Pipe->Dev->Hc, TD_SIZE, &q->TdPhys[i]);
        if (q->Td[i] == NULL) {
            EdFree(Pipe->Dev->Hc, q);
            return USB_ERR_NOMEM;
        }
    }
    q->Dummy = 0;
    EdSetEndpoint(q, Pipe);
    q->Ed[1] = q->TdPhys[0];
    q->Ed[2] = q->TdPhys[0];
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
        q->Weight = UsbSchedBusTime(Pipe->Dev->Speed, FALSE, Pipe->DirIn, Pipe->MaxPacket ? Pipe->MaxPacket : 8,
                                    OHCI_HOST_DELAY_NS, TRUE);
        irql = HsLock(Pipe->Dev->Hc);
        r = UsbSchedPlace(o->Load, 1, per, 1, q->Weight, USB_SCHED_FS_LIMIT, &q->Node, &smask);
        if (r == USB_ERR_NOBW && Pipe->Dev->IsHub) {
            forced = TRUE;
            r = UsbSchedPlace(o->Load, 1, per, 1, q->Weight, USB_SCHED_NO_LIMIT, &q->Node, &smask);
        }
        HsUnlock(Pipe->Dev->Hc, irql);
        if (r == USB_ERR_NOBW || forced) {
            UsbSchedLogNoBw(Pipe, forced);
        }
        if (r != USB_OK) {
            EdFree(Pipe->Dev->Hc, q);
            return r;
        }
    }
    Pipe->HcPriv = q;
    EdLink(o, q);
    return USB_OK;
}

static void OhciPipeClose(USB_PIPE *Pipe)
{
    OHC *o = OHCP(Pipe->Dev->Hc);
    OED *q = (OED *)Pipe->HcPriv;

    if (q == NULL) {
        return;
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        IsoClose(o, Pipe);
        ZombieReap(o, FALSE);
        return;
    }
    /* listed on Zombie as it leaves its list; unlinked, its unretired TDs
       are software's, and the ED is freed once the done queue has returned
       those the controller retired (record 0024). On a controller whose
       stop was not seen (DmaKept) nothing is taken back or freed: it may
       still reach the ED and its TDs, which the pool would give to
       another use (record 0018) */
    EdUnlink(o, q, TRUE);
    if (q->Kind == 0) {
        OS_IRQL irql = HsLock(Pipe->Dev->Hc);
        UsbSchedFree(o->Load, 1, q->Node, 1, q->Weight);
        HsUnlock(Pipe->Dev->Hc, irql);
    }
    Pipe->HcPriv = NULL;
    if (!o->Hc->DmaKept) {
        OS_IRQL irql = HsLock(Pipe->Dev->Hc);
        EdTakeBack(q, EdHeadPos(q, q->Ed[2]), q->Used);
        HsUnlock(Pipe->Dev->Hc, irql);
    }
    ZombieReap(o, FALSE);
}

static int OhciDevUpdate(USB_DEV *Dev)
{
    OED *q = (OED *)Dev->Ep0.HcPriv;

    if (q != NULL) {
        EdSetEndpoint(q, &Dev->Ep0);
    }
    return USB_OK;
}

/* Lock held. Write a TD before publishing TailP to the controller. */
static void FillTd(OED *q, int slot, ULONG Flags, ULONG Phys, ULONG Len)
{
    volatile ULONG *t = q->Td[slot];

    /* DelayInterrupt 0 on every general TD so the done queue is written
       back at the next frame even if this TD ends a transfer (record 0024). */
    t[0] = (Flags & ~TD_NOINT) | TD_CC_NOTACC;
    t[1] = Len ? Phys : 0;
    t[2] = 0;
    t[3] = Len ? Phys + Len - 1 : 0;
    q->TdStart[slot] = Phys;
    q->TdLen[slot] = Len;
}

/* Lock held. The ED runs one OUT packet per service step. Sample HeadP
 * first so a concurrent retirement can only overestimate the cost. */
static ULONG EdOutSteps(OED *q, ULONG mp)
{
    int k;
    ULONG steps = 0;

    for (k = EdHeadPos(q, *(volatile ULONG *)&q->Ed[2]); k < q->Used; k++) {
        int slot = q->Chain[k];
        ULONG len = q->TdLen[slot];

        steps += len ? (len + mp - 1) / mp : 1;
    }
    return steps;
}

/* Lock held. A bulk list that went idle needs a fresh command write. */
static void EdRefill(OHC *o, const OED *q)
{
    if (q->Kind == 2 && q->Used && !o->Asleep)
        Wr(o, OR_CMDSTATUS, CS_BLF);
}

/*
 * Lock held. Queues the TDs of a transfer from data byte X->Hc[1] on and
 * moves X->Hc[1] past what it queued: all of it, or with an OUT packet
 * budget one part of an OUT transfer. A control transfer is queued in parts
 * of one data TD, budget or none (design record 0055, section 4): its SETUP
 * in its first part, X->Hc[3] 1 once it is queued, its STATUS in its last,
 * X->Hc[3] 2 once it is queued; with one data TD a part, its rounding bit
 * never lets the controller go on from a short packet to more data.
 * A bulk or interrupt transfer's zero-length packet (UsbXferZlp) follows
 * its data in the part that ends the data when it fits there, else it is a
 * part of its own; X->Hc[3] is set once it is queued (design record 0045,
 * section 2.3).
 */
static int QueueTds(OHC *o, OED *q, USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    int n = 0;
    int k;
    int idx;
    UCHAR newDummy;
    UCHAR order[OHCI_QUEUE_TDS];
    UCHAR inChain[OHCI_QUEUE_TDS];
    volatile ULONG *td;
    volatile ULONG *ed = q->Ed;

    /* first TD is the current dummy, the rest are the other free TDs */
    if (q->Used && q->Solo)
        return USB_ERR_BUSY;
    UsbMemSet(inChain, 0, sizeof(inChain));
    for (k = 0; k < q->Used; k++)
        inChain[q->Chain[k]] = 1;
    order[0] = q->Dummy;
    idx = 1;
    for (k = 0; k < q->NTd; k++) {
        /* only a TD the done queue has returned (record 0024) */
        if (k != q->Dummy && !inChain[k] && q->Td[k][TD_OWN] == 0) {
            order[idx++] = (UCHAR)k;
        }
    }
    if (p->Type == USB_EP_CONTROL) {
        ULONG done = X->Hc[1];
        ULONG end = X->Length;
        if (idx < 4)
            return USB_ERR_BUSY;        /* SETUP, data, STATUS and dummy */
        q->DataIdx = 0xFF;
        if (X->Hc[3] == 0) {
            FillTd(q, order[n++], TD_DP_SETUP | TD_T_DATA0 | TD_NOINT, X->SetupPhys, 8);
            X->Hc[3] = 1;
        }
        /* two steps of every part kept for the SETUP and the STATUS */
        if (o->OutPackets != 0 && !X->DirIn && end - done > (o->OutPackets - 2) * (ULONG)p->MaxPacket) {
            end = done + (o->OutPackets - 2) * (ULONG)p->MaxPacket;
        }
        /* one data TD a part, of at most two pages (OHCI 1.0a, sections
           4.3.1.3.1 and 6.4.4.2), whole packets unless it ends the stage;
           the length selected above is what is rounded (design record 0055,
           section 4.2) */
        {
            ULONG mp = p->MaxPacket ? p->MaxPacket : 8;
            ULONG room = 0x2000 - ((X->Phys + done) & 0xFFF);
            if (end - done > room) {
                end = done + room;
            }
            if (end != X->Length) {
                end -= (end - done) % mp;
            }
        }
        if (end != done) {
            q->DataIdx = (UCHAR)n;
            FillTd(q, order[n++], (X->DirIn ? TD_DP_IN : TD_DP_OUT) | (done == 0 ? TD_T_DATA1 : 0) | TD_NOINT | TD_ROUNDING,
                   X->Phys + done, end - done);
        }
        X->Hc[1] = end;
        if (end == X->Length) {
            FillTd(q, order[n++], ((X->Length == 0 || !X->DirIn) ? TD_DP_IN : TD_DP_OUT) | TD_T_DATA1 |
                   (o->IrqBuilt ? 0 : TD_NOINT), 0, 0);
            X->Hc[3] = 2;
        } else if (o->IrqBuilt) {
            ((volatile ULONG *)q->Td[order[n - 1]])[0] &= ~TD_NOINT;
        }
        q->Solo = (UCHAR)(X->Hc[3] != 2);
    } else {
        ULONG start = X->Hc[1];
        ULONG done = start;
        ULONG end = X->Length;
        ULONG dp = p->DirIn ? TD_DP_IN : TD_DP_OUT;
        ULONG room, len;
        ULONG lengths[OHCI_QUEUE_TDS];
        ULONG budget = p->DirIn ? 0 : o->OutPackets;
        ULONG mp = p->MaxPacket;
        BOOLEAN zlp = (BOOLEAN)(UsbXferZlp(X) && X->Hc[3] == 0);
        BOOLEAN addZlp = FALSE;

        if (budget && (end - done + mp - 1) / mp > budget)
            end = done + budget * mp;
        do {
            room = 0x2000 - ((X->Phys + done) & 0xFFF);
            len = end - done;
            if (len > room)
                len = room - room % mp;
            if (n + 1 >= q->NTd)
                return USB_ERR_PARAM;
            lengths[n++] = len;
            done += len;
        } while (done < end);
        if (n >= idx)
            return USB_ERR_BUSY;
        if (zlp && done == X->Length && start != done && n + 1 < idx &&
            (!budget || (done - start) / mp < budget)) {
            addZlp = TRUE;
        }
        if (q->Used && (done < X->Length || (zlp && !addZlp) ||
            (budget && EdOutSteps(q, mp) +
             (done == start ? 1 : (done - start + mp - 1) / mp) + addZlp > budget))) {
            return USB_ERR_BUSY;
        }

        done = start;
        for (k = 0; k < n; k++) {
            FillTd(q, order[k], dp | TD_NOINT, X->Phys + done, lengths[k]);
            done += lengths[k];
        }
        if (addZlp)
            FillTd(q, order[n++], dp | TD_NOINT, 0, 0);
        if (addZlp || (zlp && start == X->Length))
            X->Hc[3] = 1;
        X->Hc[1] = done;
        q->Solo = (UCHAR)(done < X->Length || (zlp && !X->Hc[3]));
        td = q->Td[order[n - 1]];
        td[0] |= TD_ROUNDING;
        if (o->IrqBuilt)
            td[0] &= ~TD_NOINT;
    }
    newDummy = order[n];
    for (k = 0; k < n; k++) {
        td = q->Td[order[k]];
        td[2] = q->TdPhys[order[k + 1]];
        td[TD_OWN] = 1;
        q->Chain[q->Used + k] = order[k];
    }
    td = q->Td[newDummy];
    for (k = 0; k < 4; k++)
        td[k] = 0;
    X->Hc[4] = q->Used;
    X->Hc[5] = n;
    q->Used += (UCHAR)n;
    q->Dummy = newDummy;
    X->Hc[0] = q->TdPhys[newDummy];
    HsOrder();
    ed[1] = q->TdPhys[newDummy];
    if (q->Kind == 1) {
        Wr(o, OR_CMDSTATUS, CS_CLF);
    } else if (q->Kind == 2) {
        Wr(o, OR_CMDSTATUS, CS_BLF);
    }
    return USB_OK;
}

/* Submit context, controller lock held. */
static int OhciSubmit(USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    OED *q = (OED *)p->HcPriv;
    OHC *o = OHCP(p->Dev->Hc);

    if (q == NULL) {
        return USB_ERR_NODEV;
    }
    if (p->Type == USB_EP_ISOCH) {
        return IsoSubmit(o, X);
    }
    X->Hc[1] = 0;                       /* data bytes queued */
    X->Hc[2] = 0;                       /* data bytes moved by the parts already retired */
    X->Hc[3] = 0;                       /* control: 1 SETUP queued, 2 STATUS queued */
    {
        int r = QueueTds(o, q, X);

        if (r == USB_OK && ++q->Depth > q->Peak)
            q->Peak = q->Depth;
        return r;
    }
}

static int CcStatus(ULONG cc)
{
    switch (cc) {
    case CC_STALL:        return USB_ERR_STALL;
    case CC_DATAOVERRUN:  return USB_ERR_BABBLE;
    default:              return USB_ERR_IO;
    }
}

static void EdSkipRest(OED *q)
{
    q->Ed[2] = (q->Ed[1] & ~0xFUL) | (q->Ed[2] & ED_CARRY);
}

/*
 * Before a cancel drops the ED's TDs (EdSkipRest): the toggle the endpoint
 * is at. The controller writes the ED's toggleCarry only as it retires a
 * TD; while a TD of several packets is part-done, the toggle of its next
 * packet is in the TD's own T field, whose MSB it sets as it moves the
 * first packet (OHCI 1.0a, section 4.3.1.3.4). With the ED skipped and its
 * frame passed, the TD at HeadP, when HeadP is not TailP, is one the
 * controller has not retired: a retired TD has left the ED's queue for the
 * done queue. Its condition code tells nothing, since the controller
 * writes NoError after every good packet (sections 4.3.1.3.3 and
 * 6.4.4.5.1). When its T's MSB is set, toggleCarry takes its T's LSb; else
 * the carry is kept. A retired TD is never read: its toggle is already in
 * the carry (design record 0029). Lock held, the ED skipped and its frame
 * passed.
 */
static void EdCarryFromHead(OED *q)
{
    ULONG head = q->Ed[2] & ~0xFUL;
    int k;

    if (head == (q->Ed[1] & ~0xFUL)) {
        return;
    }
    k = EdTdAt(q, head);
    if (k >= 0 && q->Td[k][TD_OWN] != 0 && (q->Td[k][0] & 0x02000000UL)) {
        q->Ed[2] = (q->Ed[2] & ~(ULONG)ED_CARRY) | (((q->Td[k][0] >> 24) & 1) ? ED_CARRY : 0);
    }
}

/* Lock held. Use a single HeadP snapshot for this harvest. Later progress
 * is visible on the next pass, and retired TD links belong to the done queue. */
static void CheckEd(OED *q)
{
    USB_PIPE *p = q->Pipe;
    USB_XFER *X = p->Cur;
    OHC *o = OHCP(p->Dev->Hc);
    BOOLEAN control = (BOOLEAN)(p->Type == USB_EP_CONTROL);
    volatile ULONG *ed = q->Ed;
    ULONG head;
    int pos, first = 0;

    if (!q->Used)
        return;
    head = ed[2];
    pos = EdHeadPos(q, head);
    while (X != NULL) {
        USB_XFER *next = X->QNext;
        ULONG actual = X->Hc[2];
        int end, k;
        int status = USB_OK;
        BOOLEAN halted;
        BOOLEAN returned = TRUE;
        BOOLEAN controlShort = FALSE;

        if (X->HwOff) {
            X = next;
            continue;
        }
        end = (int)(X->Hc[4] + X->Hc[5]);
        /* Cancel can stop the ED while a predecessor still awaits its
           done handoff. Harvest up to HeadP without assigning the removed
           transfer's halt to the first survivor at HeadP. */
        halted = (BOOLEAN)(!q->Stopped && (head & ED_HALTED) && pos <= end);
        if (pos < end && !halted)
            break;
        for (k = first; k < pos && k < end; k++) {
            int slot = q->Chain[k];
            volatile ULONG *td = q->Td[slot];
            ULONG cc, bp;

            if (td[TD_OWN]) {
                returned = FALSE;
                break;
            }
            cc = td[0] >> 28;
            bp = td[1];
            if (!control || k - first == q->DataIdx)
                actual += bp ? bp - q->TdStart[slot] : q->TdLen[slot];
            if (cc != CC_NOERROR) {
                status = cc == CC_DATAUNDERRUN ? USB_OK : CcStatus(cc);
                break;
            }
            if (control && k - first == q->DataIdx && bp && X->DirIn)
                controlShort = TRUE;
        }
        if (!returned)
            break;
        if (controlShort)
            X->Hc[1] = X->Length;
        first = end;
        if (halted) {
            if (k == pos || k == end)
                status = USB_ERR_IO;
            EdTakeBack(q, pos, end);
            q->Stopped = (UCHAR)(status != USB_OK && end < q->Used);
            ed[2] = X->Hc[0] | (head & ED_CARRY) | (q->Stopped ? ED_HALTED : 0);
            if (!q->Stopped && end < q->Used)
                EdRefill(o, q);
        } else if (control ? X->Hc[3] != 2 : q->Solo) {
            EdRemove(q, 0, end, next);
            if (!q->Cancelling) {
                X->Hc[2] = actual;
                if (QueueTds(o, q, X) != USB_OK) {
                    q->Solo = 0;
                    q->Depth--;
                    UsbXferDone(X, USB_ERR_IO, actual);
                }
            } else {
                X->Hc[5] = 0;
            }
            return;
        }
        q->Solo = 0;
        q->Depth--;
        UsbXferDone(X, status, actual);
        X = next;
        if (halted)
            break;
    }
    EdRemove(q, 0, first, X);
    if (!q->Used && q->Stopped) {
        /* A cancelled halt can outlive its request until the last
           predecessor returns through the done queue. */
        EdSkipRest(q);
        q->Stopped = 0;
        if (!q->Cancelling)
            ed[0] &= ~ED_SKIP;
    }
}

/* the virtual address of the TD at Phys, among the controller's general
   TDs (*General TRUE) and its isochronous rings' */
static ULONG *TdVirt(OHC *o, ULONG Phys, BOOLEAN *General, UCHAR **Own)
{
    OED *q;
    OISO *iso;
    int k;
    ULONG i;

    *General = TRUE;
    *Own = NULL;
    for (k = 0; k < 4; k++) {
        for (q = (k < 3) ? o->Head[k].Next : o->Zombie; q != NULL; q = q->Next) {
            for (i = 0; i < q->NTd; i++) {
                if (q->TdPhys[i] == Phys) {
                    return q->Td[i];
                }
            }
        }
    }
    *General = FALSE;
    for (k = 0; k < 2; k++) {
        for (iso = (k == 0) ? o->IsoList : o->IsoZombie; iso != NULL; iso = iso->IsoNext) {
            for (i = 0; i < iso->Tds; i++) {
                if (OISO_PHYS(iso)[i] == Phys) {
                    *Own = &OISO_OWN(iso)[i];
                    return OISO_TD(iso)[i];
                }
            }
        }
    }
    return NULL;
}

#define DONE_MAX_PROBES 32

/* Serialized suspend work or its locked done walk. Bound the time under
   the lock even when DMA addresses cluster in the table. */
static DONE_ENTRY *DoneSlot(const DONE_INDEX *Index, ULONG Phys)
{
    ULONG mask = Index->Slots - 1;
    ULONG i = (((Phys >> 4) * 0x9E3779B9UL) >> 8) & mask;
    int probes;

    for (probes = 0; probes < DONE_MAX_PROBES; probes++) {
        DONE_ENTRY *e = &Index->Entries[i];

        if (e->Td == NULL || e->Phys == Phys) {
            return e;
        }
        i = (i + 1) & mask;
    }
    return NULL;
}

/* Serialized suspend work. Sleep admission is closed, the poll skips
   the sleeping controller, and the disabled lists cannot acquire TDs.
   Count the owned descriptors first, then index the same set.
   Return zero if an insertion exhausts the probe limit. */
static ULONG DoneIndexOwned(OHC *o, const DONE_INDEX *Index)
{
    OED *q;
    OISO *iso;
    ULONG count = 0, i;
    int k;

    for (k = 0; k < 4; k++) {
        for (q = (k < 3) ? o->Head[k].Next : o->Zombie; q != NULL; q = q->Next) {
            for (i = 0; i < q->NTd; i++) {
                if (q->Td[i] != NULL && q->Td[i][TD_OWN]) {
                    if (Index != NULL) {
                        DONE_ENTRY *e = DoneSlot(Index, q->TdPhys[i]);
                        if (e == NULL) {
                            return 0;
                        }
                        e->Phys = q->TdPhys[i];
                        e->Td = q->Td[i];
                    }
                    count++;
                }
            }
        }
    }
    for (k = 0; k < 2; k++) {
        for (iso = (k == 0) ? o->IsoList : o->IsoZombie; iso != NULL; iso = iso->IsoNext) {
            for (i = 0; i < iso->Tds; i++) {
                if (OISO_OWN(iso)[i]) {
                    if (Index != NULL) {
                        DONE_ENTRY *e = DoneSlot(Index, OISO_PHYS(iso)[i]);
                        if (e == NULL) {
                            return 0;
                        }
                        e->Phys = OISO_PHYS(iso)[i];
                        e->Td = OISO_TD(iso)[i];
                        e->IsoOwn = &OISO_OWN(iso)[i];
                    }
                    count++;
                }
            }
        }
    }
    return count;
}

/*
 * The done queue (OHCI 1.0a, section 4.4.2.3): with WritebackDoneHead set,
 * HccaDoneHead is followed through each TD's NextTD and ownership is
 * cleared for general and isochronous TDs. Clearing an ITD's Own lets its
 * ring slot be reused (record 0024, section 6). Clearing HccaDoneHead and
 * acknowledging WritebackDoneHead lets the controller write its next
 * queue. With interrupts on, the walk also reenables the masked interrupt.
 * An unknown address stops the walk without acknowledging it, since the
 * next link cannot be read. The ordinary walk retries from that address
 * and drops the rest of the queue after DONE_WAIT_WALKS walks, logging once
 * (record 0024, question 4). The strict suspend drain (Index given) fails
 * immediately on an unknown or already returned TD. Lock held.
 */
#define DONE_WAIT_WALKS 16

/* Interrupt context inside HsIrqSync, controller lock held. */
static RDCU_U32 DoneRearm(void *Ctx)
{
    OHC *o = (OHC *)Ctx;

    if (o->WdhMasked) {
        o->WdhMasked = FALSE;
        Wr(o, OR_INTENABLE, INT_WDH);
    }
    return 0;
}

/* Deferred or worker context, controller lock held. Strict walks may never
   discard unknown ownership. */
static BOOLEAN DoneWalk(OHC *o, const DONE_INDEX *Index)
{
    ULONG p;
    ULONG remaining;
    OED *q;
    OISO *iso;
    int k;

    if (o->Hc->Removed || !(Rd(o, OR_INTSTATUS) & INT_WDH)) {
        return FALSE;
    }
    p = ((volatile ULONG *)o->Hcca)[33] & ~0xFUL;
    remaining = 4096;
    if (p != 0 && o->IsoQueueMs != 0 &&
        (o->IsoList != NULL || o->IsoZombie != NULL)) {
        remaining = 0;
        /* The controller can hand back every owned descriptor at once.
           The live and zombie rings bound the distinct links it can name. */
        for (k = 0; k < 4; k++) {
            for (q = k < 3 ? o->Head[k].Next : o->Zombie; q != NULL; q = q->Next) {
                remaining += q->NTd;
            }
        }
        for (k = 0; k < 2; k++) {
            for (iso = k == 0 ? o->IsoList : o->IsoZombie; iso != NULL; iso = iso->IsoNext) {
                remaining += iso->Tds;
            }
        }
    }
    while (p != 0 && remaining != 0) {
        BOOLEAN general;
        UCHAR *own = NULL;
        ULONG *t = NULL;

        if (Index == NULL) {
            t = TdVirt(o, p, &general, &own);
        } else {
            if (Index->Slots != 0) {
                const DONE_ENTRY *e = DoneSlot(Index, p);
                if (e != NULL) {
                    t = e->Td;
                    own = e->IsoOwn;
                }
            }
            general = (BOOLEAN)(own == NULL);
        }
        remaining--;
        if (t == NULL) {
            if (Index != NULL || ++o->DoneWait < DONE_WAIT_WALKS) {
                o->Hcca[33] = p;
                return FALSE;
            }
            if (!o->DoneBad) {
                o->DoneBad = 1;
                UsbLog(LOG_ERR, "ohci: the done queue names %08x, no descriptor of ours\n", p);
            }
            break;
        }
        /* Lists are disabled in the strict drain. Ownership cannot
           be reacquired between links or handoffs. */
        if (Index != NULL && (general ? t[TD_OWN] == 0 : *own == 0)) {
            o->Hcca[33] = p;
            return FALSE;
        }
        p = t[2] & ~0xFUL;
        if (general) {
            t[TD_OWN] = 0;
        } else {
            *own = 0;
        }
    }
    if (Index != NULL && p != 0) {
        o->Hcca[33] = p;
        return FALSE;
    }
    o->DoneWait = 0;
    o->Hcca[33] = 0;
    Wr(o, OR_INTSTATUS, INT_WDH);
    /* the poll's note belongs to the queue just acknowledged, whoever
       walked it, so that a later queue is aged from its own first sight
       (design record 0052, section 7.2) */
    o->WdhSeen = 0;
    /* An OFF attempt can leave the ISR eligible while delivery is owed. */
    if (o->Hc->Irq.Live) {
        HsIrqSync(o->Hc, DoneRearm, o);
    }
    return TRUE;
}

/*
 * A fatal controller error, UnrecoverableError (OHCI 1.0a, section 6.5.5:
 * "a system error not related to USB"). Logged once, MasterInterruptEnable
 * disabled, the functional state set to USBRESET (section 7.1.2), which
 * stops list processing, and read back within 2 ms, counted in stalls since
 * the lock is held, or its memory kept (DmaKept); marked failed, and every
 * transfer on its lists ended with USB_ERR_IO (OHCI takes no client pages).
 * Its ports then read empty, so the worker removes every device behind it.
 * No recovery (record 0018). Why NULL for that error; else the cause the
 * poll found, a frame counter that stopped (design record 0074, section
 * 4). Deferred context, lock held (the poll).
 */
static void OhciFailPipe(USB_PIPE *p)
{
    while (p->Cur != NULL) {
        UsbXferDone(p->Cur, USB_ERR_IO, 0);
    }
}

static void OhciFail(OHC *o, const char *Why)
{
    USB_HC *hc = o->Hc;
    BOOLEAN halted = FALSE;
    ULONG i;
    OED *q;
    OISO *iso;
    int k;

    o->CoreHalt = 1;                /* the core's mark, under the lock (design record 0056, section 5.7) */
    UsbLog(LOG_ERR, "ohci: %s; controller failed\n", Why != NULL ? Why : "unrecoverable error");
    Wr(o, OR_INTDISABLE, INT_MIE);
    Wr(o, OR_CONTROL, CTL_HCFS_RESET);
    for (i = 0; i <= 20; i++) {
        ULONG c = Rd(o, OR_CONTROL);
        if (c == 0xFFFFFFFF) {
            break;
        }
        if ((c & CTL_HCFS_MASK) == CTL_HCFS_RESET) {
            halted = TRUE;
            break;
        }
        OsStallUs(100);
    }
    if (!halted) {
        hc->DmaKept = 1;
        UsbLog(LOG_ERR, "ohci: did not stop after the error; its memory kept\n");
    }
    hc->Failed = 1;
    for (k = 0; k < 3; k++) {
        for (q = o->Head[k].Next; q != NULL; q = q->Next) {
            OhciFailPipe(q->Pipe);
        }
    }
    for (iso = o->IsoList; iso != NULL; iso = iso->IsoNext) {
        OhciFailPipe(iso->Pipe);
    }
}

/*
 * In the poll only, with the controller live: whether the poll leaves the
 * done queue to the handler (design record 0052, section 7.2). A
 * WritebackDoneHead set and still enabled has not been taken by a handler,
 * which masks it (record 0024); the poll leaves it on first sight and
 * notes the time, and walks it only once OsTimeMs has advanced 36 or more
 * since: 20 ms plus one step of the coarsest clock the seam allows (16 ms),
 * more than 20 ms real, longer than a working line leaves it. Such a walk
 * is counted (PollTook), the evidence USB_IRQ_PENDING reports. A bit masked
 * or clear is walked, or passed, as before. Lock held.
 */
#define WDH_AGE_MS      36

static BOOLEAN DoneHeld(OHC *o)
{
    if (!o->Hc->Irq.Live || o->Hc->Removed) {
        return FALSE;
    }
    if (!(Rd(o, OR_INTSTATUS) & INT_WDH) || !(Rd(o, OR_INTENABLE) & INT_WDH)) {
        return FALSE;
    }
    if (!o->WdhSeen) {
        o->WdhSeen = 1;
        o->WdhSince = OsTimeMs();
        return TRUE;
    }
    if (OsTimeMs() - o->WdhSince < WDH_AGE_MS) {
        return TRUE;
    }
    o->PollTook++;
    return FALSE;
}

/* The frame counter's watch (design record 0074, section 4): FrameNumber
   counts each frame while the functional state is UsbOperational (OHCI
   1.0a, sections 6.2 and 7.3.3); in that state its reading unchanged over
   250 ms that the passes saw, and over the stalls of three of them (design
   record 0125), is a controller that stopped without saying so, which no
   status bit reports. TRUE then, logged; the poll fails the controller.
   Gone: a read of all ones in those stalls. Deferred context, lock held (the poll). */
static BOOLEAN OhciFrameStopped(OHC *o, BOOLEAN *Gone)
{
    ULONG ctl = Rd(o, OR_CONTROL);
    ULONG fr = Rd(o, OR_FMNUMBER);
    ULONG again;
    BOOLEAN counts;
    BOOLEAN moved = FALSE;
    int i;

    counts = (BOOLEAN)(ctl != 0xFFFFFFFF && fr != 0xFFFFFFFF && (ctl & CTL_HCFS_MASK) == CTL_HCFS_OPER);
    if (!UsbFrameWatch(&o->Hc->FrameWatch, counts, fr & 0xFFFF, OsTimeMs())) {
        return FALSE;
    }
    for (i = 0; i < USB_FRAME_STALLS && !moved; i++) {
        OsStallUs(100);
        again = Rd(o, OR_FMNUMBER);
        if (again == 0xFFFFFFFF) {
            /* gone: this pass does nothing more, the next one reads it in
               the status */
            *Gone = TRUE;
            o->Hc->FrameWatch.Synced = 0;
            return FALSE;
        }
        moved = (BOOLEAN)((again & 0xFFFF) != (fr & 0xFFFF));
    }
    if (!UsbFrameProved(&o->Hc->FrameWatch, moved)) {
        return FALSE;
    }
    UsbLog(LOG_ERR, "ohci: frame counter stopped at %04x for %u ms (control %08x)\n", fr & 0xFFFF,
           (unsigned)o->Hc->FrameWatch.Seen, ctl);
    return TRUE;
}

/* Interrupt context inside HsIrqSync, controller lock already held.
   Even with Live clear, residual MIE and UE can let the ISR claim UE. */
static RDCU_U32 OhciPollFatal(void *Ctx)
{
    OHC *o = (OHC *)Ctx;
    ULONG sts = Rd(o, OR_INTSTATUS);

    if (sts == 0xFFFFFFFF || !(sts & INT_UE)) {
        return 0;
    }
    Wr(o, OR_INTSTATUS, INT_UE);
    return INT_UE;
}

/* Deferred context, controller lock held, poll and staging locks absent. */
static void OhciPoll(USB_HC *Hc)
{
    BOOLEAN gone = FALSE;
    OHC *o = OHCP(Hc);
    int k;
    OED *q;
    ULONG sts;
    RDCU_U32 fatal = 0;

    if (o == NULL || Hc->Removed || Hc->Failed || Hc->Sleeping) {
        return;
    }
    /* Deferred context, controller lock held. All-ones HcInterruptStatus
       is the conventional sign of a controller that no longer answers
       (removed, powered off, or its
       decoding disabled): its bit 31 is reserved (OHCI 1.0a, section
       7.1.4). The controller is marked removed, as a removal marks it, and
       left alone, instead of taking the read for an unrecoverable error at
       every poll; from then on its ports read empty, so the worker removes
       every device behind it. It is marked kept in the same hold of the
       lock: its halt cannot be read, and the pipe closes of those removals,
       or of a stop already past its own mark, give memory back to the
       pool only while DmaKept is clear (design record 0041,
       question 202) */
    sts = Rd(o, OR_INTSTATUS);
    if (sts == 0xFFFFFFFF) {
        Hc->Removed = 1;
        Hc->DmaKept = 1;
        UsbLog(LOG_ERR, "ohci: controller gone (status ffffffff)\n");
        return;
    }
    if (!Hc->Irq.Live && (sts & INT_UE)) {
        fatal = HsIrqSync(Hc, OhciPollFatal, o);
    }
    if (RdcuSvcAtomicXchg(&o->FatalWord, 0) != 0 || fatal != 0) {
        OhciFail(o, NULL);
        return;
    }
    if (OhciFrameStopped(o, &gone)) {
        OhciFail(o, "frame counter stopped");
        return;
    }
    if (gone) {
        return;
    }
    if (!DoneHeld(o)) {
        (void)DoneWalk(o, NULL);
    }
    for (k = 0; k < 3; k++) {
        for (q = o->Head[k].Next; q != NULL; q = q->Next) {
            CheckEd(q);
        }
    }
    IsoPoll(o, FALSE);
}

/* Interrupt context, no lock taken. */
static BOOLEAN OhciInterrupt(USB_HC *Hc)
{
    OHC *o = OHCP(Hc);
    ULONG sts;
    ULONG en;

    if (o == NULL || Hc->Removed || Hc->Retired || !o->IrqCauses) {
        return FALSE;
    }
    sts = Rd(o, OR_INTSTATUS);
    if (sts == 0xFFFFFFFF) {
        return FALSE;
    }
    en = Rd(o, OR_INTENABLE);
    sts &= en & o->IrqCauses;
    if (en == 0xFFFFFFFF || !(en & INT_MIE) || sts == 0) {
        return FALSE;
    }
    /* the done queue is the poll's to walk: WritebackDoneHead masked, not
       acknowledged, so that the controller does not write the next queue
       over this one (record 0024) */
    if (sts & INT_WDH) {
        Wr(o, OR_INTDISABLE, INT_WDH);
        o->WdhMasked = TRUE;
    }
    Wr(o, OR_INTSTATUS, sts & ~INT_WDH);
    if (sts & INT_UE) {
        (void)RdcuSvcAtomicXchg(&o->FatalWord, 1);  /* for the poll (design record 0056, section 5.4) */
    }
    return TRUE;
}

/* Serialized work, no lock held on entry. */
static void OhciCancelQueue(USB_PIPE *Pipe, BOOLEAN Marked)
{
    OHC *o = OHCP(Pipe->Dev->Hc);
    OED *q = (OED *)Pipe->HcPriv;
    OS_IRQL irql;

    if (q == NULL) {
        return;
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        IsoCancel((OISO *)q);
        return;
    }
    /* a poll during the wait below must not queue a next part */
    irql = HsLock(Pipe->Dev->Hc);
    q->Cancelling = 1;
    q->Ed[0] |= ED_SKIP;
    /* Suspend already disabled the lists, crossed a frame boundary
       and drained every handoff. Only the ED's own queue remains. */
    if (!o->Asleep) {
        HsUnlock(Pipe->Dev->Hc, irql);
        HsSleepWhole(Pipe->Dev->Hc, 2);
        irql = HsLock(Pipe->Dev->Hc);
    }
    CheckEd(q);
    if (Marked) {
        USB_XFER *x;
        USB_XFER *prev = NULL;

        for (x = Pipe->Cur; x != NULL; x = x->QNext) {
            int first, end, head;

            if (x->HwOff)
                continue;
            if (!x->Marked) {
                prev = x;
                continue;
            }
            first = (int)x->Hc[4];
            end = first + (int)x->Hc[5];
            head = EdHeadPos(q, q->Ed[2]);
            if (first <= head && head < end) {
                EdCarryFromHead(q);
                q->Ed[2] = x->Hc[0] | (q->Ed[2] & (ED_CARRY | ED_HALTED));
            } else if (head < first) {
                q->Td[q->Chain[first - 1]][2] = x->Hc[0];
            }
            /* A halt at a shared boundary still belongs to the preceding
               transfer when that transfer stays in the queue. */
            if ((q->Ed[2] & ED_HALTED) && head <= end &&
                (head > first || (head == first && prev == NULL)))
                q->Stopped = 1;
            if (prev != NULL)
                prev->Hc[0] = x->Hc[0];
            EdTakeBack(q, head < first ? first : head, end);
            x->HwOff = 1;
            if (q->Depth)
                q->Depth--;
            q->Solo = 0;
            EdRemove(q, first, end, x->QNext);
        }
    } else {
        EdCarryFromHead(q);
        EdTakeBack(q, EdHeadPos(q, q->Ed[2]), q->Used);
        q->Used = 0;
        q->Depth = 0;
        q->Solo = 0;
    }
    if (!q->Used) {
        EdSkipRest(q);
        q->Stopped = 0;
    }
    HsUnlock(Pipe->Dev->Hc, irql);
    EdWaitBack(o, q);
    irql = HsLock(Pipe->Dev->Hc);
    if (!q->Stopped) {
        q->Ed[0] &= ~ED_SKIP;
        EdRefill(o, q);
    }
    q->Cancelling = 0;
    HsUnlock(Pipe->Dev->Hc, irql);
    ZombieReap(o, FALSE);
}

/* Serialized work, no lock held on entry. */
static void OhciCancel(USB_PIPE *Pipe)
{
    OhciCancelQueue(Pipe, FALSE);
}

/* Serialized work, no lock held on entry. */
static void OhciCancelMarked(USB_PIPE *Pipe)
{
    OhciCancelQueue(Pipe, TRUE);
}

static int OhciPipeReset(USB_PIPE *Pipe)
{
    OHC *o = OHCP(Pipe->Dev->Hc);
    OED *q = (OED *)Pipe->HcPriv;
    OS_IRQL irql;

    if (q == NULL) {
        return USB_ERR_NODEV;
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        IsoCancel((OISO *)q);
        return USB_OK;
    }
    q->Ed[0] |= ED_SKIP;
    HsSleepWhole(Pipe->Dev->Hc, 2);
    irql = HsLock(Pipe->Dev->Hc);
    EdTakeBack(q, EdHeadPos(q, q->Ed[2]), q->Used);
    q->Ed[2] = q->Ed[1] & ~0xFUL;
    q->Used = 0;
    q->Depth = 0;
    q->Solo = 0;
    q->Stopped = 0;
    q->Ed[0] &= ~ED_SKIP;
    HsUnlock(Pipe->Dev->Hc, irql);
    EdWaitBack(o, q);
    Pipe->Toggle = 0;
    return USB_OK;
}

static int OhciDevInit(USB_DEV *Dev)
{
    (void)Dev;
    return USB_OK;
}

static void OhciDevFree(USB_DEV *Dev)
{
    (void)Dev;
}

/* Called only after every device/pipe is detached. Verify that DMA is
 * halted before returning private allocations. Work context, no lock held. */
static int OhciRelease(USB_HC *Hc)
{
    OHC *o = OHCP(Hc);
    int i;
    ULONG ctl;
    if (o == NULL) return USB_OK;
    /* removed, reading all ones, or its halt not seen: the controller may
       still master this memory, which is kept for the rest of the run,
       nothing freed, as the EHCI and interim xHCI cores keep theirs
       (records 0012 and 0044) */
    if (Hc->Removed || Hc->DmaKept) {
        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);
    }
    if (Hc->Running) return UsbCtlKeepRelease(Hc, USB_ERR_IO);
    ctl = Rd(o, OR_CONTROL);
    if (ctl == 0xFFFFFFFF) {
        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);
    }
    if ((ctl & CTL_HCFS_MASK) != CTL_HCFS_RESET) return UsbCtlKeepRelease(Hc, USB_ERR_IO);
    if (o->IsoList != NULL) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);
    for (i = 0; i < 4; i++) if (o->Head[i].Next != NULL) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);
    ZombieReap(o, TRUE);    /* halted and reset: no TD is the controller's (record 0024) */
    for (i = 1; i <= OHCI_HEAD_EDS; i++) HsDmaFree(Hc, o->Head[i].Ed, OHCI_ED_SIZE);
    for (i = 0; i < USB_SCHED_NODES; i++) HsDmaFree(Hc, o->Tree[i], OHCI_ED_SIZE);
    HsDmaFree(Hc, o->Hcca, OHCI_HCCA_SIZE);
    /* the state stays, made at the create (design record 0056, section
       5.6): the start ended, its blocks back in the pool, whose pages the
       shared layer gives back */
    {
        OS_IRQL irql = HsLock(Hc);
        o->Started = 0;
        HsUnlock(Hc, irql);
    }
    return USB_OK;
}

/*
 * The halt at the host's request (UsbHaltController; record 0018, section
 * 7): the functional state written USBRESET, which stops list processing (OHCI 1.0a, section 7.1.2), and the halt waited for in 500 stalls of 100 us, counted, not
 * timed. No memory is touched: the worker may be inside any call on this
 * controller. The lock is taken once, briefly, to set HaltMark, so that a
 * list unlink's read-modify-write of HcControl, made under the lock, either
 * ends before it (and the state it wrote is reset by the loop) or sees the
 * mark and writes nothing: no write undoes the stop after it is reported.
 * Each pass that reads another state writes USBRESET again, and the halt is
 * taken only with USBRESET read. USB_OK when seen; else DmaKept set,
 * USB_ERR_DMAKEPT. Any thread that may stall, no lock held.
 */
static int OhciHalt(USB_HC *Hc)
{
    OHC *o = OHCP(Hc);
    ULONG i;

    if (o == NULL) {
        return USB_OK;
    }
    /* no lock (design record 0056, section 5.7): the mark first, by an
       exchange; then the turns already begun drained, in stalls of 10 us,
       at most 100, a turn not ended by then leaving the halt not proven */
    if (!UsbCtlHaltEnter(Hc)) {
        /* The power stop can already have proved the halt. */
        if (!Hc->Running && !Hc->DmaKept) {
            return USB_OK;
        }
        Hc->DmaKept = 1;
        return USB_ERR_DMAKEPT;
    }
    (void)RdcuSvcAtomicXchg(&o->HostHalt, 1);
    for (i = 0; o->CtlWriters != 0; i++) {
        if (i >= 100) {
            Hc->DmaKept = 1;
            UsbCtlHaltLeave(Hc);
            UsbLog(LOG_ERR, "ohci: a write of HcControl did not end at the halt; its memory kept\n");
            return USB_ERR_DMAKEPT;
        }
        OsStallUs(10);
    }
    if (!Hc->Removed && !o->Asleep) {
        for (i = 0; i <= 500 && !o->Asleep; i++) {
            ULONG ctl = Rd(o, OR_CONTROL);
            if (ctl == 0xFFFFFFFF) {
                break;
            }
            if ((ctl & CTL_HCFS_MASK) == CTL_HCFS_RESET) {
                UsbCtlHaltLeave(Hc);
                return USB_OK;
            }
            /* the bound's last read: no write and no stall after it, 500
               stalls in all (design record 0056, section 5.7) */
            if (i == 500) {
                break;
            }
            Wr(o, OR_CONTROL, CTL_HCFS_RESET);
            OsStallUs(100);
        }
    }
    Hc->DmaKept = 1;
    UsbCtlHaltLeave(Hc);
    UsbLog(LOG_ERR, "ohci: did not halt at the host's request; its memory kept\n");
    return USB_ERR_DMAKEPT;
}


/*
 * The controller offered back to its firmware by the SMM driver's re-entry
 * (UsbBiosReturn; OpenHCI 1.0a, section 5.1.1.3.6; design record 0043,
 * section 5.2). Step 0: InterruptRouting read set is the firmware's own
 * (an earlier request answered late): taken, with only the granted
 * Command bit eligible for restore. Otherwise,
 * the first time (Offered clear): HcControl 0 (USBRESET, every list
 * disabled, InterruptRouting clear), held for 50 ms, the reset the USB
 * asks of a root port (OpenHCI 1.0a, section 5.1.2.1; USB 2.0, section
 * 7.1.7.5, TDRSTR), so that every device is deconfigured before the
 * request (section 5.1.1.3.6) whatever the stop left; every interrupt
 * masked and every
 * status cleared, the Command register put back with memory decoding kept
 * for the reads below, then OwnershipChange and MasterInterruptEnable
 * enabled, so that only the SMI can be raised (sections 6.5.8, 7.1.4 and
 * 7.1.5). Then OwnershipChangeRequest, the write that offers it, and from
 * there on nothing is written in this call: HcControl is read until
 * InterruptRouting reads set, within 100 ms. Not set: the request stays
 * issued and the controller as it was left; a later call (Offered set)
 * retries the granted Command bit and writes OwnershipChangeRequest again,
 * since the firmware may answer at any moment and own the controller in
 * whatever state it set up. No
 * schedule and no HceControl is written: the legacy emulation registers
 * are the firmware's to set up at its re-entry. With nothing owed nothing
 * is written; a read of all ones, at step 0, of the Command register or
 * in the poll after the request, refuses, nothing written from there on and the controller still owed
 * (question 362). Called
 * with the controller stopped and released, its window still mapped; work
 * context, no lock held; the poll counted in 1,000 stalls of 100 us, never
 * a sleep (question 365).
 */
static int OhciBiosReturn(USB_HC *Hc)
{
    UCHAR *r = Hc->Mmio;
    ULONG ctl;
    ULONG i;
    int rc;

    if (!Hc->Bios.Owed) {
        Hc->Bios.Outcome = USB_BIOS_NOT_ACQUIRED;
        return USB_ERR_NODEV;
    }
    ctl = MmioRd32(r + OR_CONTROL);
    if (ctl == 0xFFFFFFFF) {
        goto gone;
    }
    if (Hc->IrqCommand.Owned && ((ctl & CTL_IR) || Hc->Bios.Offered)) {
        /* Firmware can be active already. Use the existing source proof. */
        rc = UsbIrqBiosCommand(Hc, 0, FALSE, FALSE);
        if (rc != USB_OK) {
            goto command_failed;
        }
    }
    if (!(ctl & CTL_IR)) {
        if (!Hc->Bios.Offered) {
            MmioWr32(r + OR_CONTROL, 0);
            for (i = 0; i < 500; i++) {
                OsStallUs(100);
            }
            MmioWr32(r + OR_INTDISABLE, 0xC000007F);
            MmioWr32(r + OR_INTSTATUS, 0x4000007F);
            /* A previous mask refusal needs fresh proof before the
               firmware offer opens the line or enables OwnershipChange. */
            rc = UsbIrqBiosCommand(Hc, 0x0002, TRUE,
                                  (BOOLEAN)(Hc->IrqCommand.Owned && Hc->Irq.Armed &&
                                  !(MmioRd32(r + OR_INTENABLE) & (INT_MIE | INT_CAUSES))));
            if (rc != USB_OK) {
                goto command_failed;
            }
            MmioWr32(r + OR_INTENABLE, INT_OC);
            MmioWr32(r + OR_INTENABLE, INT_MIE);
        }
        MmioWr32(r + OR_CMDSTATUS, CS_OCR);
        Hc->Bios.Offered = 1;
        for (i = 0; !((ctl = MmioRd32(r + OR_CONTROL)) & CTL_IR) || ctl == 0xFFFFFFFF; i++) {
            if (ctl == 0xFFFFFFFF) {
                goto gone;
            }
            if (i >= 1000) {
                Hc->Bios.Outcome = USB_BIOS_NO_ANSWER;
                return USB_ERR_TIMEOUT;
            }
            OsStallUs(100);
        }
    }
    Hc->Bios.Owed = 0;
    Hc->Bios.Offered = 0;
    Hc->Bios.Returned = 1;
    Hc->Bios.Outcome = USB_BIOS_TAKEN;
    return USB_OK;
command_failed:
    if (rc != USB_ERR_NODEV) {
        Hc->Bios.Outcome = USB_BIOS_REFUSED;
        UsbLog(LOG_ERR, "ohci: PCI Command restore failed at the hand-back\n");
        return rc;
    }
gone:
    Hc->Bios.Outcome = USB_BIOS_REFUSED;
    UsbLog(LOG_ERR, "ohci: reads all ones at the hand-back; nothing more written\n");
    return USB_ERR_NODEV;
}

/*
 * The interrupt switch, one step at a time (design record 0052, sections
 * 4.1 and 5; record 0049, section 5.2). USB_IRQ_ON, USB_IRQ_OFF and
 * USB_IRQ_PENDING inside HsIrqSync with the lock held, register
 * access alone. The common PCI step handles Command. HcInterruptEnable and
 * HcInterruptDisable as OpenHCI 1.0a, section 7.1.5, defines them.
 */
static int OhciIrqStep(USB_HC *Hc, int Step)
{
    OHC *o = (OHC *)Hc->Priv;
    ULONG sts;
    ULONG en;
    int r;

    if (o == NULL) {
        return USB_ERR_NODEV;
    }
    if (Step == USB_IRQ_PCI_OFF || Step == USB_IRQ_PCI_OFF_MASKED ||
        Step == USB_IRQ_RESUME_PCI_OFF) {
        return USB_OK;
    }
    if (!o->Started) {
        return (Step == USB_IRQ_OFF || Step == USB_IRQ_SLEEP_OFF) ? USB_OK : USB_ERR_NODEV;
    }
    switch (Step) {
    case USB_IRQ_PCI_ON:
        return o->IrqBuilt ? USB_OK : USB_ERR_PARAM;
    case USB_IRQ_ON:
        if (Rd(o, OR_INTSTATUS) == 0xFFFFFFFF) {
            return USB_ERR_NODEV;
        }
        /* the start's own value before this record; a WritebackDoneHead
           already set raises the line at once, the handler masks it and
           the poll walks the queue: nothing of it is acknowledged here */
        o->WdhSeen = 0;
        o->WdhMasked = FALSE;
        Wr(o, OR_INTENABLE, o->SleepIrqSaved ? o->SleepIrq : INT_MIE | INT_WDH | INT_UE);
        o->SleepIrqSaved = FALSE;
        o->IrqCauses = 0x7F;
        return USB_OK;
    case USB_IRQ_RESUME_OFF:
    case USB_IRQ_SLEEP_OFF:
    case USB_IRQ_OFF:
        if (Hc->IrqCommand.StartedLine &&
            (Step == USB_IRQ_RESUME_OFF || (Step == USB_IRQ_OFF && Hc->IrqWindowClosed))) {
            /* A reopened ISR window needs live enable checks until a mask is proved. */
            o->IrqCauses = INT_CAUSES;
        }
        if (Rd(o, OR_INTSTATUS) == 0xFFFFFFFF) {
            return USB_ERR_NODEV;
        }
        if (Step == USB_IRQ_SLEEP_OFF && Hc->Irq.Live) {
            en = Rd(o, OR_INTENABLE);
            if (en == 0xFFFFFFFFUL) {
                return USB_ERR_IO;
            }
            o->SleepIrq = en & (INT_MIE | INT_CAUSES);
            if (o->WdhMasked) {
                o->SleepIrq |= INT_WDH;
            }
            o->SleepIrqSaved = TRUE;
        }
        /* MasterInterruptEnable and every cause's enable: a done queue
           pending is left for the poll's DoneWalk, which walks it before it
           acknowledges WritebackDoneHead */
        Wr(o, OR_INTDISABLE, INT_MIE | INT_CAUSES);
        en = Rd(o, OR_INTENABLE);
        if (en == 0xFFFFFFFF) {
            return USB_ERR_IO;
        }
        /* A posted mask is owed until the enables read back clear. */
        o->IrqCauses = (en & INT_MIE) ? en & INT_CAUSES : 0;
        return (en & (INT_MIE | INT_CAUSES)) ? USB_ERR_IO : USB_OK;
    case USB_IRQ_PENDING:
        /* an enabled cause set, MasterInterruptEnable set (a
           WritebackDoneHead the handler masked for the poll is not
           pending), or a done queue the poll took itself since the last
           report; nothing acknowledged */
        sts = Rd(o, OR_INTSTATUS);
        if (sts == 0xFFFFFFFF) {
            return 0;
        }
        en = Rd(o, OR_INTENABLE);
        r = (en != 0xFFFFFFFF && (en & INT_MIE) && (sts & en & o->IrqCauses)) ? 1 : 0;
        if (o->PollTook != o->PollSeen) {
            o->PollSeen = o->PollTook;
            r = 1;
        }
        return r;
    default:
        return USB_ERR_PARAM;
    }
}

/*
 * Retirement's part of the core (usbnt.h, HCD_OPS.Retire; design record
 * 0056, section 5.5), called by the stop after the halt or the fence.
 * Proven: every ED's TDs taken back, none of them the controller's now, so
 * that the transfers the shared layer then ends leave nothing behind; no
 * wait and no register access. Not proven: each pipe's ED, or isochronous
 * ring, kept where it is, the controller possibly still reading it, and
 * no longer named by its pipe, so that the detach frees nothing of it
 * (the state, and so its lists, kept for the run). Work context, no lock
 * held on entry.
 */
static void OhciRetire(USB_HC *Hc, BOOLEAN Proven)
{
    OHC *o = OHCP(Hc);
    OS_IRQL irql;
    OED *q;
    OISO *iso;
    int k;

    if (o == NULL) {
        return;
    }
    irql = HsLock(Hc);
    for (k = 0; k < 3; k++) {
        for (q = o->Head[k].Next; q != NULL; q = q->Next) {
            if (Proven) {
                EdTakeBack(q, EdHeadPos(q, q->Ed[2]), q->Used);
                q->Used = 0;
                q->Depth = 0;
                q->Solo = 0;
                q->Stopped = 0;
            } else if (q->Pipe != NULL) {
                q->Pipe->HcPriv = NULL;
            }
        }
    }
    if (!Proven) {
        for (iso = o->IsoList; iso != NULL; iso = iso->IsoNext) {
            if (iso->Pipe != NULL) {
                iso->Pipe->HcPriv = NULL;
            }
        }
    }
    HsUnlock(Hc, irql);
}

const HCD_OPS OhciOps = {
    "OHCI",
    OhciStart,
    OhciStop,
    OhciPortStatus,
    OhciPortClearChange,
    OhciPortReset,
    OhciPortDisable,
    OhciDevInit,
    NULL,
    OhciDevUpdate,
    OhciDevFree,
    OhciPipeOpen,
    OhciPipeClose,
    OhciSubmit,
    OhciCancel,
    OhciPipeReset,
    OhciPoll,
    OhciInterrupt,
    NULL,
    OhciRelease,
    OhciHalt,
    NULL,
    NULL,
    NULL,
    OhciBiosReturn,
    OhciIrqStep
    ,
    OhciRetire
    ,
    OhciFrameRead,
    OhciCancelMarked
};

/* ------------------------------------------------------------------ */
/* The core's table on the host contract (design record 0056, step 5c;   */
/* record 0057, section 4): each member the front calls for its entry   */
/* (rdcuhost.h states each one's form, context and answers), over the   */
/* shared layer's part (src/common/rdcuctl.c)                           */
/* ------------------------------------------------------------------ */

/* The RDCU_CTL the core gives out is the address of USB_HC's head, its
   first member */
#define CTL_HC(ctl)     ((USB_HC *)(void *)(ctl))

/* The state made once (section 5.6): the shared layer's, then OHC */
static RDCU_STATUS OhciCtlCreate(RDCU_HOST *host, const RDCU_PCI_ID *id, RDCU_CTL **ctl)
{
    USB_HC *hc;
    OHC *o;

    if (UsbCtlNew(host, id, &RdcuCoreOhci, &OhciOps, HC_OHCI, &hc) != USB_OK) {
        return RDCU_E_NOMEM;
    }
    o = (OHC *)OsAlloc(sizeof(OHC));
    if (o == NULL) {
        UsbCtlFree(hc);
        return RDCU_E_NOMEM;
    }
    UsbMemSet(o, 0, sizeof(OHC));
    o->Hc = hc;
    hc->Priv = o;
    hc->QueueOk = 1;
    *ctl = (RDCU_CTL *)(void *)&hc->Head;
    return RDCU_OK;
}

#define OHCI_DMA_PAGES(bytes) (((bytes) + USB_PAGE_SIZE - 1) / USB_PAGE_SIZE)
#define OHCI_PIPE_DMA_PAGES(tds) OHCI_DMA_PAGES(OHCI_ED_SIZE + (tds) * TD_SIZE)
#define OHCI_CONFIG_PAGES   OHCI_DMA_PAGES(OHCI_MAX_XFER)
#define OHCI_CONFIG_SLACK   (OHCI_CONFIG_PAGES - 1)

/* Work context, serialized with start and stop. Schedule blocks share a
   pool page by size class. The shared device layer can also take a page
   for control traffic and one aligned run for a long configuration read. */
static RDCU_STATUS OhciCtlDmaNeed(RDCU_CTL *ctl, RDCU_DMA_NEED *need)
{
    USB_HC *hc = CTL_HC(ctl);
    OHC *o = (OHC *)hc->Priv;
    BOOLEAN mapped = (BOOLEAN)(o->Regs != NULL);

    if (hc->Removed || (mapped && hc->Running && !hc->Sleeping &&
                        !hc->Retired && Rd(o, OR_REVISION) == 0xFFFFFFFFUL))
        return RDCU_E_GONE;

    need->Base = OHCI_DMA_PAGES(OHCI_HCCA_SIZE) +
                 OHCI_DMA_PAGES((OHCI_HEAD_EDS + USB_SCHED_NODES) * OHCI_ED_SIZE);
    need->PerDevice = 1 + OHCI_PIPE_DMA_PAGES(OHCI_MAX_TDS) +
                      OHCI_CONFIG_PAGES + OHCI_CONFIG_SLACK;
    need->PerBulkPipe = OHCI_PIPE_DMA_PAGES(OHCI_QUEUE_TDS);
    need->PerIntPipe = OHCI_PIPE_DMA_PAGES(OHCI_QUEUE_TDS);
    if (mapped && o->IsoQueueMs != 0) {
        /* The ITDs, including the dummy, share the ED's 32-byte class. */
        need->PerIntPipe = OHCI_DMA_PAGES((OISO_MAX_PACKETS + 2) * TD_SIZE);
    }
    need->Align = OHCI_MAX_XFER;
    need->Boundary = OHCI_MAX_XFER;
    /* One spare page per descriptor size class used at admission. */
    need->Margin = need->Base;
    need->Exact = mapped ? RDCU_TRUE : RDCU_FALSE;
    return RDCU_OK;
}

/* A failed start stops the controller, its halt proven or its memory kept
   (rdcuhost.h, RdcuCtlStart); a host's step that failed answers the
   host's own status. Work context, power gate held, no contract lock
   held on entry. May wait. */
static RDCU_STATUS OhciCtlStart(RDCU_CTL *ctl, const RDCU_START *start, RDCU_STARTED *started)
{
    USB_HC *hc = CTL_HC(ctl);
    OHC *o = (OHC *)hc->Priv;
    int r;

    if (start == RDCU_NULL || started == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    o->StepFail = RDCU_OK;
    o->Entered = 0;
    r = UsbCtlStart(hc, start);
    /* an interrupt mode: the switch inside the start, after the masked
       start and RDCU_STEP_BEFORE_ENABLE, by whose return the host's
       handler is connected (design record 0056, section 6.1; record 0052) */
    if (r == USB_OK && hc->IrqMode != RDCU_IRQ_NONE) {
        r = UsbControllerInterrupts(hc);
    }
    if (r != USB_OK) {
        /* a start refused before the bring-up touched nothing: a running
           controller is left running (rdcuhost.h, RdcuCtlStart) */
        if (!o->Entered) {
            return UsbCtlStatus(r);
        }
        if (o->Started) {
            /* The host still supplies exclusion until this start returns. */
            if (!hc->Removed && (hc->Irq.Armed || hc->Irq.Live)) {
                (void)UsbIrqQuiesce(hc);
            }
            OhciStop(hc);
            if (!hc->DmaKept) {
                OhciBusMaster(hc, FALSE);
                o->BmeOn = 0;
            }
        }
        {
            OS_IRQL irql = HsLock(hc);
            hc->Running = 0;
            hc->Shut = 1;
            HsUnlock(hc, irql);
        }
        UsbCtlTell(hc);
        return o->StepFail != RDCU_OK ? o->StepFail : UsbCtlStatus(r);
    }
    started->DeferredPeriodMs = 10;
    started->WorkPeriodMs = 100;
    started->TimerCount = 0;
    started->WorkStackBytes = 0;
    return RDCU_OK;
}

/* Interrupt context, no lock taken. */
static RDCU_BOOL OhciCtlInterrupt(RDCU_CTL *ctl)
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
static RDCU_STATUS OhciCtlDelivery(RDCU_CTL *ctl, RDCU_U32 mode)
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

static void OhciCtlDeferred(RDCU_CTL *ctl)
{
    UsbCtlDeferred(CTL_HC(ctl));
}

static RDCU_U32 OhciCtlWork(RDCU_CTL *ctl, RDCU_U32 *not_before)
{
    return UsbCtlWork(CTL_HC(ctl), not_before);
}

/* Power work, no lock held. Count the register writes against the host's halt. */
static BOOLEAN OhciPowerControl(OHC *o, ULONG Control, BOOLEAN RestartLists)
{
    BOOLEAN allowed;

    (void)RdcuSvcAtomicAdd(&o->CtlWriters, 1);
    allowed = (BOOLEAN)(!o->HostHalt && !o->CoreHalt && !o->Hc->Removed);
    if (allowed) {
        if (RestartLists) {
            /* A pipe closed in sleep may have been the current ED.
               Write only with the lists disabled (OpenHCI 1.0a,
               sections 7.2.4 and 7.2.6). */
            Wr(o, OR_CTRLCUR, 0);
            Wr(o, OR_BULKCUR, 0);
        }
        Wr(o, OR_CONTROL, Control);
        if (RestartLists) {
            Wr(o, OR_CMDSTATUS, CS_CLF | CS_BLF);
        }
    }
    (void)RdcuSvcAtomicAdd(&o->CtlWriters, -1);
    return allowed;
}

/* Serialized power work, no lock held. Check that the requested state
   took effect before relying on it (OpenHCI 1.0a, sections 6.2 and 7.1.2). */
static int OhciPowerWait(OHC *o, ULONG State, ULONG Lists)
{
    ULONG i;

    for (i = 0; i <= 500; i++) {
        ULONG ctl = Rd(o, OR_CONTROL);
        ULONG sts = Rd(o, OR_INTSTATUS);

        if (ctl == 0xFFFFFFFFUL || sts == 0xFFFFFFFFUL) {
            return USB_ERR_NODEV;
        }
        if (o->HostHalt || o->CoreHalt || o->FatalWord || (sts & INT_UE)) {
            return USB_ERR_IO;
        }
        /* A downstream wake can move USBSUSPEND to USBRESUME. Both
           states prevent DMA schedule processing (sections 6.2.3-4). */
        if ((ctl & (CTL_HCFS_MASK | CTL_LISTS | CTL_IR)) == (State | Lists) ||
            (State == CTL_HCFS_SUSP && (ctl & (CTL_HCFS_MASK | CTL_LISTS | CTL_IR)) == CTL_HCFS_RESUME)) {
            return USB_OK;
        }
        if (i < 500) {
            OsStallUs(100);
        }
    }
    return USB_ERR_IO;
}

/* Serialized work with the lists disabled, no lock held. */
static BOOLEAN DoneIndexBuild(OHC *o, DONE_INDEX *Index)
{
    ULONG count = DoneIndexOwned(o, NULL);
    ULONG bytes;

    if (count == 0) {
        return TRUE;
    }
    /* Leave room for at least twice the count, rounded up. */
    if (count > 0xFFFFFFFFUL / sizeof(*Index->Entries) / 4) {
        return FALSE;
    }
    for (Index->Slots = 2; Index->Slots < 2 * count; Index->Slots *= 2) {
    }
    bytes = (ULONG)(Index->Slots * sizeof(*Index->Entries));
    Index->Entries = (DONE_ENTRY *)OsAlloc(bytes);
    if (Index->Entries == NULL) {
        return FALSE;
    }
    UsbMemSet(Index->Entries, 0, bytes);
    return (BOOLEAN)(DoneIndexOwned(o, Index) == count);
}

#define OHCI_DRAIN_WAIT_MS           16
#define OHCI_DRAIN_CLOCK_MAX_STEP_MS 16  /* RdcuSvcClockMs contract */

/* Serialized work, no lock held on entry. */
static int OhciDrainWalk(OHC *o, DONE_INDEX *Index)
{
    USB_HC *hc = o->Hc;
    OS_IRQL irql;
    ULONG ctl;
    ULONG head;
    ULONG sts;
    ULONG waited;
    RDCU_U32 started = RdcuSvcClockMs();
    BOOLEAN finalCheck = FALSE;
    BOOLEAN indexed = FALSE;

    /* OpenHCI 1.0a sections 4.4.2.3 and 6.4.5. Read the hardware
       head first: HC publishes HCCA before clearing that head. */
    for (waited = 0; ; ) {
        irql = HsLock(hc);
        if (hc->Removed) {
            HsUnlock(hc, irql);
            return USB_ERR_NODEV;
        }
        ctl = Rd(o, OR_CONTROL);
        head = Rd(o, OR_DONEHEAD);
        sts = Rd(o, OR_INTSTATUS);
        if (ctl == 0xFFFFFFFFUL || head == 0xFFFFFFFFUL || sts == 0xFFFFFFFFUL) {
            HsUnlock(hc, irql);
            return USB_ERR_NODEV;
        }
        if (o->HostHalt || o->CoreHalt || o->FatalWord || (sts & INT_UE) ||
            (ctl & (CTL_HCFS_MASK | CTL_LISTS | CTL_IR)) != CTL_HCFS_OPER) {
            HsUnlock(hc, irql);
            return USB_ERR_IO;
        }
        if (head == 0 && !(sts & INT_WDH) && ((volatile ULONG *)o->Hcca)[33] == 0) {
            HsUnlock(hc, irql);
            return USB_OK;
        }
        if (!finalCheck && (sts & INT_WDH) && !indexed) {
            HsUnlock(hc, irql);
            if (!DoneIndexBuild(o, Index)) {
                return USB_ERR_IO;
            }
            indexed = TRUE;
            continue;
        }
        if (finalCheck || ((sts & INT_WDH) && !DoneWalk(o, Index))) {
            HsUnlock(hc, irql);
            return USB_ERR_IO;
        }
        HsUnlock(hc, irql);
        /* A clock step can count time that passed before the drain. */
        if (waited == OHCI_DRAIN_WAIT_MS ||
            (RDCU_U32)(RdcuSvcClockMs() - started) >= OHCI_DRAIN_WAIT_MS + OHCI_DRAIN_CLOCK_MAX_STEP_MS) {
            /* The last acknowledgement may have emptied the queues.
               A DI=7 head or a further handoff still requires stop. */
            if (!(sts & INT_WDH)) {
                return USB_ERR_IO;
            }
            finalCheck = TRUE;
        } else {
            HsSleepB(hc, 2, return HsAbandon(hc));
            waited += 2;
        }
    }
}

/* Serialized work with the lists disabled, no lock held. */
static int OhciDrainDone(OHC *o)
{
    DONE_INDEX index = { NULL, 0 };
    int r;

    r = OhciDrainWalk(o, &index);
    if (index.Entries != NULL) {
        OsFree(index.Entries);
    }
    return r;
}

/* Serialized work, no lock held on entry. */
static int OhciSuspend(OHC *o)
{
    USB_HC *hc = o->Hc;
    OS_IRQL irql;
    OISO *iso;
    OED *q;
    ULONG frame;
    ULONG next;
    ULONG ctl;
    ULONG sts;
    ULONG en;
    ULONG base;
    ULONG head;
    int k;
    int port;
    int r;

    r = UsbIrqQuiesceSleep(hc);
    if (r != USB_OK) {
        return hc->Removed || Rd(o, OR_INTSTATUS) == 0xFFFFFFFFUL ? USB_ERR_NODEV : USB_ERR_IO;
    }
    irql = HsLock(hc);
    if (hc->Removed || hc->Failed || hc->DmaKept || o->HostHalt || o->CoreHalt) {
        HsUnlock(hc, irql);
        return hc->Removed ? USB_ERR_NODEV : USB_ERR_IO;
    }
    UsbCtlSleepMarks(hc, USB_SLEEP_KEPT);
    HsUnlock(hc, irql);
    o->SleepControl = Rd(o, OR_CONTROL);
    o->SleepInterval = Rd(o, OR_FMINTERVAL);
    o->SleepPeriodic = Rd(o, OR_PERIODICSTART);
    o->SleepThreshold = Rd(o, OR_LSTHRESHOLD);
    if (o->SleepControl == 0xFFFFFFFFUL || o->SleepInterval == 0xFFFFFFFFUL ||
        o->SleepPeriodic == 0xFFFFFFFFUL || o->SleepThreshold == 0xFFFFFFFFUL) {
        return USB_ERR_NODEV;
    }
    if ((o->SleepControl & (CTL_HCFS_MASK | CTL_IR)) != CTL_HCFS_OPER ||
        !OhciPowerControl(o, o->SleepControl & ~CTL_LISTS, FALSE)) {
        return USB_ERR_IO;
    }
    r = OhciPowerWait(o, CTL_HCFS_OPER, 0);
    if (r != USB_OK) {
        return r;
    }
    /* The list disables take effect at the next SOF (section 7.1.2). */
    frame = Rd(o, OR_FMNUMBER);
    if (frame == 0xFFFFFFFFUL) {
        return USB_ERR_NODEV;
    }
    HsSleepB(hc, 2, return HsAbandon(hc));
    next = Rd(o, OR_FMNUMBER);
    if (next == 0xFFFFFFFFUL) {
        return USB_ERR_NODEV;
    }
    if (next == frame || o->HostHalt) {
        return USB_ERR_IO;
    }
    r = OhciDrainDone(o);
    if (r != USB_OK) {
        return r;
    }
    for (port = 1; port <= hc->NumPorts; port++) {
        ULONG sc = Rd(o, OR_RHPORT(port));

        if (sc == 0xFFFFFFFFUL) {
            return USB_ERR_NODEV;
        }
        if ((sc & (RH_CCS | RH_PES)) == (RH_CCS | RH_PES)) {
            Wr(o, OR_RHPORT(port), RH_PSS);
            sc = Rd(o, OR_RHPORT(port));
            if (sc == 0xFFFFFFFFUL) {
                return USB_ERR_NODEV;
            }
            if ((sc & (RH_CCS | RH_PES | RH_PSS)) == (RH_CCS | RH_PES)) {
                return USB_ERR_IO;
            }
        }
    }
    if (!OhciPowerControl(o, (o->SleepControl & ~(CTL_LISTS | CTL_HCFS_MASK)) | CTL_HCFS_SUSP, FALSE)) {
        return USB_ERR_IO;
    }
    r = OhciPowerWait(o, CTL_HCFS_SUSP, 0);
    if (r != USB_OK) {
        return r;
    }
    irql = HsLock(hc);
    if (o->FatalWord) {
        HsUnlock(hc, irql);
        return USB_ERR_IO;
    }
    for (k = 0; k < 3; k++) {
        for (q = o->Head[k].Next; q != NULL; q = q->Next) {
            CheckEd(q);
        }
    }
    IsoPoll(o, TRUE);
    for (iso = o->IsoList; iso != NULL; iso = iso->IsoNext) {
        USB_XFER *x;

        while ((x = iso->Pipe->Cur) != NULL && x->Busy) {
            ULONG total = 0;
            ULONG i;
            int status = USB_OK;

            for (i = 0; i < x->Hc[3]; i++) {
                ULONG idx = (x->Hc[1] + i) % iso->Tds;

                if (!IsoReadItd(iso, x, idx, OISO_OWN(iso)[idx], &total)) {
                    status = USB_ERR_ABORTED;
                }
            }
            UsbXferDone(x, status, total);
        }
        IsoTakeBack(iso);
        UsbMemSet(OISO_OWN(iso), 0, iso->Tds * sizeof(*OISO_OWN(iso)));
    }
    HsUnlock(hc, irql);
    /* OpenHCI 1.0a section 6.2.3 requires at least 5 ms in USBSUSPEND. */
    HsSleepB(hc, 5, return HsAbandon(hc));
    irql = HsLock(hc);
    if (hc->Removed) {
        HsUnlock(hc, irql);
        return USB_ERR_NODEV;
    }
    ctl = Rd(o, OR_CONTROL);
    head = Rd(o, OR_DONEHEAD);
    sts = Rd(o, OR_INTSTATUS);
    en = Rd(o, OR_INTENABLE);
    base = Rd(o, OR_HCCA);
    if (ctl == 0xFFFFFFFFUL || sts == 0xFFFFFFFFUL ||
        en == 0xFFFFFFFFUL || base == 0xFFFFFFFFUL || head == 0xFFFFFFFFUL) {
        r = USB_ERR_NODEV;
    } else if (((ctl & CTL_HCFS_MASK) != CTL_HCFS_SUSP &&
                (ctl & CTL_HCFS_MASK) != CTL_HCFS_RESUME) ||
               (ctl & (CTL_LISTS | CTL_IR)) || base != o->HccaPhys ||
               (sts & (INT_UE | INT_WDH)) || (en & (INT_MIE | INT_CAUSES)) ||
               head != 0 || ((volatile ULONG *)o->Hcca)[33] != 0 || o->FatalWord || o->CoreHalt) {
        r = USB_ERR_IO;
    } else {
        UsbIrqCloseWindow(hc);
        (void)RdcuSvcAtomicXchg(&o->Asleep, 1);
        r = o->HostHalt || hc->DmaKept ? USB_ERR_IO : USB_OK;
    }
    HsUnlock(hc, irql);
    return r;
}

/* Serialized work, no lock held. OpenHCI 1.0a sections 6.2 and 7.4.4. */
static int OhciResume(OHC *o)
{
    USB_HC *hc = o->Hc;
    ULONG ctl;
    ULONG base;
    ULONG interval;
    ULONG remaining;
    ULONG frame = 0;
    ULONG restored = 0;
    BOOLEAN restoreInterval;
    ULONG keep = 0;
    ULONG idle;
    BOOLEAN portResume = FALSE;
    int port;
    int r;

    if (hc->Removed) {
        return USB_ERR_NODEV;
    }
    r = UsbIrqQuiesceResume(hc);
    if (r != USB_OK) {
        return hc->Removed || Rd(o, OR_INTSTATUS) == 0xFFFFFFFFUL ? USB_ERR_NODEV : USB_ERR_IO;
    }
    (void)RdcuSvcAtomicXchg(&o->Asleep, 0);
    if (o->HostHalt || o->CoreHalt || hc->Failed || hc->DmaKept) {
        return USB_ERR_IO;
    }
    ctl = Rd(o, OR_CONTROL);
    base = Rd(o, OR_HCCA);
    if (ctl == 0xFFFFFFFFUL || base == 0xFFFFFFFFUL) {
        return USB_ERR_NODEV;
    }
    if (base != o->HccaPhys || (ctl & CTL_IR) ||
        ((ctl & CTL_HCFS_MASK) != CTL_HCFS_SUSP && (ctl & CTL_HCFS_MASK) != CTL_HCFS_RESUME)) {
        /* The halt marks itself before it changes HcControl. */
        return o->HostHalt || o->CoreHalt ? USB_ERR_IO : USB_ERR_LOST;
    }
    interval = Rd(o, OR_FMINTERVAL);
    remaining = Rd(o, OR_FMREMAINING);
    if (interval == 0xFFFFFFFFUL || remaining == 0xFFFFFFFFUL) {
        return USB_ERR_NODEV;
    }
    Wr(o, OR_HCCA, o->HccaPhys);
    Wr(o, OR_CTRLHEAD, o->Head[1].EdPhys);
    Wr(o, OR_BULKHEAD, o->Head[2].EdPhys);
    restoreInterval = (BOOLEAN)((interval & ~FMI_FIT) != (o->SleepInterval & ~FMI_FIT) ||
                                ((interval & FMI_FIT) != (remaining & FMR_FRT)));
    if (restoreInterval) {
        frame = Rd(o, OR_FMNUMBER);
        if (frame == 0xFFFFFFFFUL) {
            return USB_ERR_NODEV;
        }
        restored = (o->SleepInterval & ~FMI_FIT) | ((remaining & FMR_FRT) ? 0 : FMI_FIT);
        Wr(o, OR_FMINTERVAL, restored);
    }
    Wr(o, OR_PERIODICSTART, o->SleepPeriodic);
    Wr(o, OR_LSTHRESHOLD, o->SleepThreshold);

    idle = o->SleepControl & ~(CTL_LISTS | CTL_HCFS_MASK);
    if (!OhciPowerControl(o, idle | CTL_HCFS_RESUME, FALSE)) {
        return USB_ERR_IO;
    }
    r = OhciPowerWait(o, CTL_HCFS_RESUME, 0);
    if (r != USB_OK) {
        return r;
    }
    HsSleepB(hc, 20, return HsAbandon(hc));
    r = OhciPowerWait(o, CTL_HCFS_RESUME, 0);
    if (r != USB_OK) {
        return r;
    }
    if (!OhciPowerControl(o, idle | CTL_HCFS_OPER, FALSE)) {
        return USB_ERR_IO;
    }
    r = OhciPowerWait(o, CTL_HCFS_OPER, 0);
    if (r != USB_OK) {
        return r;
    }
    for (port = 1; port <= hc->NumPorts; port++) {
        ULONG sc = Rd(o, OR_RHPORT(port));

        if (sc == 0xFFFFFFFFUL) {
            return USB_ERR_NODEV;
        }
        if ((sc & (RH_CCS | RH_PES | RH_PSS | RH_PRS)) == (RH_CCS | RH_PES | RH_PSS)) {
            /* POCI on write is ClearSuspendStatus; PRS would reset. */
            Wr(o, OR_RHPORT(port), RH_POCI);
            portResume = TRUE;
        }
    }
    if (portResume) {
        /* A port resume includes the 20 ms signal and time for EOP
           and resynchronization (OpenHCI 1.0a, section 7.4.4). */
        HsSleepB(hc, 24, return HsAbandon(hc));
    }
    HsSleepB(hc, 10, return HsAbandon(hc));
    r = OhciPowerWait(o, CTL_HCFS_OPER, 0);
    if (r != USB_OK) {
        return r;
    }
    if (restoreInterval) {
        ULONG next = Rd(o, OR_FMNUMBER);

        interval = Rd(o, OR_FMINTERVAL);
        remaining = Rd(o, OR_FMREMAINING);
        if (next == 0xFFFFFFFFUL || interval == 0xFFFFFFFFUL || remaining == 0xFFFFFFFFUL) {
            return USB_ERR_NODEV;
        }
        if (next == frame || interval != restored ||
            (remaining & FMR_FRT) != (restored & FMI_FIT)) {
            return USB_ERR_IO;
        }
    }
    for (port = 1; port <= hc->NumPorts && port <= USB_MAX_PORTS; port++) {
        ULONG sc = Rd(o, OR_RHPORT(port));

        if (sc == 0xFFFFFFFFUL) {
            return USB_ERR_NODEV;
        }
        if (sc & RH_PSSC) {
            Wr(o, OR_RHPORT(port), RH_PSSC);
        }
        if ((sc & (RH_CCS | RH_PES | RH_PSS | RH_PRS | (RH_CHANGES & ~RH_PSSC))) == (RH_CCS | RH_PES)) {
            keep |= 1UL << (port - 1);
        }
    }
    UsbCtlResumeDevices(hc, keep);
    if (hc->DmaKept || !OhciPowerControl(o, o->SleepControl, TRUE)) {
        return USB_ERR_IO;
    }
    r = OhciPowerWait(o, CTL_HCFS_OPER, o->SleepControl & CTL_LISTS);
    if (r != USB_OK) {
        return r;
    }
    if (o->HostHalt || o->CoreHalt) {
        return USB_ERR_IO;
    }
    UsbCtlWakeDevices(hc);
    /* Check after publishing wake so a halt racing the sleep marks
       fails resume. A later halt belongs to the running controller. */
    return o->HostHalt || o->CoreHalt ? USB_ERR_IO : USB_OK;
}

/* Serialized work, no lock held. */
static RDCU_STATUS OhciCtlSuspend(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);
    OHC *o = OHCP(hc);
    int r;

    if (hc->Removed) {
        return RDCU_E_GONE;
    }
    if (!hc->Running || hc->Sleeping || o == NULL) {
        return RDCU_E_BUSY;
    }
    r = hc->Failed || hc->DmaKept ? USB_ERR_IO : OhciSuspend(o);
    if (r != USB_OK) {
        return UsbCtlSleepFailed(hc, r);
    }
    HsPollAfter(hc);
    return RDCU_OK;
}

/* Serialized work, no lock held. */
static RDCU_STATUS OhciCtlResume(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);
    OHC *o = OHCP(hc);
    int r;

    if (hc->Sleeping != USB_SLEEP_KEPT) {
        return hc->Removed ? RDCU_E_GONE : RDCU_E_BUSY;
    }
    r = OhciResume(o);
    return r == USB_OK ? RDCU_OK : UsbCtlSleepFailed(hc, r);
}

static RDCU_BOOL OhciCtlStop(RDCU_CTL *ctl, RDCU_BOOL gone)
{
    return UsbCtlStop(CTL_HC(ctl), (BOOLEAN)(gone != RDCU_FALSE)) ? RDCU_TRUE : RDCU_FALSE;
}

/* no lock taken: the notice of memory kept made here, not by UsbCtlTell,
   which takes the lock; once for the run, by the exchange UsbCtlTell also
   makes (USB_HC.KeptTold) */
static RDCU_BOOL OhciCtlHalt(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);

    if (OhciHalt(hc) == USB_OK) {
        return RDCU_TRUE;
    }
    if (RdcuSvcAtomicXchg(&hc->KeptTold, 1) == 0) {
        RdcuSvcDmaKeep(hc->Host);
    }
    return RDCU_FALSE;
}

static void OhciCtlClose(RDCU_CTL *ctl)
{
    UsbCtlClose(CTL_HC(ctl));
}

static void OhciCtlRelease(RDCU_CTL *ctl)
{
    UsbCtlRelease(CTL_HC(ctl));
}

/* the hand-back (record 0057, question 552): after the release; its
   outcome is USB_HC.Bios.Outcome, and NOT_ACQUIRED and NO_CAPABILITY,
   nothing to relinquish, answer RDCU_OK */
static RDCU_STATUS OhciCtlBiosReturn(RDCU_CTL *ctl, RDCU_U32 *outcome)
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
    if (hc->Running || OHCP(hc) != NULL) {
        *outcome = RDCU_BIOS_REFUSED;
        return RDCU_E_BUSY;
    }
    r = OhciBiosReturn(hc);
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

/* OHC and the shared state freed, nothing of a controller whose halt was
   not proven (section 5.6) */
static void OhciCtlDestroy(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);

    if (!hc->DmaKept) {
        OsFree(hc->Priv);
        hc->Priv = NULL;
    }
    UsbCtlFree(hc);
}

static RDCU_BOOL OhciCtlShutdown(RDCU_CTL *ctl)
{
    (void)ctl;
    return RDCU_FALSE;
}

/* The snapshot's OHCI part (design record 0072, section 2), the lock
   held: the operational registers at 00h to 50h but HcInterruptDisable,
   and each HcRhPortStatus (OHCI 1.0a, section 7), none of which a read
   changes, while the core has started the controller; and the schedule's
   heads its start built, each pointer tested first */
static BOOLEAN OhciSnapRegs(USB_HC *Hc, ULONG *Out)
{
    OHC *o = OHCP(Hc);
    ULONG r;
    int n = 0;
    int port;

    if (o == NULL || o->Regs == NULL) {
        return FALSE;
    }
    for (r = OR_REVISION; r <= OR_RHSTATUS; r += 4) {
        if (r != OR_INTDISABLE) {
            Out[n++] = Rd(o, r);
        }
    }
    for (port = 1; port <= Hc->NumPorts && port <= USB_MAX_PORTS; port++) {
        Out[n++] = Rd(o, OR_RHPORT(port));
    }
    return TRUE;
}

static BOOLEAN OhciSnapSched(USB_HC *Hc, ULONG *Out)
{
    /* the started word: the release frees the schedule before it clears
       it, and the state outlives the release (record 0072, section 2) */
    OHC *o = OHCP(Hc);
    int i;

    if (o == NULL) {
        return FALSE;
    }
    /* the HCCA's HccaFrameNumber (80h, its low 16 bits) and HccaDoneHead
       (84h; OHCI 1.0a, section 4.4.1) */
    Out[0] = o->Hcca != NULL ? o->HccaPhys : RDCU_SNAP_NONE;
    Out[1] = o->Hcca != NULL ? o->Hcca[0x80 / 4] : RDCU_SNAP_NONE;
    Out[2] = o->Hcca != NULL ? o->Hcca[0x84 / 4] : RDCU_SNAP_NONE;
    for (i = 1; i <= OHCI_HEAD_EDS; i++) {
        Out[2 + i] = o->Head[i].Ed != NULL ? o->Head[i].EdPhys : RDCU_SNAP_NONE;
    }
    return TRUE;
}

static const USB_SNAP_CORE OhciSnap = { 20, 6, OhciSnapRegs, OhciSnapSched };

static RDCU_STATUS OhciCtlSnapshot(RDCU_CTL *ctl, void *buffer, RDCU_SIZE max, RDCU_SIZE *bytes)
{
    return UsbCtlSnapshot(ctl, &OhciSnap, buffer, max, bytes);
}

/* The log's part, its root ports read by the same readers */
static RDCU_STATUS OhciCtlLogPart(RDCU_CTL *ctl, RDCU_LOG_PART *part)
{
    return UsbCtlLogPart(ctl, part, &OhciSnap);
}

/* The device layer's entries and a client's transfers are the shared
   layer's (src/common/rdcudev.c; record 0056, step 7), RdcuDevSelectAlt
   and RdcuDevReset among them since step 7's rest (question 1234),
   RdcuDevSelectConfig since record 0071, section 10 */
const RDCU_CORE RdcuCoreOhci = {
    RDCU_CONTRACT_VERSION, RDCU_PCI_CLASS_OHCI,
    OhciCtlCreate, OhciCtlStart, OhciCtlInterrupt, OhciCtlDelivery, OhciCtlDeferred, OhciCtlWork,
    OhciCtlSuspend, OhciCtlResume, OhciCtlStop, OhciCtlHalt, OhciCtlClose, OhciCtlRelease,
    OhciCtlBiosReturn, OhciCtlDestroy, OhciCtlShutdown, OhciCtlSnapshot,
    UsbDlXferSubmit, UsbDlXferCancelRequest, UsbDlXferCancel, UsbDlPipeClose, UsbDlPipeReset,
    UsbDlDevControl, UsbDlDevControlData, UsbDlDevInfo, UsbDlDevPipe0,
    UsbDlPipeOpen, UsbDlDevSelectAlt, UsbDlDevReset,
    USB_LOGX_ENTRIES, OhciCtlLogPart, UsbCtlLogClear,
    UsbDlCtlFrame, UsbDlPipeIsoInfo, UsbDlXferCancelOne, UsbDlDevSelectConfig,
    UsbCtlBiosRecord, OhciCtlDmaNeed
};
