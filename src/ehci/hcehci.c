/*
 * hcehci.c - EHCI host controller driver.
 *
 * High speed control, bulk and interrupt transfers. Low and full speed
 * devices behind a high speed hub (including the rate matching hub of
 * Intel 5..8 series chipsets) use split transactions. Low and full speed
 * devices on root ports are handed over to the companion controller.
 * Whether the companions are in UsbHcs does not matter: with HCSPARAMS N_CC
 * above 0 and none of them in the table (they are served by another
 * driver), the core hands a low speed device to them before the reset and
 * a full speed one after it by setting PORT_OWNER (EHCI 1.0, section
 * 4.2.2), passes over a port that reads PS_OTHER_OWNER, waits for no
 * companion, makes no configuration access beyond the EHCI's own function
 * (one exception, at the start only: on an AMD 1002:4396 whose host gives
 * no RdcUsbAmdSmbusRev, EhciSmbusRev scans the other functions for the
 * SMBus function, design record 0040, section 3), and its stop writes
 * CONFIGFLAG 0 (design record 0040, sections 2 and 5; test_ehci_mode.c).
 * Each periodic endpoint's bus time is charged against 80% of the
 * microframe, and a split endpoint's against its transaction translator
 * as well, the endpoint refused when it does not fit (design record 0022):
 * a hub's single translator, or the translator of the device's port on a
 * hub whose multiple-TT setting the hub class selected (design record
 * 0046). The controller is suspended with its devices kept and
 * resumed by the HCD_OPS pair (EhciSuspend, EhciResume; design record
 * 0042): no path reads a register while it is marked asleep, the register
 * users outside the lock (the doorbell's wait and the host's halt) are
 * counted and drained, and a lost state is answered USB_ERR_LOST for the
 * shared layer's stop and the host's restart.
 */

#include "usbnt.h"

#define EOP_USBCMD          0x00
#define EOP_USBSTS          0x04
#define EOP_USBINTR         0x08
#define EOP_FRINDEX         0x0C
#define EOP_CTRLDSSEGMENT   0x10
#define EOP_PERIODICBASE    0x14
#define EOP_ASYNCLISTADDR   0x18
#define EOP_CONFIGFLAG      0x40
#define EOP_PORTSC(n)       (0x44 + 4 * ((n) - 1))

#define CMD_RS              0x00000001
#define CMD_HCRESET         0x00000002
#define CMD_PSE             0x00000010
#define CMD_ASE             0x00000020
#define CMD_IAAD            0x00000040
#define CMD_ITC_1UF         0x00010000
#define CMD_SCHED           (CMD_PSE | CMD_ASE)

#define STS_USBINT          0x00000001
#define STS_ERR             0x00000002
#define STS_PCD             0x00000004
#define STS_FLR             0x00000008
#define STS_HSE             0x00000010
#define STS_IAA             0x00000020
#define STS_HALTED          0x00001000
#define STS_PSS             0x00004000
#define STS_ASS             0x00008000
#define STS_ACK_MASK        0x0000003F
/* the causes enabled in USBINTR with interrupts on: the only bits of USBSTS
   that can raise the controller's interrupt in normal live delivery
   (EHCI 1.0, section 2.3.3) */
#define STS_INTR            (STS_USBINT | STS_ERR | STS_HSE)
/* EHCI 1.0, section 2.3.3: each defined USBINTR enable. */
#define INTR_CAUSES         0x3FUL

#define PORT_CCS            0x00000001
#define PORT_CSC            0x00000002
#define PORT_PED            0x00000004
#define PORT_PEDC           0x00000008
#define PORT_OCA            0x00000010
#define PORT_OCC            0x00000020
#define PORT_FPR            0x00000040
#define PORT_SUSPEND        0x00000080
#define PORT_PR             0x00000100
#define PORT_LS_MASK        0x00000C00
#define PORT_LS_K           0x00000400
#define PORT_PP             0x00001000
#define PORT_OWNER          0x00002000
#define PORT_RWC            (PORT_CSC | PORT_PEDC | PORT_OCC)

/* USBLEGCTLSTS, EECP + 04h (EHCI 1.0, section 2.1.8, Table 2-4) */
#define LEGCTL_SMI_OS_OWN_EN 0x00002000     /* SMI on OS Ownership Enable, R/W */
#define LEGCTL_SMI_ENABLES   0x0000E03F      /* SMI enables, R/W */
#define LEGCTL_SMI_STATUS   0xE0000000      /* SMI on BAR, PCI Command, OS Ownership Change, R/WC */

#define LINK_T              0x00000001
#define LINK_QH             0x00000002

#define TOK_ACTIVE          0x00000080
#define TOK_HALTED          0x00000040
#define TOK_DBERR           0x00000020
#define TOK_BABBLE          0x00000010
#define TOK_XACT            0x00000008
#define TOK_MMF             0x00000004
#define TOK_PID_OUT         (0UL << 8)
#define TOK_PID_IN          (1UL << 8)
#define TOK_PID_SETUP       (2UL << 8)
#define TOK_PID_MASK        (3UL << 8)
#define TOK_CERR3           (3UL << 10)
#define TOK_IOC             0x00008000
#define TOK_TOGGLE          0x80000000

#define EHCI_QUEUE_BULK     80
#define EHCI_QUEUE_INT      8
#define EHCI_QUEUE_SLOTS    (EHCI_QUEUE_BULK + 1)
#define EHCI_CTL_TDS        6           /* control: SETUP, four data qTDs (65,535 bytes at any offset), STATUS (design record 0055) */
#define QH_SIZE             128

/* Host_Delay of USB 2.0, section 5.11.3, the time the controller takes
   beyond the bus protocol for each high-speed transaction. EHCI 1.0 gives
   no figure; 67 ns, 32 high-speed bit times, is an assumption, to be tuned
   by record (record 0022, question 4). A transaction translator's own
   delay is its hub's TT think time (SplitTimes). */
#define EHCI_HOST_DELAY_NS  67UL
#define TD_SIZE             64
#define EHCI_FRAME_BYTES    4096
#define EHCI_PAGE_COUNT(bytes) (((bytes) + USB_PAGE_SIZE - 1) / USB_PAGE_SIZE)
#define EHCI_DMA_BASE (EHCI_PAGE_COUNT(TD_SIZE) + EHCI_PAGE_COUNT(EHCI_FRAME_BYTES) + \
                       EHCI_PAGE_COUNT((USB_SCHED_NODES + 1) * QH_SIZE))
#define EHCI_PIPE_PAGES(tds) (EHCI_PAGE_COUNT(QH_SIZE) + EHCI_PAGE_COUNT((tds) * TD_SIZE))
#define EHCI_CONFIG_DMA_ALIGN 0x10000UL

typedef struct _EQH {
    ULONG      *Qh;
    ULONG       QhPhys;
    ULONG      *Td[EHCI_QUEUE_SLOTS];
    ULONG       TdPhys[EHCI_QUEUE_SLOTS];
    ULONG       TdLen[EHCI_QUEUE_SLOTS];
    UCHAR       NTd;
    UCHAR       DataTd;         /* control: index of the first data qTD, 0xFF if none */
    UCHAR       Periodic;
    UCHAR       Linked;
    UCHAR       Node;           /* periodic: its node of the tree (record 0021) */
    UCHAR       Smask;          /* periodic: its microframes (S-mask) */
    UCHAR       NData;          /* control: the transfer's data qTDs (design record 0055) */
    UCHAR       Stopped;
    UCHAR       TtPaused;       /* EHCI_TT_* or zero */
    UCHAR       Dummy;
    UCHAR       FreeN;
    UCHAR       Free[EHCI_QUEUE_SLOTS];
    UCHAR       SlotNext[EHCI_QUEUE_SLOTS];
    UCHAR       Depth;
    UCHAR       Peak;
    UCHAR       RefreshOwed;
    ULONG       ProbeDelay;
    ULONG       ProbeCurrent;
    ULONG       ProbeAt;
    ULONG       Refreshes;
    USB_PIPE   *Pipe;
    struct _EQH *Next;         /* schedule order; periodic: the list of interrupt QHs */
    struct _EQH *NodeNext;      /* periodic: the next QH under the same node */
    ULONG       Weight;         /* periodic: what its placement charged */
    struct _ETT *Tt;            /* split periodic: its translator's budget (record 0022) */
    struct _EQH *TtNext;        /* split periodic: the next of its translator's (record 0129) */
    USB_SPLIT   Split;          /* split periodic: its charges and place */
} EQH;

typedef struct _EHC {
    USB_HC     *Hc;
    UCHAR      *Cap;
    UCHAR      *Op;
    ULONG       HcsParams;
    ULONG       HccParams;
    ULONG       IsoQueueMs;     /* latched at start, kept through sleep */
    ULONG      *Frames;
    ULONG       FramesPhys;
    EQH         AsyncHead;
    EQH         IntHead;        /* no QH: only the list of interrupt QHs, by Next (record 0021) */
    ULONG      *Tree[USB_SCHED_NODES];     /* the tree's QHs (record 0021) */
    ULONG       TreePhys[USB_SCHED_NODES];
    EQH        *TreeFirst[USB_SCHED_NODES];    /* the interrupt QHs under each node, by NodeNext */
    ULONG       Load[USB_SCHED_FRAMES * 8];    /* the interrupt load of each microframe slot */
    BOOLEAN     IrqResumed;     /* resume opened the ISR before the work sleep marks clear */
    ULONG       IrqEnable;      /* causes enabled at ON or last valid OFF read (record 0109) */
    volatile RDCU_U32 IrqAdvance; /* IAA acknowledged by the ISR */
    BOOLEAN     HasCompanions;
    BOOLEAN     PortsTaken;     /* this start wrote CONFIGFLAG 1 */
    volatile UCHAR Fatal;       /* host system error acknowledged by the handler, for the poll to log */
    ULONG     **IsoFirst;       /* first isochronous descriptor of every frame list slot */
    ULONG       UfExt;          /* microframes on the frame axis (record 0063, section 5) */
    struct _EISO *IsoList;
    EQH        *Kept;           /* queue heads whose unlink was not answered, by Next (record 0016) */
    USB_XFER   *Held;           /* their transfers on client pages, by QNext, until the halt */
    UCHAR       Fence;          /* removed: 0 not asked, 1 bus mastering off, 2 refused (record 0018) */
    UCHAR       ClockResolutionMs;
    UCHAR       BmeOn;          /* the start turned bus mastering on (record 0018, section 8) */
    struct _ETT *Tts;           /* the translators' budgets (record 0022) */
    /* the suspend and the resume (design record 0042), each under the lock */
    /* the contract build (design record 0056, section 5.7, step 6): Asleep
       set and cleared by RdcuSvcAtomicXchg, the suspend's and the resume's
       turns; HostHalt RdcuCtlHalt's mark alone, its first act, by
       RdcuSvcAtomicXchg, cleared by the next start alone; RegUsers raised
       and lowered by RdcuSvcAtomicAdd alone, under the lock or not, since
       the halt takes none */
    volatile RDCU_U32 Asleep;
    UCHAR       Suspending;     /* the suspend's mark, cleared by its resume in its turn */
    UCHAR       SmbusRevRead;
    UCHAR       SmbusRev;
    UCHAR       Pad[1];
    volatile RDCU_U32 HostHalt;
    volatile RDCU_U32 RegUsers;
    ULONG       SuspendAt;      /* OsTimeMs when the suspend's ports read suspended */
    BOOLEAN     IrqBuilt;       /* RdcUsbUseInterrupts at the start: the last iTD and siTD interrupt on completion (design record 0052) */
    /* an inactive qTD: the alternate next pointer of IN qTDs points here, so a
       short packet ends the transfer instead of letting the controller go on
       with the following qTDs (it would read the next transfer's data into
       this buffer); the controller's own, as all it reads (design record
       0056, section 5.1) */
    ULONG      *StopTd;
    ULONG       StopTdPhys;
    /* the contract build alone (design record 0056, sections 5.4 to 5.7,
       step 6). CoreHalt: EhciFail's, and the resume's when the controller
       did not run, under the lock; cleared by the next start alone. With
       HostHalt and Suspending it marks why the controller will not run. CtlWriters: the turns of USBCMD's read-modify-writes
       in progress, by RdcuSvcAtomicAdd under the lock. FatalWord: the
       handler's pending Host System Error, written by it and taken by the
       poll and the suspend, each by RdcuSvcAtomicXchg (in place of Fatal).
       Started: made by the start, ended by the release, under the lock;
       EHCP answers NULL without it. StepFail: the host's status of a step
       that failed the start. HandoffResult: the status of the initial
       takeover, used to decide whether failed-start cleanup may touch
       the operational registers */
    volatile RDCU_U32 CtlWriters;
    volatile RDCU_U32 FatalWord;
    UCHAR       CoreHalt;
    UCHAR       Started;
    UCHAR       Pad5[2];
    RDCU_STATUS StepFail;
    int         HandoffResult;
    /* Ownership evidence survives release and another start. Work gate. */
    BOOLEAN     OsOwnedSeen;
    BOOLEAN     OsOwnedPending;
} EHC;

/*
 * Isochronous pipe: a ring of iTDs (high speed) or siTDs (full speed
 * behind a transaction translator) linked straight into the frame list in
 * front of the interrupt tree's leaf. Dwords 24.. of each descriptor hold
 * software state.
 */
#define EISO_DESC       128
#define ISO_DESC_SIZE   128
#define SW_NEXT(t)      (*(ULONG **)&(t)[30])  /* pointer: words 30-31 (8 byte aligned) */
#define SW_FRAME(t)     ((t)[25])
#define SW_FIRST(t)     ((t)[26])       /* first packet */
#define SW_COUNT(t)     ((t)[27])       /* packets */
#define SW_SLOT(t)      ((t)[28])       /* iTD: microframe of the first packet, 0 to 7; siTD: SLOT_SPLIT and
                                           its place on its translator (IsoSlot) */
#define SLOT_SPLIT      8UL
#define SW_LINKED(t)    ((t)[29])

typedef struct _EISO {
    USB_PIPE   *Pipe;
    BOOLEAN     Split;
    BOOLEAN     Started;
    USHORT      Count;
    BOOLEAN     Lapped;         /* a poll took a descriptor off in its slot's next lap (record 0128) */
    ULONG       Head;
    ULONG       Used;
    /* the pipe's next position, the frame on the axis and its microframe
       (design record 0063, section 4.4): a frame of its own, so that a
       stream continued across the 32-bit microframe count's lap keeps the
       axis's high bits */
    ULONG       NextFrame;
    ULONG       NextUf;
    struct _EISO *Next;
    struct _ETT *Tt;            /* split: its translator's budget (record 0022) */
    USB_SPLIT   Sp;             /* split: its charges */
    ULONG       Rank;           /* split: its order among those of its translator that start with it (record 0126) */
    ULONG       Weight;         /* high speed: the bus time charged */
    UCHAR       Node;           /* high speed: where it is charged */
    UCHAR       Smask;
    UCHAR       Pad2[2];
    /* Count pointers followed by Count 32-bit DMA addresses. */
} EISO;

#define IsoTd(iso)      ((ULONG **)((iso) + 1))
#define IsoPhys(iso)    ((ULONG *)(IsoTd(iso) + (iso)->Count))
#define EISO_MAX_DESC   2048
#define ISO_PAGE_DESC   (USB_PAGE_SIZE / ISO_DESC_SIZE)
/* Host pages that must stay obtainable beside a ring above EISO_DESC, for
   the pipes opened after it: one device (EhciCtlDmaNeed's PerDevice, 34),
   two bulk pipes (6), an interrupt pipe (2) and two EISO_DESC rings (8)
   (record 0063, section 16.5). */
#define ISO_RESERVE     50

/* Pure sizing, using the decoded interval (always at least one). */
static ULONG IsoGrant(ULONG ms, ULONG per)
{
    ULONG packets;

    /* Once the cap is reached there is no need to multiply ms. */
    if (ms >= ((EISO_MAX_DESC - 8) * per + 7) / 8) {
        return EISO_MAX_DESC;
    }
    packets = (ms * 8 + per - 1) / per + 8;
    return packets < EISO_DESC ? EISO_DESC : packets;
}

/*
 * A transaction translator's periodic budget (record 0022, section 2.4):
 * one per TT with a split endpoint open behind it, keyed by its hub and a
 * port (TtKey): port 0 for a hub's single TT, as every hub runs unless the
 * hub class selected its multiple-TT setting (HubMtt), and the device's
 * port for each port's own TT on a hub where it did (design record 0046,
 * section 4); made at the first such pipe's open and freed at the last
 * one's close. Hub is NULL once the hub's device is freed (EhciDevFree),
 * so that a device later in its slot does not take it over. Under the
 * lock.
 */
typedef struct _ETT {
    USB_DEV    *Hub;
    ULONG       Pipes;          /* split pipes charged to it */
    UCHAR       Port;           /* the hub's port of its TT, 0 for a single TT */
    UCHAR       Pad[3];
    USHORT      IntAt[8];       /* interrupt pipes whose start-split is in each microframe */
    USHORT      IsoInAt[8];     /* isochronous INs, the same */
    USHORT      SharedAt[8];    /* isochronous pipes that took what was left of their first microframe */
    EQH        *Ints;           /* its interrupt pipes, by TtNext, linked in the schedule or not (record 0129) */
    ULONG       Timed;          /* pipes ordered by their times (record 0129) */
    ULONG       Before;         /* isochronous INs sent before an interrupt pipe of their microframe (record 0129) */
    ULONG       Errors;         /* interrupt transactions the controller saw fail while one was open */
    struct _ETT *Next;
    ULONG       Time[USB_SCHED_FRAMES];         /* full-speed ns of each frame slot */
    USHORT      Bytes[USB_SCHED_FRAMES * 8];    /* best-case bytes of each bus microframe */
} ETT;

/* the state is made at the create and kept across starts (design record
   0056, section 5.6): a test of the started word stands for the seam's test
   of a NULL state */
#define EHCP(hc)    (((EHC *)(hc)->Priv)->Started ? (EHC *)(hc)->Priv : (EHC *)0)

/* The sleep of a loop of class P (design record 0056, section 4): a wait
   on a register or a count whose own time-out leaves the memory kept or
   the queue head not proven free. On the contract, where the cancel word
   ends the sleep, 100 us are stalled in its place, so that the loop goes on
   to its own bound with time passing; on the seam the sleep as it was */
#define SleepP(hc)  if (!HsCancelled(HsSleep(hc, 1))) { } else { OsStallUs(100); }

static ULONG OpRd(EHC *e, ULONG r) { return MmioRd32(e->Op + r); }
static void  OpWr(EHC *e, ULONG r, ULONG v) { MmioWr32(e->Op + r, v); }

/* Work context, no lock. An unreadable register terminates the poll
   even when its mask would also match a completed operation. */
typedef struct _EHCI_POLL {
    EHC *Ehci;
    ULONG Match;
    BOOLEAN Gone;
} EHCI_POLL;

static ULONG ReadOpSleep(void *context, ULONG reg)
{
    EHCI_POLL *poll = (EHCI_POLL *)context;
    ULONG value = OpRd(poll->Ehci, reg);

    if (value == 0xFFFFFFFFUL) {
        poll->Gone = TRUE;
        return poll->Match;
    }
    return value;
}

static int WaitOpSleep(EHC *e, ULONG reg, ULONG mask, ULONG value, ULONG timeout)
{
    EHCI_POLL poll;
    RDCU_STATUS r;

    poll.Ehci = e;
    poll.Match = value;
    poll.Gone = FALSE;
    r = HsPollRegOn(e->Hc->Host, ReadOpSleep, &poll, reg, mask, value,
                    timeout, e->Hc->StartPollStallUs);
    return poll.Gone ? USB_ERR_NODEV : r;
}

/* Work context, no lock. Stop and failed-start cleanup must finish after
   cancellation, including when the host can no longer park the worker. */
static BOOLEAN WaitOp(EHC *e, ULONG Reg, ULONG Mask, ULONG Val, ULONG TimeoutMs)
{
    HS_SEEN seen;
    ULONG allowance = e->ClockResolutionMs * 10UL + 1;
    ULONG stalls = TimeoutMs > (0xFFFFFFFFUL - allowance) / 10UL ?
                   0xFFFFFFFFUL : TimeoutMs * 10UL + allowance;

    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        ULONG v = OpRd(e, Reg);
        if (v == 0xFFFFFFFF) {
            return FALSE;
        }
        if ((v & Mask) == Val) {
            return TRUE;
        }
        if (HsSeenMs(&seen, OsTimeMs(), TimeoutMs + 1) > TimeoutMs)
            return FALSE;
        if (stalls == 0) {
            (void)RdcuSvcLogLine("ehci.op.poll.cap");
            return FALSE;
        }
        stalls--;
        OsStallUs(100);
    }
}

/* ------------------------------------------------------------------ */
/* Schedule management                                                  */
/* ------------------------------------------------------------------ */

/*
 * The doorbell uses the first millisecond for stalls of 50 us and then
 * sleeps. Cancellation falls back to stalls until the proof or deadline
 * because an unproved unlink keeps DMA. The ISR may consume IAA before
 * the worker reads USBSTS. Work context, no lock held.
 */
static BOOLEAN WaitAdvanceSleep(EHC *e, ULONG TimeoutMs)
{
    HS_SEEN seen;
    ULONG stalls = 0;
    ULONG value;
    BOOLEAN last = FALSE;

    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        value = OpRd(e, EOP_USBSTS);
        if (value == 0xFFFFFFFF) {
            return FALSE;
        }
        if ((value & STS_IAA) || RdcuSvcAtomicXchg(&e->IrqAdvance, 0) != 0) {
            return TRUE;
        }
        if (last) {
            return FALSE;
        }
        if (HsSeenMs(&seen, OsTimeMs(), TimeoutMs + 1) > TimeoutMs) {
            /* An ISR can publish IAA between the first look and the deadline. */
            last = TRUE;
            continue;
        }
        if (stalls < 20) {
            stalls++;
            OsStallUs(50);
        } else {
            SleepP(e->Hc);
        }
    }
}

/*
 * A register wait for the suspend and the resume (design record 0042,
 * sections 5.1 and 5.2): 1 when the value is seen, 0 when not within
 * TimeoutMs, -1 at a read of all ones, so that a removal during the wait
 * is taken as one. Work context, no lock held.
 */
static int WaitOpGone(EHC *e, ULONG Reg, ULONG Mask, ULONG Val, ULONG TimeoutMs)
{
    HS_SEEN seen;
    ULONG stalls = 0;

    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        ULONG v = OpRd(e, Reg);
        if (v == 0xFFFFFFFF) {
            return -1;
        }
        if ((v & Mask) == Val) {
            return 1;
        }
        if (HsSeenMs(&seen, OsTimeMs(), TimeoutMs + 1) > TimeoutMs) {
            return 0;
        }
        if (stalls < 20) {
            stalls++;
            OsStallUs(50);
        } else {
            SleepP(e->Hc);
        }
    }
}

/* a counted register user leaves (design record 0042, section 4.1); no
   lock held */
static void UsersDown(EHC *e)
{
    OS_IRQL irql = HsLock(e->Hc);

    /* by an atomic step though under the lock: the halt raises the count
       with no lock, and a read and a write here could lose its raise
       (design record 0056, section 5.7) */
    (void)RdcuSvcAtomicAdd(&e->RegUsers, -1);
    HsUnlock(e->Hc, irql);
}

/*
 * The counted register users drained (design record 0042, section 4.1):
 * RegUsers read under the lock, the lock dropped and 1 ms slept between
 * reads, so that a user can always take the lock to lower its count; up to
 * 100 ms, which covers the longest of them (the host's halt, about 50 ms).
 * FALSE when it ran out: logged, and the controller's memory kept, since
 * its halt is then not proven. Work context, no lock held.
 */
static BOOLEAN DrainUsers(EHC *e)
{
    HS_SEEN seen;
    ULONG left;
    OS_IRQL irql;

    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        irql = HsLock(e->Hc);
        left = e->RegUsers;
        HsUnlock(e->Hc, irql);
        if (left == 0) {
            return TRUE;
        }
        if (HsSeenMs(&seen, OsTimeMs(), 100 + 1) > 100) {
            e->Hc->DmaKept = 1;
            UsbLog(LOG_ERR, "ehci: %u register user(s) still in flight after 100 ms; its memory kept\n", left);
            return FALSE;
        }
        SleepP(e->Hc);
    }
}

/*
 * A counted user that met the suspend's mark: it writes no USBCMD and
 * waits, in sleeps, up to 100 ms for the suspend's halt (HCHalted read 1
 * with Run/Stop read 0), which proves the queue head free; FALSE when it
 * is not seen or the controller reads all ones (design record 0042,
 * section 5.1). Work context, no lock held, counted in RegUsers, so the
 * suspend does not return before it.
 */
static BOOLEAN WaitSuspendHalt(EHC *e)
{
    HS_SEEN seen;

    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        ULONG cmd = OpRd(e, EOP_USBCMD);
        ULONG sts = OpRd(e, EOP_USBSTS);
        if (cmd == 0xFFFFFFFF || sts == 0xFFFFFFFF) {
            return FALSE;
        }
        if (!(cmd & CMD_RS) && (sts & STS_HALTED)) {
            return TRUE;
        }
        if (HsSeenMs(&seen, OsTimeMs(), 100 + 1) > 100) {
            return FALSE;
        }
        SleepP(e->Hc);
    }
}

/* Interrupt context under exclusion, controller lock held. Clear stale
   IAA and its latch together before the next doorbell. */
static RDCU_U32 AsyncClearAdvance(void *Ctx)
{
    EHC *e = (EHC *)Ctx;

    OpWr(e, EOP_USBSTS, STS_IAA);
    (void)RdcuSvcAtomicXchg(&e->IrqAdvance, 0);
    return 0;
}

/*
 * Rings the doorbell after an asynchronous QH was unlinked and waits up to
 * 20 ms for the answer. TRUE when the controller can no longer hold a
 * cached pointer to it: the schedule was idle (EHCI 1.0, section 4.8.2:
 * idle when Asynchronous Schedule Status reads 0), the controller answered
 * (Interrupt on Async Advance set: "Software may re-use the memory ...
 * after it observes" it, section 4.8.2), or it reads halted (section 2.3.2).
 * FALSE when none of these was seen or when the status is inaccessible
 * (all ones): the QH is not proven free (record 0016). Serialized worker
 * context, no lock held.
 *
 * A counted register user (design record 0042, section 4.1): at its entry,
 * under the lock and before any read, a controller marked asleep proves the
 * QH free with no register read (seen halted by a suspend, not run since);
 * otherwise RegUsers is raised, and lowered as it returns, so that a
 * suspend does not return while it may still touch a register.
 */
static BOOLEAN AsyncWaitAdvance(EHC *e)
{
    ULONG sts;
    BOOLEAN answered;
    OS_IRQL irql;
    BOOLEAN suspending;

    irql = HsLock(e->Hc);
    if (e->Asleep) {
        HsUnlock(e->Hc, irql);
        return TRUE;
    }
    (void)RdcuSvcAtomicAdd(&e->RegUsers, 1);
    HsUnlock(e->Hc, irql);
    sts = OpRd(e, EOP_USBSTS);
    if (sts == 0xFFFFFFFF) {
        UsersDown(e);
        return FALSE;
    }
    if (!(sts & STS_ASS)) {
        UsersDown(e);
        return TRUE;
    }
    /* the doorbell, a turn (design record 0056, section 5.7): counted in
       CtlWriters before the marks are read, so that the host's halt either
       waits for its end or is seen by it; refused by any of the three
       marks */
    irql = HsLock(e->Hc);
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, 1);
    if (e->HostHalt || e->CoreHalt || e->Suspending) {
        suspending = (BOOLEAN)(e->Suspending != 0);
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
        HsUnlock(e->Hc, irql);
        if (suspending) {
            answered = WaitSuspendHalt(e);
            UsersDown(e);
            return answered;
        }
        sts = OpRd(e, EOP_USBSTS);
        UsersDown(e);
        return (BOOLEAN)(sts != 0xFFFFFFFF && (sts & STS_HALTED) != 0);
    }
    if (e->IrqEnable & STS_IAA) {
        HsIrqSync(e->Hc, AsyncClearAdvance, e);
    } else {
        OpWr(e, EOP_USBSTS, STS_IAA);
        (void)RdcuSvcAtomicXchg(&e->IrqAdvance, 0);
    }
    OpWr(e, EOP_USBCMD, OpRd(e, EOP_USBCMD) | CMD_IAAD);
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
    HsUnlock(e->Hc, irql);
    /* An OFF read-back can leave IAA enabled while this wait is active. */
    answered = WaitAdvanceSleep(e, 20);
    sts = OpRd(e, EOP_USBSTS);
    if (sts == 0xFFFFFFFF) {
        UsersDown(e);
        return FALSE;
    }
    OpWr(e, EOP_USBSTS, STS_IAA);
    UsersDown(e);
    return (BOOLEAN)(answered || (sts & STS_HALTED) != 0);
}

/* where a periodic queue head stands among those of its node: a split
   pipe by the microframe of its start-split, a high-speed one as in 0 */
static ULONG QhOrder(const EQH *q)
{
    return q->Tt != NULL ? q->Split.Start : 0;
}

static void QhLink(EHC *e, EQH *q)
{
    EQH *head = q->Periodic ? &e->IntHead : &e->AsyncHead;
    OS_IRQL irql;

    if (q->Linked) {
        return;
    }
    irql = HsLock(e->Hc);
    if (q->Periodic) {
        /* after its node of the tree (record 0021), behind those there whose
           start-split comes earlier in the frame, so that their
           complete-splits come first too (record 0130) */
        ULONG *link = e->Tree[q->Node];
        EQH **pp = &e->TreeFirst[q->Node];
        while (*pp != NULL && QhOrder(*pp) < QhOrder(q)) {
            link = (*pp)->Qh;
            pp = &(*pp)->NodeNext;
        }
        q->Qh[0] = link[0];
        q->NodeNext = *pp;
        link[0] = q->QhPhys | LINK_QH;
        *pp = q;
    } else {
        q->Qh[0] = head->Qh[0];
        head->Qh[0] = q->QhPhys | LINK_QH;
    }
    q->Next = head->Next;
    head->Next = q;
    q->Linked = 1;
    HsUnlock(e->Hc, irql);
}

/* TRUE when the QH is proven out of the controller's reach (record 0016) */
static BOOLEAN QhUnlink(EHC *e, EQH *q)
{
    EQH *prev = q->Periodic ? &e->IntHead : &e->AsyncHead;
    OS_IRQL irql;

    if (!q->Linked) {
        return TRUE;
    }
    irql = HsLock(e->Hc);
    if (q->Periodic) {
        /* out of its node's chain: the word that points at it is the node's
           horizontal link or that of the QH before it (record 0021) */
        ULONG *link = e->Tree[q->Node];
        EQH **pp = &e->TreeFirst[q->Node];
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
        if (!q->Periodic) {
            prev->Qh[0] = q->Qh[0];
        }
        prev->Next = q->Next;
    }
    q->Linked = 0;
    HsUnlock(e->Hc, irql);
    if (q->Periodic && !e->Hc->Removed) {
        /* the mark read again after the wait: a poll that marks the
           controller removed during it leaves the QH not proven free, as
           above (record 0018, section 3.3) */
        HsSleepWhole(e->Hc, 2);
        return (BOOLEAN)!e->Hc->Removed;
    } else if (!e->Hc->Removed) {
        return AsyncWaitAdvance(e);
    } else {
        /* a controller marked removed is not touched, and an all-ones read
           would answer the doorbell's wait at once with no handshake: the
           QH leaves the list in memory only (record 0012), and is not
           proven free (record 0016) */
        HsSleep(e->Hc, 2);
        return FALSE;
    }
}

#define EHCI_TT_HELD  1
#define EHCI_TT_RETRY 2

/* Lock held, or work context with a proven unlink or an unopened QH. */
static void QhIdle(EQH *q, BOOLEAN ResetToggle)
{
    volatile ULONG *qh = q->Qh;
    ULONG tog = ResetToggle ? 0 : (qh[6] & TOK_TOGGLE);
    int i;

    qh[3] = 0;
    qh[4] = LINK_T;
    qh[5] = LINK_T;
    for (i = 7; i < 17; i++) {
        qh[i] = 0;
    }
    for (i = 0; i < q->NTd; i++) {
        ((volatile ULONG *)q->Td[i])[2] = 0;
    }
    if (q->Pipe->Type != USB_EP_CONTROL) {
        volatile ULONG *dummy = q->Td[0];

        q->Dummy = 0;
        q->FreeN = q->NTd - 1;
        for (i = 1; i < q->NTd; ++i) {
            q->Free[q->NTd - 1 - i] = (UCHAR)i;
        }
        q->Depth = q->Stopped = q->RefreshOwed = 0;
        /* An empty queue can be refilled before the missing report gets
           a table slot. Keep its overlay halted until the TT is serviced. */
        if (q->TtPaused == EHCI_TT_RETRY) {
            tog |= TOK_HALTED;
        } else {
            q->TtPaused = 0;
        }
        q->ProbeCurrent = 0;
        dummy[0] = dummy[1] = LINK_T;
        dummy[2] = TOK_HALTED;
        qh[4] = q->TdPhys[q->Dummy];
        HsOrder();
    }
    qh[6] = tog;
}

static void QhSetEndpoint(EQH *q, USB_PIPE *p)
{
    USB_DEV *d = p->Dev;
    ULONG eps;
    ULONG ch;
    ULONG caps;

    switch (d->Speed) {
    case USB_SPEED_LOW:  eps = 1; break;
    case USB_SPEED_HIGH: eps = 2; break;
    default:             eps = 0; break;
    }
    ch = d->Address | ((ULONG)p->Endpoint << 8) | (eps << 12) | ((ULONG)p->MaxPacket << 16);
    if (p->Type == USB_EP_CONTROL) {
        ch |= 1UL << 14;
        if (eps != 2) {
            ch |= 1UL << 27;
        }
    }
    if (!q->Periodic && eps == 2) {
        ch |= 4UL << 28;
    }
    caps = 1UL << 30;
    if (eps != 2 && d->TtHub != NULL) {
        caps |= ((ULONG)d->TtHub->Address << 16) | ((ULONG)d->TtPort << 23);
    }
    if (q->Periodic) {
        /* the S-mask of its placement (record 0021, section 3); a
           high-speed endpoint's transactions per microframe, 1 to 3, from
           wMaxPacketSize bits 12:11 (USB_PIPE.Mult; EHCI 1.0, section 3.6.2,
           Mult; record 0021, question 4) */
        caps |= q->Smask;
        if (eps == 2 && p->Mult >= 2 && p->Mult <= 3) {
            caps = (caps & ~(3UL << 30)) | ((ULONG)p->Mult << 30);
        }
        if (eps != 2) {
            /* the complete-splits of its placement (record 0022, section
               3.3) */
            caps |= (ULONG)q->Split.Cmask << 8;
        }
    }
    q->Qh[1] = ch;
    q->Qh[2] = caps;
}

/* ------------------------------------------------------------------ */
/* Controller                                                           */
/* ------------------------------------------------------------------ */

/* A counted transfer has already been checked by HsPciWrite. On a bus
   that cannot report its count, verify the supplied mask. Preserve the
   host status so that an outstanding ownership write can be tracked.
   Work context, no lock held. */
static RDCU_STATUS EhciPciWrite(USB_HC *Hc, ULONG Off, ULONG Value, int Size,
                            ULONG Mask, ULONG Expected)
{
    RDCU_STATUS status = HsPciWrite(Hc, Off, Value, Size);
    ULONG readback;
    ULONG unreadable = (Size == 1) ? 0xFFUL : (Size == 2) ? 0xFFFFUL : 0xFFFFFFFFUL;

    if (status != RDCU_E_PCI_UNCOUNTED) {
        return status;
    }
    readback = HsPciRead(Hc, Off, Size);
    return (readback != unreadable && (readback & Mask) == Expected) ?
           RDCU_OK : RDCU_E_IO;
}

/* Work context, no lock held. A missing function, cancelled wait or
   failed legacy write ends the takeover. Gone distinguishes a failed
   register read from cancellation (records 0042 and 0086). */
#define EHCI_HANDOFF_MS      1000
#define EHCI_HANDOFF_CAPS      16
#define EHCI_HANDOFF_STEP_MS   10

static int EhciHandoff(EHC *e, BOOLEAN *Gone)
{
    USB_HC *hc = e->Hc;
    ULONG off = (e->HccParams >> 8) & 0xFF;
    int guard = 0;
    BOOLEAN acquired = FALSE;

    *Gone = FALSE;
    hc->Bios.Acquired = 0;
    while (off >= 0x40 && guard++ < EHCI_HANDOFF_CAPS) {
        ULONG cap, leg;

        if (RdcuSvcWaitCancelled(hc->Host) != RDCU_CANCEL_NONE) {
            return HsAbandon(hc);
        }
        cap = HsPciRead(hc, off, 4);
        if (cap == 0xFFFFFFFFUL) {
            goto gone;
        }
        if ((cap & 0xFF) == 1) {
            RDCU_STATUS status;

            /* what the firmware had when first found: BIOS Owned set
               (design record 0043, section 3); Noted set with it, so that
               a take-over ended below by a read of all ones does not leave
               Saved open to a later start (question 361) */
            if (!hc->Bios.Noted) {
                hc->Bios.Saved = (UCHAR)((cap & (1UL << 16)) ? 1 : 0);
                hc->Bios.Noted = 1;
            }
            /* A failed or timed-out write can still set OS Owned.
               Keep the obligation until a hand-back can clear it. */
            hc->Bios.Owed = 1;
            status = EhciPciWrite(hc, off + 3, 1, 1, 1, 1);
            /* BUSY did not submit this write. An earlier assertion may
               still be outstanding, but a pending chip fix is not one. */
            if (status != RDCU_E_BUSY) {
                e->OsOwnedPending = status == RDCU_E_TIMEOUT;
            } else if (!(cap & (1UL << 24))) {
                /* This blocked assertion cannot replace the ownership
                   already lost since the earlier start. */
                e->OsOwnedSeen = FALSE;
            }
            if (status != RDCU_OK) {
                return USB_ERR_IO;
            }
            e->OsOwnedSeen = TRUE;
            if (cap & (1UL << 16)) {
                ULONG start = OsTimeMs();
                HS_WAIT_BOUND bound;
                HS_SEEN seen;
                ULONG now;
                ULONG probe_stalls = hc->StartPollStallUs == 0 ? 2 : 1;
                int count;

                HsWaitBoundInit(&bound, EHCI_HANDOFF_MS, EHCI_HANDOFF_STEP_MS, start);
                HsSeenStart(&seen, start);
                for (;;) {
                    if (RdcuSvcWaitCancelled(hc->Host) != RDCU_CANCEL_NONE)
                        return HsAbandon(hc);
                    cap = HsPciRead(hc, off, 4);
                    if (cap == 0xFFFFFFFFUL) {
                        goto gone;
                    }
                    now = OsTimeMs();
                    if (!(cap & (1UL << 16)) || HsSeenMs(&seen, now, EHCI_HANDOFF_MS) >= EHCI_HANDOFF_MS) {
                        break;
                    }
                    count = HsWaitBoundSpent(&bound, now, probe_stalls, "ehci.bios.poll.cap");
                    if (count == HS_WAIT_SPENT)
                        break;
                    if (count == HS_WAIT_PROBE) {
                        if (probe_stalls == 2)
                            HsSleepB(hc, 1, return HsAbandon(hc));
                        continue;
                    }
                    /* class B (design record 0056, section 4): the cancel
                       word ends the take-over, nothing more written, its
                       answer returned to the caller */
                    HsSleepB(hc, EHCI_HANDOFF_STEP_MS, return HsAbandon(hc));
                }
                if (cap & (1UL << 16)) {
                    /* Some firmware reasserts BIOS Owned after a forced clear. */

                    UsbLog(LOG_ERR, "ehci: BIOS did not release controller, forcing\n");
                    status = HsPciWrite(hc, off + 2, 0, 1);
                    if (status == RDCU_E_PCI_UNCOUNTED) {
                        if (HsPciRead(hc, off + 2, 1) & 1) {
                            UsbLog(LOG_ERR, "ehci: forced BIOS Owned clear not confirmed\n");
                        }
                    } else if (status != RDCU_OK) {
                        return USB_ERR_IO;
                    }
                } else {
                    UsbLog(LOG_INFO, "ehci: BIOS handoff done\n");
                }
            }
            /* USBLEGCTLSTS (EHCI 1.0, section 2.1.8): every SMI enable
               cleared but SMI on OS Ownership Enable (bit 13), kept as the
               BIOS set it, so that clearing OS Owned at a hand-back raises
               the SMI on which the BIOS takes the controller back (section
               5.1); the R/WC status bits 31:29 written one, which clears
               them, so that one left set does not raise it again (record
               0017) */
            leg = HsPciRead(hc, off + 4, 4);
            if (leg == 0xFFFFFFFFUL) {
                goto gone;
            }
            leg &= LEGCTL_SMI_OS_OWN_EN;
            if (EhciPciWrite(hc, off + 4, leg | LEGCTL_SMI_STATUS, 4,
                             LEGCTL_SMI_ENABLES, leg) != RDCU_OK) {
                return USB_ERR_IO;
            }
            acquired = TRUE;
        }
        off = (cap >> 8) & 0xFF;
    }
    hc->Bios.Noted = 1;
    hc->Bios.Acquired = acquired;
    return USB_OK;
gone:
    *Gone = TRUE;
    return USB_ERR_NODEV;
}

static int QhAlloc(USB_HC *Hc, EQH *q, int NTd)
{
    int i;

    q->Qh = (ULONG *)HsDmaAlloc(Hc, QH_SIZE, &q->QhPhys);
    if (q->Qh == NULL) {
        return USB_ERR_NOMEM;
    }
    for (i = 0; i < NTd; i++) {
        q->Td[i] = (ULONG *)HsDmaAlloc(Hc, TD_SIZE, &q->TdPhys[i]);
        if (q->Td[i] == NULL) {
            /* the qTDs taken so far counted, so that the caller's QhFree
               gives them back (record 0003, EHCI; roadmap task 3.4) */
            q->NTd = (UCHAR)i;
            return USB_ERR_NOMEM;
        }
    }
    q->NTd = (UCHAR)NTd;
    q->Qh[4] = LINK_T;
    q->Qh[5] = LINK_T;
    return USB_OK;
}

static void QhFree(USB_HC *Hc, EQH *q)
{
    int i;

    for (i = 0; i < q->NTd; i++) {
        HsDmaFree(Hc, q->Td[i], TD_SIZE);
    }
    HsDmaFree(Hc, q->Qh, QH_SIZE);
}

/*
 * A QH whose unlink was not proven (QhUnlink FALSE): the controller may
 * still hold a cached pointer to it and execute its qTDs, so neither may be
 * disturbed (EHCI 1.0, section 4.8.2). The QH goes on the controller's kept
 * list, out of the pool, until its halt is seen (EhciRelease) or for the
 * rest of the run (DmaKept); the pipe is left with no QH, so its later
 * transfers fail until it is opened again. On a controller not marked
 * removed, the pipe's transfers that gave the controller client pages are
 * taken off the pipe and held, their callbacks not run, until the halt
 * (EndHeld); the others are left for the caller to end (record 0016).
 * Worker context, no lock held.
 */
static void QhKeep(EHC *e, EQH *q)
{
    USB_PIPE *p = q->Pipe;
    USB_XFER **link = &p->Cur;
    OS_IRQL irql;
    ULONG held = 0;
    USB_HC *hc = e->Hc;

    /* a controller marked removed is fenced before its transfers end as
       aborted: the host turns its bus mastering off, once; a host that
       cannot leaves its transfers on client pages held, as for a doorbell
       not answered (record 0018) */
    if (hc->Removed && e->Fence == 0) {
        if (HsBusMasterOff(hc)) {
            e->Fence = 1;
            UsbLog(LOG_ERR, "ehci: removed; bus mastering turned off\n");
        } else {
            e->Fence = 2;
            UsbLog(LOG_ERR, "ehci: removed; bus mastering could not be turned off, its transfers on client pages held\n");
        }
    }
    irql = HsLock(e->Hc);
    if (!hc->Removed || e->Fence == 2) {
        p->Tail = NULL;
        while (*link != NULL) {
            USB_XFER *x = *link;
            if (x->Busy && x->Pfn != NULL) {
                *link = x->QNext;
                /* a client's request held kept, off its outstanding list
                   and told once (record 0038; design record 0056, step
                   7); only the core's own wait on Held */
                x->QNext = NULL;
                if (UsbXferHold(hc, x)) {
                    held++;
                    continue;
                }
                x->QNext = e->Held;
                e->Held = x;
                held++;
            } else {
                p->Tail = x;
                link = &x->QNext;
            }
        }
    }
    q->Next = e->Kept;
    e->Kept = q;
    p->HcPriv = NULL;
    HsUnlock(e->Hc, irql);
    if (!e->Hc->Removed) {
        UsbLog(LOG_ERR, "ehci: no answer to the doorbell; a queue head and %u transfer(s) on client pages kept until the halt\n", held);
    }
}

/*
 * The halt is seen: each held transfer ends as aborted, its callback run by
 * the next UsbPollAll. Its pipe may be gone by now, so the shared layer is
 * not given it (record 0016). Work context, no lock held.
 */
static ULONG EndHeldLocked(EHC *e)
{
    ULONG n = 0;

    while (e->Held != NULL) {
        USB_XFER *x = e->Held;
        USB_PIPE *p = x->Pipe;
        e->Held = x->QNext;
        x->QNext = NULL;
        x->Pipe = NULL;
        UsbXferDone(x, USB_ERR_ABORTED, 0);
        x->Pipe = p;
        n++;
    }
    return n;
}

/* EndHeldLocked with the lock taken; the suspend calls the other in its
   own hold (design record 0042, section 5.1) */
static ULONG EndHeld(EHC *e)
{
    OS_IRQL irql;
    ULONG n;

    irql = HsLock(e->Hc);
    n = EndHeldLocked(e);
    HsUnlock(e->Hc, irql);
    return n;
}

#define EHCI_START_HALT_MS 50

/*
 * Clears Run/Stop and both schedule enables. HCHalted must follow within
 * 16 microframes (EHCI 1.0, section 2.3.1). The start can park. Stop and
 * cleanup stall until their bound even with the cancel word set.
 * Work context, no lock held.
 */
static int EhciHalt(EHC *e, BOOLEAN start)
{
    ULONG cmd = OpRd(e, EOP_USBCMD);

    if (cmd == 0xFFFFFFFF) {
        return USB_ERR_NODEV;
    }
    /* A reset still in flight already owns USBCMD. */
    if (!(cmd & CMD_HCRESET)) {
        OpWr(e, EOP_USBCMD, cmd & ~(CMD_RS | CMD_PSE | CMD_ASE));
    }
    if (start) {
        int r = WaitOpSleep(e, EOP_USBSTS, STS_HALTED, STS_HALTED, EHCI_START_HALT_MS);
        return r == RDCU_E_TIMEOUT ? USB_ERR_IO : r;
    }
    return WaitOp(e, EOP_USBSTS, STS_HALTED, STS_HALTED, EHCI_START_HALT_MS) ?
           USB_OK : USB_ERR_IO;
}

/*
 * Whether X is on Held (UsbXferRetained; design record 0036): taken off its
 * pipe by QhKeep, after a doorbell not answered or on a removed controller
 * the host could not fence, or by FailPipe, on a failed controller whose
 * halt was not seen; ended only once the halt is seen (EndHeld, EhciFail),
 * never returned to its pipe. Priv is read under the lock, which
 * EhciRelease holds to clear it before it frees anything, so a released
 * controller answers FALSE. Lock held; walks Held, waits for nothing.
 */
static BOOLEAN EhciRetained(USB_HC *Hc, USB_XFER *X)
{
    EHC *e = EHCP(Hc);
    USB_XFER *h;

    if (e == NULL) {
        return FALSE;
    }
    for (h = e->Held; h != NULL; h = h->QNext) {
        if (h == X) {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * Chip fixes from WINUSB 1.2 (src/core/usb.c, usb_quirks), the SB700's
 * condition joined with the SMBus revisions Linux names for the same
 * fault, made at every start before anything is written to the controller
 * (design record 0020, section 3.2 and question 1).
 * They set bits in configuration space, which HCRESET leaves as they are
 * (EHCI 1.0, section 2.3.1); offsets 4Bh and 53h are the device's own
 * (section 2.1, Table 2-2), and what the bits do is WINUSB's word, not read
 * in a datasheet. Any other controller: nothing read or written. Work
 * context, no lock held.
 */
/* the contract build: given its controller, for the settings it latched
   and the host's read of another function (design record 0056, section
   6.2 and step 2d's table) */
static UCHAR EhciSmbusRev(USB_HC *Hc)
{
    ULONG given = HsGetConfig(Hc, RDCU_SET_AMD_SMBUS_REV, "RdcUsbAmdSmbusRev", 0xFFFFFFFFUL);
    ULONG maxBus;
    ULONG bus, dev, fn;

    /* a host that keeps functions from the core, as a Plug and Play host
       does, may answer the SMBus function's revision itself, 0 for none,
       so that no scan is made (design record 0040, section 3); any value
       above FFh is not an answer, and the scan below is the fallback, so
       a host that does not know the name sees no change */
    if (given <= 0xFF) {
        UsbLog(LOG_INFO, "ehci: SMBus revision %02x given by the host\n", given);
        return (UCHAR)given;
    }
    maxBus = HsGetConfig(Hc, RDCU_SET_MAX_PCI_BUS, "RdcUsbMaxPciBus", 255);

    /* WINUSB looks in its list of functions; the core has none at the
       start, so it scans as discovery does. A function the host keeps reads
       OS_PCI_ID_HIDDEN and is passed over; its header type is answered
       truly (usbos.h) */
    for (bus = 0; bus <= maxBus; bus++) {
        for (dev = 0; dev < 32; dev++) {
            for (fn = 0; fn < 8; fn++) {
                ULONG id = HsPciReadAt(Hc, (UCHAR)bus, (UCHAR)dev, (UCHAR)fn, 0, 4);
                if (id == 0x43851002UL) {
                    return (UCHAR)HsPciReadAt(Hc, (UCHAR)bus, (UCHAR)dev, (UCHAR)fn, 8, 1);
                }
                if (fn == 0 && (id == 0xFFFFFFFFUL || id == 0 ||
                                !(HsPciReadAt(Hc, (UCHAR)bus, (UCHAR)dev, 0, 0x0E, 1) & 0x80))) {
                    break;
                }
            }
        }
    }
    return 0;
}

/* Work context, no lock held. The quirks are best effort (record 0086). */
static void EhciChipFixes(USB_HC *Hc)
{
    UCHAR v;
    UCHAR rev;
    BOOLEAN sb = FALSE;

    /* ATI/AMD SB600 and SB700: "EHCI stops responding unless "disable
       async park" is set". WINUSB fixes every 1002:4386, and a 1002:4396
       whose SMBus function reads revision 3Bh; Linux's test of the same
       fault takes an SMBus revision of 10h-1Fh (an SB600) or 3Ah-3Bh (an
       early SB700). Both are fixed (record 0020, question 1): a
       controller that needs the bit and lacks it stops responding, one
       that has it needlessly loses at most some throughput. Written also
       when already set, as WINUSB writes it */
    if (Hc->VendorId == 0x1002 && Hc->DeviceId == 0x4386) {
        sb = TRUE;
    } else if (Hc->VendorId == 0x1002 && Hc->DeviceId == 0x4396) {
        /* found at the start and kept, so that the resume makes the fix
           again asking nothing and scanning nothing: the SMBus function's
           revision is its silicon's (design record 0042, section 5.3) */
        EHC *e = EHCP(Hc);
        if (e != NULL && e->SmbusRevRead) {
            rev = e->SmbusRev;
        } else {
            rev = EhciSmbusRev(Hc);
            if (e != NULL) {
                e->SmbusRev = rev;
                e->SmbusRevRead = 1;
            }
        }
        sb = (BOOLEAN)((rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B);
    }
    if (sb) {
        v = (UCHAR)HsPciRead(Hc, 0x53, 1);
        if (EhciPciWrite(Hc, 0x53, (ULONG)(v | 0x08), 1, 0x08, 0x08) == RDCU_OK) {
            UsbLog(LOG_INFO, "ehci: AMD SB600/SB700 fix, configuration 53h bit 3 set (was %02x)\n", v);
        } else {
            UsbLog(LOG_ERR, "ehci: AMD SB600/SB700 fix, configuration 53h write failed\n");
        }
    }
    /* VIA VT6212, revision 6xh: "no async schedule park" */
    if (Hc->VendorId == 0x1106 && Hc->DeviceId == 0x3104 &&
        (HsPciRead(Hc, 8, 1) & 0xF0) == 0x60) {
        v = (UCHAR)HsPciRead(Hc, 0x4B, 1);
        if (v & 0x20) {
            UsbLog(LOG_INFO, "ehci: VIA VT6212 fix, configuration 4Bh bit 5 already set (%02x)\n", v);
        } else if (EhciPciWrite(Hc, 0x4B, (ULONG)(v | 0x20), 1, 0x20, 0x20) == RDCU_OK) {
            UsbLog(LOG_INFO, "ehci: VIA VT6212 fix, configuration 4Bh bit 5 set (was %02x)\n", v);
        } else {
            UsbLog(LOG_ERR, "ehci: VIA VT6212 fix, configuration 4Bh write failed\n");
        }
    }
}

/* Keep the high byte outside the write when the core also writes
   Interrupt Disable separately. Work context, no lock held. */
static RDCU_STATUS EhciWriteCommandLow(USB_HC *Hc, ULONG Value, ULONG Mask)
{
    if (Hc->IrqCommand.Owned) {
        return EhciPciWrite(Hc, 4, Value & 0xFF, 1, Mask, Value & Mask);
    }
    return EhciPciWrite(Hc, 4, Value, 2, Mask, Value & Mask);
}

/*
 * PCI bus mastering (bit 2 of the Command register, offset 04h, PCI Local
 * Bus 2.x) turned on or off by a read-modify-write of that register; one
 * that reads all ones (the function gone) is not written. The start turns
 * it off once the core owns the controller (after any firmware hand-off,
 * whose schedule needs it until then) and on only after the halt, before
 * the reset; a start that fails after that turns it off again (design record
 * 0018, section 8). Work context, no lock held.
 */
static void EhciBusMaster(USB_HC *Hc, BOOLEAN On)
{
    ULONG c = UsbIrqReadCommand(Hc);
    ULONG want = On ? 0x0004UL : 0;

    if (c != 0xFFFF &&
        EhciWriteCommandLow(Hc, (c & ~4UL) | want, 4) != RDCU_OK) {
        UsbLog(LOG_ERR, "ehci: PCI Command bus-master %s write failed\n",
               On ? "enable" : "disable");
    }
}

/* EHC's row of section 5.6's inventory (design record 0056): what each
   start resets, field by field, never the whole state; Hc and IsoFirst's
   memory are kept, its content reset; Started is not in it (the start's).
   The lists are empty and CtlWriters and RegUsers 0 by then, the release
   having run. Lock held: the row and the started word are written in one
   hold; the five words the halt, the handler, the suspend and the resume
   write by exchange or atomic add (HostHalt, RegUsers, Asleep, CtlWriters,
   FatalWord) are written by exchange too (sections 5.4 and 5.7) */
static void EhciStartReset(EHC *e)
{
    (void)RdcuSvcAtomicXchg(&e->HostHalt, 0);
    (void)RdcuSvcAtomicXchg(&e->RegUsers, 0);
    (void)RdcuSvcAtomicXchg(&e->Asleep, 0);
    (void)RdcuSvcAtomicXchg(&e->CtlWriters, 0);
    (void)RdcuSvcAtomicXchg(&e->FatalWord, 0);
    e->Cap = NULL;
    e->Op = NULL;
    e->HcsParams = 0;
    e->HccParams = 0;
    e->Frames = NULL;
    e->FramesPhys = 0;
    UsbMemSet(&e->AsyncHead, 0, sizeof(e->AsyncHead));
    UsbMemSet(&e->IntHead, 0, sizeof(e->IntHead));
    UsbMemSet(e->Tree, 0, sizeof(e->Tree));
    UsbMemSet(e->TreePhys, 0, sizeof(e->TreePhys));
    UsbMemSet(e->TreeFirst, 0, sizeof(e->TreeFirst));
    UsbMemSet(e->Load, 0, sizeof(e->Load));
    e->IrqEnable = 0;
    e->IrqResumed = FALSE;
    (void)RdcuSvcAtomicXchg(&e->IrqAdvance, 0);
    e->HasCompanions = FALSE;
    e->PortsTaken = FALSE;
    e->Fatal = 0;
    UsbMemSet(e->IsoFirst, 0, 1024 * sizeof(ULONG *));
    e->UfExt = 0;
    e->IsoQueueMs = 0;
    e->IsoList = NULL;
    e->Kept = NULL;
    e->Held = NULL;
    e->Fence = 0;
    e->BmeOn = 0;
    e->Tts = NULL;
    e->Suspending = 0;
    e->SmbusRevRead = 0;
    e->SmbusRev = 0;
    e->SuspendAt = 0;
    e->IrqBuilt = FALSE;
    e->StopTd = NULL;
    e->StopTdPhys = 0;
    e->CoreHalt = 0;
    e->StepFail = RDCU_OK;
    e->HandoffResult = 0;
}

#define EHCI_START_RESET_MS   250
#define EHCI_START_RESET_STALLS 50      /* of 10 us, with the lock held */
#define EHCI_START_RUN_MS     100
#define EHCI_CONFIG_SETTLE_MS   5
#define EHCI_PORT_POWER_MS     20

/* Work context, no lock on entry. The three register waits can park. */
static int EhciStartUp(USB_HC *Hc)
{
    EHC *e;
    ULONG i;
    ULONG ports;
    BOOLEAN gone;
    OS_IRQL irql;
    int r;

    /* each start reports afresh; what is owed stays (design record 0043,
       section 3) */
    Hc->Bios.Acquired = 0;
    Hc->Bios.Returned = 0;
    Hc->Bios.Outcome = 0;
    /* made at the create: EHC's row of the inventory reset field by field,
       Hc and IsoFirst's memory kept, the marks with them before the first
       register write; the row and the started word in one hold of the lock
       (design record 0056, sections 5.6 and 5.7; question 1184) */
    e = (EHC *)Hc->Priv;
    {
        irql = HsLock(Hc);
        EhciStartReset(e);
        e->Started = 1;
        HsUnlock(Hc, irql);
    }
    e->Cap = Hc->Mmio;
    e->Op = e->Cap + MmioRd8(e->Cap);
    e->HcsParams = MmioRd32(e->Cap + 4);
    e->HccParams = MmioRd32(e->Cap + 8);
    /* the setting decides only the descriptors' interrupt-on-completion
       bits; the start enables nothing, whatever it says, and the mode is
       live only once the host's handler is connected and the switch made
       (design record 0052, section 3) */
    /* Work context, no lock held on entry. The start mode decides
       which descriptors can raise causes once delivery is enabled. */
    e->IrqBuilt = (BOOLEAN)(Hc->IrqMode != RDCU_IRQ_NONE);
    e->IrqEnable = 0;
    if (e->HcsParams == 0xFFFFFFFF) {
        return USB_ERR_NODEV;
    }
    e->HasCompanions = (BOOLEAN)(((e->HcsParams >> 12) & 0xF) != 0);

    /* three chips' configuration bits, before the controller is touched */
    EhciChipFixes(Hc);

    e->HandoffResult = EhciHandoff(e, &gone);
    if (e->HandoffResult != USB_OK) {
        if (gone) {
            UsbLog(LOG_ERR, "ehci: controller gone at the hand-off\n");
        } else if (e->HandoffResult == USB_ERR_IO) {
            UsbLog(LOG_ERR, "ehci: PCI write failed at the hand-off\n");
        }
        return e->HandoffResult;
    }

    OpWr(e, EOP_USBINTR, 0);
    /* HCRESET is never written to a controller that runs: "Software should
       not set this bit to a one when the HCHalted bit in the USBSTS
       register is a zero" (EHCI 1.0, section 2.3.1). One the firmware left
       running that does not halt is not reset and is marked kept, since it
       may still master memory; all ones is a controller gone (record 0016,
       section 9) */
    {
        ULONG sts = OpRd(e, EOP_USBSTS);

        if (sts == 0xFFFFFFFF) {
            UsbLog(LOG_ERR, "ehci: controller gone at the start (status %08x)\n", sts);
            return USB_ERR_NODEV;
        }
        if (!(sts & STS_HALTED)) {
            r = EhciHalt(e, TRUE);
            if (r != USB_OK) {
                EhciBusMaster(Hc, FALSE);
                if (r == USB_ERR_IO) {
                    Hc->DmaKept = 1;
                }
                UsbLog(LOG_ERR, "ehci: running as found (status %08x), did not halt; not reset, its memory kept\n", sts);
                return r;
            }
            UsbLog(LOG_INFO, "ehci: running as found (status %08x), halted\n", sts);
        }
    }
    /* the controller the core's and halted (its halt written, seen or
       not): bus mastering off until the reset, so that what is left of the
       firmware's schedule is not reached; cut only after the halt, since a
       controller whose bus mastering goes off mid-schedule may report a
       system error (EhciBusMaster) */
    EhciBusMaster(Hc, FALSE);
    /* the host's step after the firmware's hand-off and before the core's
       reset (design record 0056, section 6.4); the controller halted, its
       bus mastering off */
    e->StepFail = RdcuSvcCtlStep(Hc->Host, RDCU_STEP_BEFORE_RESET);
    if (e->StepFail != RDCU_OK) {
        return USB_ERR_IO;
    }
    /* the schedules' memory first, so that nothing slow is left for after
       the reset */
    e->StopTd = (ULONG *)HsDmaAlloc(Hc, TD_SIZE, &e->StopTdPhys);
    if (e->StopTd == NULL) {
        return USB_ERR_NOMEM;
    }
    e->StopTd[0] = LINK_T;
    e->StopTd[1] = LINK_T;
    e->StopTd[2] = 0;                       /* not active */
    e->Frames = (ULONG *)HsDmaAlloc(Hc, EHCI_FRAME_BYTES, &e->FramesPhys);
    if (e->Frames == NULL || e->IsoFirst == NULL || QhAlloc(Hc, &e->AsyncHead, 0) != USB_OK) {
        return USB_ERR_NOMEM;
    }
    e->AsyncHead.Qh[0] = e->AsyncHead.QhPhys | LINK_QH;
    e->AsyncHead.Qh[1] = (1UL << 15) | (2UL << 12);
    e->AsyncHead.Qh[2] = 1UL << 30;
    e->AsyncHead.Qh[6] = TOK_HALTED;
    e->IntHead.Periodic = 1;
    /* the interrupt part: a static tree of 63 queue heads with their
       overlay halted, so that the controller performs no transaction for
       them and follows the horizontal link (EHCI 1.0, section 3.6.3), each
       with S-mask 01h, since a zero S-mask in the periodic schedule has
       undefined results (sections 3.6.2 and 4.10.7; record 0021, question
       3); each node links to its parent, the node of period one ends the
       periodic list, and frame list entry i points at leaf i mod 32
       (section 4.6, Figure 4-8; record 0021, section 2, A) */
    for (i = 0; i < USB_SCHED_NODES; i++) {
        e->Tree[i] = (ULONG *)HsDmaAlloc(Hc, QH_SIZE, &e->TreePhys[i]);
        if (e->Tree[i] == NULL) {
            return USB_ERR_NOMEM;
        }
        e->Tree[i][1] = (2UL << 12);
        e->Tree[i][2] = (1UL << 30) | 0x01;
        e->Tree[i][4] = LINK_T;
        e->Tree[i][5] = LINK_T;
        e->Tree[i][6] = TOK_HALTED;
    }
    for (i = 0; i < USB_SCHED_NODES; i++) {
        e->Tree[i][0] = (i == 0) ? LINK_T : (e->TreePhys[UsbSchedParent(i)] | LINK_QH);
    }
    for (i = 0; i < 1024; i++) {
        e->Frames[i] = e->TreePhys[UsbSchedLeaf(i)] | LINK_QH;
    }

    /* that took a while: nothing more of a start cancelled meanwhile, nor of
       a controller gone */
    i = OpRd(e, EOP_USBSTS);
    if (i == 0xFFFFFFFF || !(i & STS_HALTED)) {
        UsbLog(LOG_ERR, "ehci: gone or running before the reset (status %08x)\n", i);
        return i == 0xFFFFFFFF ? USB_ERR_NODEV : USB_ERR_IO;
    }
    /* bus mastering on only now, the controller seen halted since before it
       went off (EhciBusMaster): it reaches nothing of an earlier schedule */
    EhciBusMaster(Hc, TRUE);
    e->BmeOn = 1;
    if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
        return HsAbandon(Hc);
    }

    /* The reset routes every port to the companions, CONFIGFLAG takes them
       (EHCI 1.0, sections 2.3.8 and 4.2). Another driver that runs the
       companions can see a connect change at the reset, and its hub driver
       then starts to reset the port. Ports taken in the middle of that can
       leave a device not set up, and no wait here is short enough to rely
       on: so the reset, the lists, the run and the ports are one hold of
       the lock, in which no other thread runs. A reset that takes longer
       than the bound is waited for outside it, as before. */
    irql = HsLock(Hc);
    i = OpRd(e, EOP_USBSTS);
    if (i == 0xFFFFFFFF || !(i & STS_HALTED)) {
        HsUnlock(Hc, irql);
        UsbLog(LOG_ERR, "ehci: not halted or gone at the reset (status %08x)\n", i);
        if (i == 0xFFFFFFFF) {
            return USB_ERR_NODEV;
        }
        /* it runs what it was given before: its bus mastering off again */
        EhciBusMaster(Hc, FALSE);
        return USB_ERR_IO;
    }
    OpWr(e, EOP_USBCMD, CMD_HCRESET);
    for (i = 0; i < EHCI_START_RESET_STALLS && i < Hc->StartPollStallUs / 10 && (OpRd(e, EOP_USBCMD) & CMD_HCRESET); i++) {
        OsStallUs(10);
    }
    if (OpRd(e, EOP_USBCMD) & CMD_HCRESET) {
        HsUnlock(Hc, irql);
        r = WaitOpSleep(e, EOP_USBCMD, CMD_HCRESET, 0, EHCI_START_RESET_MS);
        if (r != USB_OK) {
            UsbLog(LOG_ERR, "ehci: reset failed\n");
            /* it may not end halted: its bus mastering off again here */
            EhciBusMaster(Hc, FALSE);
            return r == RDCU_E_TIMEOUT ? USB_ERR_IO : r;
        }
        irql = HsLock(Hc);
    }
    if (e->HccParams & 1) {
        OpWr(e, EOP_CTRLDSSEGMENT, 0);
    }
    OpWr(e, EOP_PERIODICBASE, e->FramesPhys);
    OpWr(e, EOP_ASYNCLISTADDR, e->AsyncHead.QhPhys);
    OpWr(e, EOP_USBSTS, STS_ACK_MASK);
    OpWr(e, EOP_USBINTR, 0);
    OpWr(e, EOP_USBCMD, CMD_RS | CMD_PSE | CMD_ASE | CMD_ITC_1UF);
    e->PortsTaken = TRUE;
    OpWr(e, EOP_CONFIGFLAG, 1);
    HsUnlock(Hc, irql);

    r = WaitOpSleep(e, EOP_USBSTS, STS_HALTED, 0, EHCI_START_RUN_MS);
    if (r != USB_OK) {
        UsbLog(LOG_ERR, "ehci: controller did not start\n");
        return r == RDCU_E_TIMEOUT ? USB_ERR_IO : r;
    }
    /* The host's step after the masked start. Failed start cleanup
       proves the halt before it can turn off bus mastering. */
    e->StepFail = RdcuSvcCtlStep(Hc->Host, RDCU_STEP_BEFORE_ENABLE);
    if (e->StepFail != RDCU_OK) {
        return USB_ERR_IO;
    }
    HsSleepB(Hc, EHCI_CONFIG_SETTLE_MS, return HsAbandon(Hc));

    ports = e->HcsParams & 0xF;
    if (ports > USB_MAX_PORTS) {
        ports = USB_MAX_PORTS;
    }
    Hc->NumPorts = (UCHAR)ports;
    Hc->MaxXfer = 0x10000;
    Hc->SgMax = 0x100000;
    Hc->IsoOk = 1;
    /* the most packets of one isochronous transfer, and the least its ring
       holds queued (record 0063, section 5) */
    Hc->IsoMaxPackets = EISO_DESC;
    if (e->HcsParams & 0x10) {
        for (i = 1; i <= ports; i++) {
            ULONG sc = OpRd(e, EOP_PORTSC(i));
            if (!(sc & PORT_PP)) {
                OpWr(e, EOP_PORTSC(i), (sc & ~PORT_RWC) | PORT_PP);
            }
        }
        HsSleepB(Hc, EHCI_PORT_POWER_MS, return HsAbandon(Hc));
    }
    Hc->Running = 1;
    UsbLog(LOG_INFO, "ehci: %u ports, %u companion controller(s)\n", ports, (e->HcsParams >> 12) & 0xF);
    return USB_OK;
}

/* Work context, no lock. Route: the ports go back to the companions once the
   halt is seen. */
static void EhciStopCore(USB_HC *Hc, BOOLEAN route)
{
    EHC *e = EHCP(Hc);

    if (e == NULL) {
        return;
    }
    /* a controller marked removed is not touched again (record 0012); its
       halt cannot be read, so its memory is kept, as is that of a
       controller whose halt is not seen (record 0016) */
    if (Hc->Removed) {
        Hc->DmaKept = 1;
        UsbLog(LOG_ERR, "ehci: removed at the stop; its memory kept\n");
    } else if (EhciHalt(e, FALSE) == USB_OK) {
        ULONG n;
        /* CONFIGFLAG 0 routes every port to the companions (EHCI 1.0,
           sections 2.3.8 and 4.2). A controller with none (HCSPARAMS N_CC
           0) has nowhere to route them, so the flag stays 1 and its ports
           with it (design record 0040, section 2). That does not keep them
           served: halted, the controller runs no schedule, and its devices
           are served again only at its next start */
        if (route && e->HasCompanions) {
            OpWr(e, EOP_CONFIGFLAG, 0);
        } else if (route) {
            UsbLog(LOG_INFO, "ehci: halted with no companion controller; CONFIGFLAG kept at 1, its ports unserved until the next start\n");
        }
        n = EndHeld(e);
        if (n != 0) {
            UsbLog(LOG_ERR, "ehci: halted; %u held transfer(s) ended\n", n);
        }
    } else {
        Hc->DmaKept = 1;
        UsbLog(LOG_ERR, "ehci: did not halt at the stop (status %08x); its memory kept\n", OpRd(e, EOP_USBSTS));
    }
    Hc->Running = 0;
}

/* Work context, no lock on entry. */
static void EhciStop(USB_HC *Hc)
{
    EhciStopCore(Hc, TRUE);
}

/* ------------------------------------------------------------------ */
/* Root ports                                                           */
/* ------------------------------------------------------------------ */

static ULONG EhciPortStatus(USB_HC *Hc, int Port)
{
    EHC *e = EHCP(Hc);
    ULONG sc;
    ULONG ps = 0;

    /* a controller marked removed has no port, whatever its registers read
       later, so that the worker removes every device behind it (record 0012);
       nor has one marked failed (record 0018) */
    if (Hc->Removed || Hc->Failed || e->Asleep) {
        return 0;
    }
    sc = OpRd(e, EOP_PORTSC(Port));
    if (sc == 0xFFFFFFFF) {
        return 0;
    }
    if (sc & PORT_OWNER) {
        return PS_OTHER_OWNER | ((sc & PORT_CCS) ? PS_CONNECT : 0);
    }
    if (sc & PORT_CCS) ps |= PS_CONNECT;
    if (sc & PORT_PED) ps |= PS_ENABLE;
    if (sc & PORT_CSC) ps |= PS_CHANGE;
    if (sc & PORT_OCA) ps |= PS_OVERCURRENT;
    if (sc & PORT_PP)  ps |= PS_POWER;
    ps |= (ULONG)USB_SPEED_HIGH << PS_SPEED_SHIFT;
    return ps;
}

/* while the controller is marked asleep the port functions touch no
   register, as the worker's walks pass it over (design record 0042,
   section 5.4) */
static void EhciPortClearChange(USB_HC *Hc, int Port)
{
    EHC *e = EHCP(Hc);
    ULONG sc;

    if (e->Asleep) {
        return;
    }
    sc = OpRd(e, EOP_PORTSC(Port));
    OpWr(e, EOP_PORTSC(Port), sc);
}

static void ReleasePort(EHC *e, int Port, const char *Why)
{
    ULONG sc = OpRd(e, EOP_PORTSC(Port));

    if (!e->HasCompanions) {
        UsbLog(LOG_ERR, "ehci: %s device on port %d, no companion controller\n", Why, Port);
        return;
    }
    UsbLog(LOG_DBG, "ehci: port %d %s device handed to companion\n", Port, Why);
    OpWr(e, EOP_PORTSC(Port), (sc & ~PORT_RWC) | PORT_OWNER);
    HsSleepB(e->Hc, 10, return);
}

static int EhciPortReset(USB_HC *Hc, int Port, UCHAR *Speed)
{
    EHC *e = EHCP(Hc);
    ULONG sc;

    if (e->Asleep) {
        return USB_ERR_NODEV;
    }
    sc = OpRd(e, EOP_PORTSC(Port));
    if (!(sc & PORT_CCS)) {
        return USB_ERR_NODEV;
    }
    if ((sc & PORT_LS_MASK) == PORT_LS_K) {
        ReleasePort(e, Port, "low speed");
        return e->HasCompanions ? USB_PORT_HANDOFF : USB_ERR_IO;
    }
    OpWr(e, EOP_PORTSC(Port), ((sc & ~PORT_RWC) & ~PORT_PED) | PORT_PR);
    HsSleepB(Hc, 50, return HsAbandon(Hc));
    sc = OpRd(e, EOP_PORTSC(Port));
    OpWr(e, EOP_PORTSC(Port), (sc & ~PORT_RWC) & ~PORT_PR);
    /* the controller ends the reset within 2 ms of the write (EHCI 1.0,
       section 2.3.9); up to 20 ms, as before */
    {
        int r = WaitOpSleep(e, EOP_PORTSC(Port), PORT_PR, 0, 20);
        if (r != USB_OK) {
            UsbLog(LOG_ERR, "ehci: port %d reset did not complete\n", Port);
            return r;
        }
    }
    HsSleepB(Hc, 5, return HsAbandon(Hc));
    sc = OpRd(e, EOP_PORTSC(Port));
    if (!(sc & PORT_CCS)) {
        return USB_ERR_NODEV;
    }
    if (!(sc & PORT_PED)) {
        ReleasePort(e, Port, "full speed");
        return e->HasCompanions ? USB_PORT_HANDOFF : USB_ERR_IO;
    }
    *Speed = USB_SPEED_HIGH;
    return USB_OK;
}

static void EhciPortDisable(USB_HC *Hc, int Port)
{
    EHC *e = EHCP(Hc);
    ULONG sc;

    if (e->Asleep) {
        return;
    }
    sc = OpRd(e, EOP_PORTSC(Port));
    OpWr(e, EOP_PORTSC(Port), (sc & ~PORT_RWC) & ~PORT_PED);
}

/* ------------------------------------------------------------------ */
/* Devices and pipes                                                    */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Isochronous                                                          */
/* ------------------------------------------------------------------ */

#define ITD_ACTIVE      0x80000000
#define ITD_DBE         0x40000000
#define ITD_BABBLE      0x20000000
#define ITD_XACT        0x10000000
#define ITD_IOC         0x00008000
#define SITD_ACTIVE     0x80
#define SITD_ERRMASK    0x7C
#define SITD_IOC        0x80000000
#define LINK_SITD       0x00000004

/* lock held: UfExt, the microframes on the frame axis, read through the
   shared layer (record 0063, sections 4.1 and 5, step 3e) */
static void UframeUpdate(EHC *e)
{
    ULONG uf;
    ULONG frame = UsbIsoFrameNow(e->Hc, &uf);

    e->UfExt = uf == USB_NO_UFRAME ? frame * 8 : frame * 8 + uf;
}

/* a siTD's SW_SLOT: by the microframe of its first start-split, then in the
   order its translator admitted them. Lock held. */
static ULONG IsoSlot(const EISO *iso)
{
    return SLOT_SPLIT + ((ULONG)iso->Sp.Start << 28) + iso->Rank;
}

/* Schedule lock held; the descriptor's SW_SLOT set. The frame's siTDs stand
   in the order of their first start-splits, those of one microframe in the
   order they were admitted: in a microframe that holds the
   last start-split of one OUT and the first of another pipe, the controller
   then sends the last one first. A translator takes the start-splits of an
   isochronous OUT from its beginning to its end with no other OUT's between
   them (USB 2.0, section 11.21.2, Figure 11-87; record 0126). */
static void IsoLink(EHC *e, EISO *iso, ULONG k, ULONG Frame)
{
    ULONG *t = IsoTd(iso)[k];
    ULONG fi = Frame & 1023;
    ULONG phys = IsoPhys(iso)[k] | (iso->Split ? LINK_SITD : 0);
    ULONG *after = NULL;
    ULONG *p;

    if (iso->Split) {
        for (p = e->IsoFirst[fi]; p != NULL; p = SW_NEXT(p)) {
            if (SW_SLOT(p) >= SLOT_SPLIT && SW_SLOT(p) < SW_SLOT(t)) {
                after = p;
            }
        }
    }
    SW_FRAME(t) = Frame;
    SW_LINKED(t) = 1;
    if (after != NULL) {
        SW_NEXT(t) = SW_NEXT(after);
        t[0] = after[0];
        SW_NEXT(after) = t;
        after[0] = phys;
        return;
    }
    SW_NEXT(t) = e->IsoFirst[fi];
    t[0] = e->Frames[fi];
    e->IsoFirst[fi] = t;
    e->Frames[fi] = phys;
}

static void IsoUnlink(EHC *e, ULONG *t)
{
    ULONG fi = SW_FRAME(t) & 1023;
    ULONG *prev = e->IsoFirst[fi];

    if (!SW_LINKED(t)) {
        return;
    }
    SW_LINKED(t) = 0;
    if (prev == t) {
        e->Frames[fi] = t[0];
        e->IsoFirst[fi] = SW_NEXT(t);
        return;
    }
    while (prev != NULL && SW_NEXT(prev) != t) {
        prev = SW_NEXT(prev);
    }
    if (prev != NULL) {
        prev[0] = t[0];
        SW_NEXT(prev) = SW_NEXT(t);
    }
}

/* Work context, schedule lock not held and the ring no longer reachable. A
   ring above EISO_DESC owns whole host pages, given back here. */
static void IsoFree(USB_HC *Hc, EISO *iso)
{
    ULONG i;

    for (i = 0; i < iso->Count && IsoTd(iso)[i] != NULL; i++) {
        if (iso->Count == EISO_DESC) {
            HsDmaFree(Hc, IsoTd(iso)[i], ISO_DESC_SIZE);
        } else if (i % ISO_PAGE_DESC == 0) {
            HsPageFree(Hc, IsoTd(iso)[i], USB_PAGE_SIZE);
        }
    }
    OsFree(iso);
}

static ULONG SplitCount(ULONG Len);

/* the budget of Hub's translator of Port (TtKey), NULL when none is
   kept; lock held */
static ETT *TtFind(EHC *e, USB_DEV *Hub, UCHAR Port)
{
    ETT *t;

    for (t = e->Tts; t != NULL; t = t->Next) {
        if (t->Hub == Hub && t->Port == Port) {
            return t;
        }
    }
    return NULL;
}

/* the port of the translator a split device's pipes are charged to: its
   port on a hub with a TT per port (HubMtt, set once at the hub's attach,
   before any device behind it), 0 for a hub's single TT (design record
   0046, section 4); lock held */
static UCHAR TtKey(USB_DEV *d)
{
    return (UCHAR)(d->TtHub->HubMtt ? d->TtPort : 0);
}

/* T charged for one split pipe more: Spare, when it is T, kept and
   *Spare cleared; lock held */
static void TtTake(EHC *e, ETT *T, ETT **Spare)
{
    if (T == *Spare) {
        T->Next = e->Tts;
        e->Tts = T;
        *Spare = NULL;
    }
    T->Pipes++;
}

/* One pipe placed by S more (Add) or fewer in T's order: an interrupt pipe
   or an isochronous IN by its complete-splits, which an isochronous OUT has
   not, and one that shares its first microframe. Lock held. */
static void TtOrder(ETT *T, const USB_SPLIT *S, BOOLEAN Iso, BOOLEAN Add)
{
    USHORT *n = Iso ? &T->IsoInAt[S->Start & 7] : &T->IntAt[S->Start & 7];

    if (S->Cmask != 0) {
        *n = (USHORT)(Add ? *n + 1 : *n - 1);
    }
    if (S->First != 0) {
        n = &T->SharedAt[S->Start & 7];
        *n = (USHORT)(Add ? *n + 1 : *n - 1);
    }
    if (S->Timed) {
        T->Timed = Add ? T->Timed + 1 : T->Timed - 1;
    }
    if (S->Before) {
        T->Before = Add ? T->Before + 1 : T->Before - 1;
    }
}

/* The microframes in which a pipe that shares its first one starts: what
   starts there later is sent after it and would wait for all of it, also
   once a close has given room there (record 0126). Lock held. */
static UCHAR TtShared(const ETT *T)
{
    ULONG shared = 0;
    ULONG u;

    for (u = 0; u < 8; u++) {
        if (T->SharedAt[u] != 0) {
            shared |= 1UL << u;
        }
    }
    return (UCHAR)shared;
}

/*
 * The microframes a pipe's start-split keeps out of on T (record 0126). A
 * translator is to get the complete-splits of a microframe in the order of
 * their start-splits (USB 2.0, section 11.18.8), and the controller runs a
 * frame's siTDs before its queue heads. So an isochronous IN does not start
 * one or two microframes after an interrupt pipe, whose last complete-split
 * is four after its start-split and the IN's first two after its own, nor
 * an interrupt pipe one or two before an isochronous IN. Whatever the
 * frames of the interrupt pipe. Lock held.
 */
static UCHAR TtAvoid(const ETT *T, BOOLEAN Iso)
{
    ULONG avoid = 0;
    ULONG u;

    for (u = 0; u < 8; u++) {
        if (Iso && T->IntAt[u] != 0) {
            avoid |= 6UL << u;
        }
        if (!Iso && T->IsoInAt[u] != 0) {
            avoid |= (3UL << u) >> 2;
        }
    }
    return (UCHAR)(avoid & 0xFF);
}

/* The microframes a long isochronous pipe may start in after what is there
   (record 0126): those in which no interrupt pipe starts. Isochronous pipes
   there are sent before it (IsoLink), an interrupt pipe after it, and it
   would hold that one back. Lock held. */
static UCHAR TtShare(const ETT *T)
{
    ULONG share = 0;
    ULONG u;

    for (u = 0; u < 8; u++) {
        if (T->IntAt[u] == 0) {
            share |= 1UL << u;
        }
    }
    return (UCHAR)share;
}

#define TT_UFRAME_NS    125000UL
#define TT_SOF_NS       4000UL      /* the start of frame and its jitter, 38 full-speed bits, rounded up */
#define TT_LOW_NS       2000UL      /* a low-speed transaction behind a full-speed hub: 24 full-speed bits more
                                       than UsbSchedBusTime's least for the hubs' low-speed setup */

/* what TtClear is to look at beside the place it is given */
typedef struct _TT_CHECK {
    EHC        *Ehci;
    ETT        *Tt;
    BOOLEAN     Iso;            /* the pipe to place is isochronous */
    BOOLEAN     In;             /* and an IN */
} TT_CHECK;

/* what the isochronous pipes of a translator do in every frame */
typedef struct _TT_ISO {
    ULONG       Time[8];        /* the times of those that start in each microframe */
    UCHAR       In[8];          /* an IN among them */
    UCHAR       Last[8];        /* the last complete-split of one ordered by its times, the earliest; 0: none */
} TT_ISO;

static void TtIsoAdd(TT_ISO *I, const USB_SPLIT *S, BOOLEAN In, BOOLEAN Timed)
{
    ULONG u = S->Start & 7;
    UCHAR last = 7;

    I->Time[u] += S->FsTime;
    if (!In) {
        return;
    }
    I->In[u] = 1;
    while (last > 0 && (S->Cmask & (1U << last)) == 0) {
        last--;
    }
    if (Timed && (I->Last[u] == 0 || last < I->Last[u])) {
        I->Last[u] = last;
    }
}

/* an interrupt pipe of period P frames in microframe u of a slot */
typedef struct _TT_INT {
    ULONG       Time[8];
    UCHAR       Short[8];       /* the shortest and longest period of those that start in each */
    UCHAR       Long[8];
} TT_INT;

static ULONG SplitPeriod(const USB_SPLIT *S)
{
    ULONG p = 1;

    while (p * 2 <= (ULONG)S->Node + 1) {
        p *= 2;
    }
    return p;
}

static void TtIntAdd(TT_INT *N, const USB_SPLIT *S, ULONG Slot)
{
    ULONG p = SplitPeriod(S);
    ULONG u = S->Start & 7;

    if ((Slot & (p - 1)) != (ULONG)S->Node + 1 - p) {
        return;
    }
    if (N->Time[u] == 0 || p < N->Short[u]) {
        N->Short[u] = (UCHAR)p;
    }
    if (p > N->Long[u]) {
        N->Long[u] = (UCHAR)p;
    }
    N->Time[u] += S->FsTime + (S->Low ? TT_LOW_NS : 0);
}

/*
 * TRUE when, with a pipe placed as S says, no result of an interrupt pipe on
 * the translator can stand in one microframe with one whose complete-split
 * the controller sends first although its start-split came later: the
 * translator would drop the interrupt's, which the device has already seen
 * acknowledged (USB 2.0, section 11.18.8, case 3; record 0129). In each
 * frame slot S reaches, the latest end of what starts in each bus
 * microframe is taken: after all that started before it, or after one bulk
 * or control transaction the translator began just before the microframe,
 * at most a low-speed one of 8 bytes, whatever is attached now, and none
 * before the frame's first; then the isochronous pipes that start there,
 * then all its interrupt pipes. An interrupt pipe has to end by the
 * beginning of a microframe one or two later in which an isochronous IN
 * starts, whose siTD the controller runs first, or another interrupt pipe
 * of a longer period: the controller goes from the longer periods to the
 * shorter, and within one in the order of the start-splits (QhLink).
 * Further apart
 * their complete-splits do not meet. Every interrupt pipe has to end
 * within three microframes from the beginning of its own, when the
 * translator gives it up (section 11.18.6), and an isochronous IN ordered
 * so before the microframe of its last complete-split begins. The clear
 * routine of UsbSchedPlaceSplit. Lock held.
 */
static BOOLEAN TtClear(const USB_SPLIT *S, void *Context)
{
    const TT_CHECK *c = (const TT_CHECK *)Context;
    ULONG think = ((ULONG)c->Tt->Hub->HubTtt + 1) * 669;
    ULONG other = UsbSchedBusTime(USB_SPEED_LOW, FALSE, TRUE, 8, think, TRUE) + TT_LOW_NS;
    ULONG p = SplitPeriod(S);
    ULONG slot;
    TT_ISO iso;
    EISO *i;

    UsbMemSet(&iso, 0, sizeof(iso));
    for (i = c->Ehci->IsoList; i != NULL; i = i->Next) {
        if (i->Tt == c->Tt) {
            TtIsoAdd(&iso, &i->Sp, (BOOLEAN)(i->Sp.Cmask != 0), i->Sp.Timed);
        }
    }
    if (c->Iso) {
        TtIsoAdd(&iso, S, c->In, TRUE);
    }
    for (slot = (ULONG)S->Node + 1 - p; slot < USB_SCHED_FRAMES; slot += p) {
        ULONG end = TT_SOF_NS;
        ULONG u, v;
        TT_INT n;
        EQH *q;

        UsbMemSet(&n, 0, sizeof(n));
        for (q = c->Tt->Ints; q != NULL; q = q->TtNext) {
            TtIntAdd(&n, &q->Split, slot);
        }
        if (!c->Iso) {
            TtIntAdd(&n, S, slot);
        }
        for (u = 0; u < 8; u++) {
            if (u != 0 && end < u * TT_UFRAME_NS + other) {
                end = u * TT_UFRAME_NS + other;
            }
            end += iso.Time[u];
            if (iso.Last[u] != 0 && end > ((ULONG)iso.Last[u] - 1) * TT_UFRAME_NS) {
                return FALSE;
            }
            if (n.Time[u] == 0) {
                continue;
            }
            end += n.Time[u];
            if (end > (u + 3) * TT_UFRAME_NS) {
                return FALSE;
            }
            for (v = u + 1; v <= u + 2 && v < 8; v++) {
                if (end > v * TT_UFRAME_NS && (iso.In[v] || (n.Time[v] != 0 && n.Short[u] < n.Long[v]))) {
                    return FALSE;
                }
            }
        }
    }
    return TRUE;
}

/*
 * A split pipe placed on T and charged, Period as UsbSchedPlaceSplit takes
 * it: kept out of the microframes TtAvoid gives (record 0126); an
 * isochronous IN that finds none there, and every pipe while one is open
 * that stands in such a microframe, where TtClear holds (record 0129). An
 * IN of more than a microframe starts with an interrupt pipe, and before
 * it, only when there is no other place and RdcUsbIsoBeforeInterrupt lets
 * it. A
 * hub's status pipe is placed over the budget when it is refused, *Forced
 * set: where TtClear holds when it holds anywhere, else as before that
 * record. Lock held.
 */
static int TtPlace(EHC *e, ETT *T, ULONG Period, BOOLEAN In, BOOLEAN Hub, USB_SPLIT *S, BOOLEAN *Forced)
{
    BOOLEAN iso = (BOOLEAN)(Period == 0);
    UCHAR order = (UCHAR)((iso && !In) ? 0 : TtAvoid(T, iso));
    TT_CHECK check;
    int r;

    S->Avoid = (UCHAR)(order | TtShared(T));
    S->Share = iso ? TtShare(T) : 0;
    if (T->Timed == 0) {
        r = UsbSchedPlaceSplit(e->Load, T->Time, T->Bytes, Period, FALSE, S);
        if (r != USB_ERR_NOBW || (!Hub && !(iso && In))) {
            return r;
        }
    }
    if (T->Timed != 0 || iso) {
        check.Ehci = e;
        check.Tt = T;
        check.Iso = iso;
        check.In = In;
        S->Clear = TtClear;
        S->ClearContext = &check;
        S->Avoid = TtShared(T);
        r = UsbSchedPlaceSplit(e->Load, T->Time, T->Bytes, Period, FALSE, S);
        if (r == USB_ERR_NOBW && iso && In &&
            HsGetConfig(e->Hc, RDCU_SET_ISO_BEFORE_INTERRUPT, "RdcUsbIsoBeforeInterrupt", 1)) {
            S->Share = 0xFF;
            r = UsbSchedPlaceSplit(e->Load, T->Time, T->Bytes, Period, FALSE, S);
        }
        if (r == USB_ERR_NOBW && Hub) {
            *Forced = TRUE;
            S->Avoid = 0;
            r = UsbSchedPlaceSplit(e->Load, T->Time, T->Bytes, Period, TRUE, S);
        }
        S->Clear = NULL;
        S->ClearContext = NULL;
        if (r != USB_ERR_NOBW || !Hub) {
            /* before an interrupt pipe of its own microframe counts too */
            S->Before = (UCHAR)(r == USB_OK && iso && S->First != 0 && T->IntAt[S->Start] != 0);
            S->Timed = (UCHAR)(r == USB_OK && (S->Before || ((order >> S->Start) & 1) != 0));
            return r;
        }
    }
    *Forced = TRUE;
    S->Avoid = order;
    return UsbSchedPlaceSplit(e->Load, T->Time, T->Bytes, Period, TRUE, S);
}

/* one split pipe fewer on T: when it was the last, T unlinked and
   answered, for the caller to free once the lock is released; lock held */
static ETT *TtDrop(EHC *e, ETT *T)
{
    ETT **pp;

    if (T == NULL || --T->Pipes != 0) {
        return NULL;
    }
    for (pp = &e->Tts; *pp != NULL; pp = &(*pp)->Next) {
        if (*pp == T) {
            *pp = T->Next;
            break;
        }
    }
    return T;
}

/* the hub's TT think time, the translator's Host_Delay: 8 to 32 full-speed
   bit times by wHubCharacteristics bits 6:5 (USB 2.0, section 11.23.2.1),
   669 ns each 8 */
static ULONG TtThink(USB_DEV *d)
{
    return ((ULONG)d->TtHub->HubTtt + 1) * 669;
}

/* a split endpoint's best-case bytes on the translator's bus: its time
   with no bit stuffing at 666.67 ns a full-speed byte, rounded up (USB
   2.0, section 11.18.1) */
static ULONG SplitBytes(USB_PIPE *p, BOOLEAN Iso)
{
    return (UsbSchedBusTime(p->Dev->Speed, Iso, p->DirIn, p->MaxPacket & 0x7FF, TtThink(p->Dev), FALSE) * 3 +
            1999) / 2000;
}

/*
 * The C-mask of a split isochronous IN placed in the frame's first
 * microframe; UsbSchedPlaceSplit shifts it with the start-split when it
 * places the pipe later (record 0126). From one rule (record 0022,
 * section 9; USB 2.0, section 11.18.4, rule 3c): its
 * budget starts in bus microframe 0 (its start-split in microframe 0 of the
 * schedule's frame, EHCI 1.0, section 4.5) and takes n bus microframes, n
 * its best-case bytes over 188, overhead included; a complete-split in each
 * bus microframe after each of those, 1 to n, and, the last of them L = n
 * being before Y6, two more, n + 1 and n + 2. Bus microframe b is microframe
 * b + 1 of the schedule's frame: bits 2 to n + 3, at most 7. A budget of
 * five or six microframes (more than 752 bytes) needs its last
 * complete-split in bus microframe Y7, the next schedule frame's
 * microframe 0 (none in the frame after, its budget starting in Y0), which
 * a siTD without its back pointer does not give: it keeps bits 2 to 7, as
 * before. Any context.
 */
static UCHAR IsoInCmask(USB_PIPE *p)
{
    ULONG n = (SplitBytes(p, TRUE) + 187) / 188;

    if (n < 1) {
        n = 1;
    }
    if (n > 5) {
        n = 5;
    }
    return (UCHAR)((((1UL << (n + 2)) - 1) << 2) & 0xFC);
}

/*
 * A split endpoint's charges (record 0022, sections 2.3 to 2.5): on the
 * translator's bus its full-speed (or low-speed, full-speed-equivalent)
 * time with worst-case bit stuffing and its best-case bytes with none
 * (USB 2.0, sections 5.11.3 and 11.18.1; 666.67 ns a full-speed byte),
 * the hub's TT think time the delay (8 to 32 full-speed bit times by
 * wHubCharacteristics bits 6:5, section 11.23.2.1; 669 ns each 8); on the
 * high-speed bus, each start-split and complete-split with the data it
 * carries, at most 188 bytes. An isochronous endpoint's masks are given
 * for the frame's first microframe and its largest packet, and placed from
 * there by UsbSchedPlaceSplit (record 0126); IsoSubmit gives its siTDs the
 * placed ones. As given: an OUT's start-splits in microframes 0 to its
 * split count less one, an IN's start-split in 0 and complete-splits by
 * IsoInCmask, its budget from bus microframe 0 (EHCI 1.0, section 4.5:
 * microframe 1 of the schedule's frame). An interrupt endpoint's masks are
 * UsbSchedPlaceSplit's. Any context.
 */
static void SplitTimes(USB_PIPE *p, BOOLEAN Iso, USB_SPLIT *S)
{
    USB_DEV *d = p->Dev;
    ULONG mp = p->MaxPacket & 0x7FF;
    ULONG chunk = (mp > 188) ? 188 : mp;

    S->FsTime = UsbSchedBusTime(d->Speed, Iso, p->DirIn, mp, TtThink(d), TRUE);
    S->FsBytes = SplitBytes(p, Iso);
    S->SsTime = UsbSchedSplitTime(Iso, p->DirIn ? 0 : chunk, EHCI_HOST_DELAY_NS);
    S->CsTime = UsbSchedSplitTime(Iso, p->DirIn ? chunk : 0, EHCI_HOST_DELAY_NS);
    S->Start = 0;
    S->Avoid = 0;
    S->Share = 0;
    S->First = 0;
    S->Node = 0;
    S->Timed = 0;
    S->Before = 0;
    S->Low = (UCHAR)(d->Speed == USB_SPEED_LOW);
    S->Clear = NULL;
    S->ClearContext = NULL;
    if (Iso) {
        ULONG sc = SplitCount(mp);
        if (p->DirIn) {
            S->Smask = 0x01;
            S->Cmask = IsoInCmask(p);
        } else {
            S->Smask = (UCHAR)((1UL << sc) - 1);
            S->Cmask = 0;
            S->CsTime = 0;
        }
    }
}

/* TRUE when the host still gives ISO_RESERVE single pages, all given back
   before the return. Work context, schedule lock not held. */
static BOOLEAN IsoReserveLeft(USB_HC *hc)
{
    void *list = NULL;
    void *page;
    ULONG phys, n;

    for (n = 0; n < ISO_RESERVE; n++) {
        page = HsPageAlloc(hc, USB_PAGE_SIZE, &phys);
        if (page == NULL) {
            break;
        }
        *(void **)page = list;
        list = page;
    }
    while (list != NULL) {
        page = list;
        list = *(void **)page;
        HsPageFree(hc, page, USB_PAGE_SIZE);
    }
    return (BOOLEAN)(n == ISO_RESERVE);
}

/* Work context, schedule lock not held. A ring of EISO_DESC takes pool
   blocks. A larger one takes whole host pages, which the pool's size class
   would keep until the release, and is given up when the host has no
   ISO_RESERVE pages left beside it. A failed ring gives back what it took. */
static EISO *IsoAlloc(USB_HC *hc, ULONG count)
{
    EISO *iso;
    ULONG i;

    iso = (EISO *)OsAlloc(sizeof(EISO) + count * (sizeof(ULONG *) + sizeof(ULONG)));
    if (iso == NULL) {
        return NULL;
    }
    iso->Count = (USHORT)count;
    if (count != EISO_DESC) {
        UCHAR *page = NULL;
        ULONG phys = 0;

        for (i = 0; i < count; i++) {
            ULONG at = (i % ISO_PAGE_DESC) * ISO_DESC_SIZE;

            if (at == 0) {
                page = (UCHAR *)HsPageAlloc(hc, USB_PAGE_SIZE, &phys);
                if (page == NULL) {
                    IsoTd(iso)[i] = NULL;
                    IsoFree(hc, iso);
                    return NULL;
                }
                UsbMemSet(page, 0, USB_PAGE_SIZE);
            }
            IsoTd(iso)[i] = (ULONG *)(page + at);
            IsoPhys(iso)[i] = phys + at;
        }
        if (!IsoReserveLeft(hc)) {
            IsoFree(hc, iso);
            return NULL;
        }
        return iso;
    }
    for (i = 0; i < count; i++) {
        IsoTd(iso)[i] = (ULONG *)HsDmaAlloc(hc, ISO_DESC_SIZE, &IsoPhys(iso)[i]);
        if (IsoTd(iso)[i] == NULL) {
            IsoFree(hc, iso);
            return NULL;
        }
        SW_LINKED(IsoTd(iso)[i]) = 0;
    }
    return iso;
}

/* Work context, schedule lock not held on entry. */
static int IsoOpen(EHC *e, USB_PIPE *Pipe)
{
    EISO *iso;
    EISO *other;
    OS_IRQL irql;
    ETT *spare = NULL;
    ULONG per = Pipe->IsoSlots ? Pipe->IsoSlots : 8;
    ULONG count = EISO_DESC;
    BOOLEAN split = (BOOLEAN)(Pipe->Dev->Speed != USB_SPEED_HIGH);
    BOOLEAN deep = (BOOLEAN)(!split && e->IsoQueueMs != 0);
    int r;

    if (split && Pipe->Dev->TtHub == NULL) {
        return USB_ERR_PARAM;
    }
    /* Feedback IN keeps the floor (USB 2.0 section 9.6.6). */
    if (deep && !(Pipe->DirIn && Pipe->IsoUsage == 0x10)) {
        count = IsoGrant(e->IsoQueueMs, per);
    }
    iso = IsoAlloc(e->Hc, count);
    if (iso == NULL && deep) {
        deep = FALSE;
        iso = IsoAlloc(e->Hc, EISO_DESC);
    }
    if (iso == NULL) {
        return USB_ERR_NOMEM;
    }
    iso->Pipe = Pipe;
    iso->Split = split;
    /* charged where IsoSubmit puts it, never moved: high speed in
       microframes 0, IsoSlots, ... of every frame, or 0 of every frame at a
       period of a frame or more; a split one in every frame slot, its
       translator's too, in the first microframe from which it fits (record
       0126); refused when it does not fit (record 0022, sections 2.5 and
       3.4, question 1) */
    if (iso->Split) {
        SplitTimes(Pipe, TRUE, &iso->Sp);
        spare = (ETT *)OsAlloc(sizeof(ETT));
    } else {
        iso->Weight = UsbSchedBusTime(USB_SPEED_HIGH, TRUE, Pipe->DirIn, Pipe->MaxPacket & 0x7FF,
                                      EHCI_HOST_DELAY_NS, TRUE) * (Pipe->Mult ? Pipe->Mult : 1);
        if (per >= 8) {
            per = 8;
        } else if (per != 1 && per != 2 && per != 4) {
            per = 1;
        }
    }
    irql = HsLock(e->Hc);
    if (iso->Split) {
        ETT *tt = TtFind(e, Pipe->Dev->TtHub, TtKey(Pipe->Dev));
        if (tt == NULL && spare != NULL) {
            tt = spare;
            tt->Hub = Pipe->Dev->TtHub;
            tt->Port = TtKey(Pipe->Dev);
        }
        r = (tt == NULL) ? USB_ERR_NOMEM : TtPlace(e, tt, 0, Pipe->DirIn, FALSE, &iso->Sp, NULL);
        if (r == USB_OK) {
            TtTake(e, tt, &spare);
            TtOrder(tt, &iso->Sp, TRUE, TRUE);
            for (other = e->IsoList; other != NULL; other = other->Next) {
                if (other->Tt == tt && other->Sp.Start == iso->Sp.Start && other->Rank >= iso->Rank) {
                    iso->Rank = other->Rank + 1;
                }
            }
            iso->Tt = tt;
        }
    } else {
        r = UsbSchedPlace(e->Load, 8, per, 0x01, iso->Weight, USB_SCHED_HS_LIMIT, &iso->Node, &iso->Smask);
    }
    if (r == USB_OK) {
        Pipe->IsoMaxPackets = deep ? iso->Count : 0;
        Pipe->IsoFlags = (UCHAR)(deep ? RDCU_ISOF_DEEP : 0);
        iso->Next = e->IsoList;
        e->IsoList = iso;
    }
    HsUnlock(e->Hc, irql);
    if (spare != NULL) {
        OsFree(spare);
    }
    if (r != USB_OK) {
        if (r == USB_ERR_NOBW) {
            UsbSchedLogNoBw(Pipe, FALSE);
        }
        IsoFree(e->Hc, iso);
        return r;
    }
    if (iso->Split && iso->Sp.Before) {
        UsbLog(LOG_ERR, "%s: device %u endpoint %02x: sent before an interrupt endpoint of its microframe "
               "(RdcUsbIsoBeforeInterrupt)\n", Pipe->Dev->Hc->Ops->Name, Pipe->Dev->Index, Pipe->Endpoint | 0x80);
    }
    Pipe->HcPriv = iso;
    return USB_OK;
}

/* an isochronous pipe's descriptors made inactive and unlinked in memory,
   touching no register; the suspend calls it in its own hold (design record
   0042, section 5.1). Lock held. */
static BOOLEAN IsoUnlinkAll(EHC *e, EISO *iso)
{
    BOOLEAN any = FALSE;
    ULONG i;

    for (i = 0; i < iso->Count; i++) {
        ULONG *t = IsoTd(iso)[i];
        if (SW_LINKED(t)) {
            any = TRUE;
            if (iso->Split) {
                t[3] &= ~SITD_ACTIVE;
            } else {
                ULONG k;
                for (k = 1; k <= 8; k++) {
                    t[k] &= ~ITD_ACTIVE;
                }
            }
            IsoUnlink(e, t);
        }
    }
    iso->Used = 0;
    iso->Started = FALSE;
    return any;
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

static void IsoPoll(EHC *e);

/* Work context, schedule lock not held on entry. Waits two frames when it
   took a descriptor off the schedule, for the controller to be done with
   it. With none there the pipe's last ones were taken off by an earlier
   poll, two frames after their own, and nothing is waited for: Windows XP's
   usbaudio.sys resets its pipes after every request (record 0128). A poll
   so late that the frame list had come round to them again (Lapped) counts
   as a descriptor taken off now. */
static void IsoCancel(EHC *e, EISO *iso)
{
    BOOLEAN any;
    OS_IRQL irql;

    if (iso == NULL) {
        return;
    }
    irql = HsLock(e->Hc);
    any = (BOOLEAN)(iso->Used != 0 || iso->Lapped);
    iso->Lapped = FALSE;
    /* what ended before this keeps its own status and count */
    if (!e->Hc->Removed && !e->Hc->Failed) {
        IsoPoll(e);
    }
    CancelOff(iso->Pipe);
    any |= IsoUnlinkAll(e, iso);
    HsUnlock(e->Hc, irql);
    if (any) {
        HsSleepWhole(e->Hc, 2);
    }
}

static BOOLEAN DummyToken(ULONG tok);

/* The failed transactions of T's interrupt requests that have not ended,
   in what the controller is done with of each; CheckQueue counts them when
   they end. A figure for the log alone, not exact: one for each descriptor,
   and a request cancelled meanwhile is not in it. Lock held (record 0129). */
static ULONG TtOpenErrors(const ETT *T)
{
    const EQH *q;
    ULONG n = 0;

    for (q = T->Ints; q != NULL; q = q->TtNext) {
        const USB_XFER *x = q->Pipe->Cur;
        ULONG i, slot;
        if (q->Depth == 0 || x == NULL || x->HwOff) {
            continue;
        }
        slot = x->Hc[2];
        for (i = 0; i < x->Hc[0]; i++) {
            ULONG tok = ((volatile ULONG *)q->Td[slot])[2];
            if ((tok & TOK_ACTIVE) || DummyToken(tok)) {
                break;
            }
            if (tok & (TOK_XACT | TOK_MMF)) {
                n++;
            }
            slot = q->SlotNext[slot];
        }
    }
    return n;
}

/* Work context, schedule lock not held on entry. May wait. */
static void IsoClose(EHC *e, USB_PIPE *Pipe)
{
    EISO *iso = (EISO *)Pipe->HcPriv;
    EISO **pp;
    OS_IRQL irql;
    ETT *gone = NULL;
    ULONG errors = 0;

    IsoCancel(e, iso);
    irql = HsLock(e->Hc);
    for (pp = &e->IsoList; *pp != NULL; pp = &(*pp)->Next) {
        if (*pp == iso) {
            *pp = iso->Next;
            break;
        }
    }
    if (iso->Tt != NULL) {
        UsbSchedFreeSplit(e->Load, iso->Tt->Time, iso->Tt->Bytes, &iso->Sp);
        TtOrder(iso->Tt, &iso->Sp, TRUE, FALSE);
        if (iso->Sp.Before) {
            errors = iso->Tt->Errors + TtOpenErrors(iso->Tt);
            if (iso->Tt->Before == 0) {
                iso->Tt->Errors = 0;
            }
        }
        gone = TtDrop(e, iso->Tt);
    } else {
        UsbSchedFree(e->Load, 8, iso->Node, iso->Smask, iso->Weight);
    }
    HsUnlock(e->Hc, irql);
    if (iso->Split && iso->Sp.Before) {
        UsbLog(LOG_ERR, "%s: device %u endpoint %02x: closed; %u interrupt transaction(s) failed on its hub's "
               "translator meanwhile\n", Pipe->Dev->Hc->Ops->Name, Pipe->Dev->Index, Pipe->Endpoint | 0x80, errors);
    }
    if (gone != NULL) {
        OsFree(gone);
    }
    Pipe->HcPriv = NULL;
    /* the controller has had this ring on its schedule: with its memory kept
       (DmaKept) a larger ring's pages stay, as UsbDmaRelease leaves the
       pool's; a ring refused at the open was never on it */
    if (e->Hc->DmaKept && iso->Count != EISO_DESC) {
        OsFree(iso);
        return;
    }
    IsoFree(e->Hc, iso);
}

/* number of 188 byte full speed microframe budgets a packet needs */
static ULONG SplitCount(ULONG Len)
{
    ULONG n = (Len + 187) / 188;

    return n ? (n > 6 ? 6 : n) : 1;
}

/* Lock held. Verify the EHCI 1.0 section 3.3 page run and the free
   descriptors before publishing any of the request's descriptors. */
static int IsoPreflight(EISO *iso, USB_XFER *x, const RDCU_ISO_PLAN *plan, ULONG per)
{
    ULONG i = plan->Late;
    ULONG desc = 0;

    while (i < x->IsoCount) {
        ULONG delta = (plan->Uf + i * per) >> 3;
        ULONG base = (x->Phys + x->Iso[i].Offset) & ~0xFFFUL;

        desc++;
        do {
            USB_ISO_PACKET *pk = &x->Iso[i++];
            ULONG addr = x->Phys + pk->Offset;
            if (addr < base || (addr - base) >= 0x7000 ||
                pk->Length > 0x7000 - (addr - base)) {
                return USB_ERR_PARAM;
            }
        } while (i < x->IsoCount && ((plan->Uf + i * per) >> 3) == delta);
    }
    if (iso->Used + desc > iso->Count) {
        return USB_ERR_BUSY;
    }
    return USB_OK;
}

/* lock held; schedule positions are microframes */
static int IsoSubmit(EHC *e, USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    EISO *iso = (EISO *)p->HcPriv;
    ULONG per = p->IsoSlots ? p->IsoSlots : 8;
    ULONG n = X->IsoCount;
    BOOLEAN deep = (BOOLEAN)((p->IsoFlags & RDCU_ISOF_DEEP) != 0);
    ULONG start, i, ndesc = 0;
    ULONG now;
    ULONG nowUf;
    RDCU_ISO_ASK ask;
    RDCU_ISO_PLAN plan;
    int pr;

    /* a controller marked asleep has FRINDEX not to read: refused, as the
       shared layer refuses it (design record 0042, section 5.1) */
    if (e->Asleep) {
        return USB_ERR_BUSY;
    }
    if (deep && (n > iso->Count || X->Length > RDCU_ISO_DEEP_MAX_BYTES || X->Pfn != NULL ||
                 (X->Length != 0 && X->Length - 1 > 0xFFFFFFFFUL - X->Phys))) {
        return USB_ERR_PARAM;
    }
    if (iso->Split && per < 8) {
        per = 8;
    }
    /* the placement (record 0063, section 4.4, step 3e): the axis read
       under the lock, the pipe's figures section 5's */
    now = UsbIsoFrameNow(e->Hc, &nowUf);
    ask.Policy = X->IsoPolicy;
    ask.StartFrame = X->IsoStart;
    ask.Count = n;
    ask.Interval = per;
    ask.Now = now;
    ask.NowUf = nowUf;
    ask.Lead = USB_ISO_LEAD_FRAMES;
    ask.Restart = USB_ISO_RESTART_FRAMES;
    ask.Ahead = USB_ISO_AHEAD_FRAMES;
    ask.Behind = USB_ISO_BEHIND_FRAMES;
    ask.Span = USB_ISO_SPAN_FRAMES;
    ask.Started = iso->Started ? 1UL : 0UL;
    ask.NextFrame = iso->NextFrame;
    ask.NextUf = iso->NextUf;
    pr = RdcuIsoPlace(&ask, &plan);
    if (pr == RDCU_ISOP_E_PARAM) {
        return USB_ERR_PARAM;
    }
    /* a refused start: nothing queued, IsoFrame left as the start asked */
    if (pr == RDCU_ISOP_E_FRAME) {
        return USB_ERR_FRAME;
    }
    if (pr == RDCU_ISOP_E_BUSY) {
        return USB_ERR_BUSY;
    }
    start = plan.Frame * 8 + plan.Uf;
    for (i = 0; i < n; i++) {
        if (X->Iso[i].Length > (ULONG)p->MaxPacket * p->Mult ||
            (deep && (X->Iso[i].Offset > X->Length ||
                      X->Iso[i].Length > X->Length - X->Iso[i].Offset ||
                      X->Iso[i].Offset > 0xFFFFFFFFUL - X->Phys))) {
            return USB_ERR_PARAM;
        }
    }
    if (deep) {
        pr = IsoPreflight(iso, X, &plan, per);
        if (pr != USB_OK) {
            return pr;
        }
    }
    /* leading packets late at the submit (an explicit start's alone): not
       linked, each answered USB_ERR_FRAME with Actual 0 */
    for (i = 0; i < plan.Late; i++) {
        X->Iso[i].Actual = 0;
        X->Iso[i].Status = USB_ERR_FRAME;
    }

    if (iso->Split) {
        USB_DEV *d = p->Dev;
        ULONG ep = d->Address | ((ULONG)p->Endpoint << 8) | ((ULONG)d->TtHub->Address << 16) |
                   ((ULONG)d->TtPort << 24) | (p->DirIn ? 0x80000000UL : 0);
        if (iso->Used + n > iso->Count) {
            return USB_ERR_BUSY;
        }
        for (i = plan.Late; i < n; i++) {
            ULONG k = (iso->Head + ndesc) % iso->Count;
            ULONG *t = IsoTd(iso)[k];
            USB_ISO_PACKET *pk = &X->Iso[i];
            ULONG addr = X->Phys + pk->Offset;
            ULONG len = pk->Length;
            ULONG sc = SplitCount(p->DirIn ? p->MaxPacket : len);
            ULONG mask;
            if (p->DirIn) {
                /* the splits its charge has (record 0022, section 9), where
                   it was placed (record 0126) */
                mask = iso->Sp.Smask | ((ULONG)iso->Sp.Cmask << 8);
            } else {
                static const UCHAR sm[6] = { 0x01, 0x03, 0x07, 0x0F, 0x1F, 0x3F };
                mask = (ULONG)sm[sc - 1] << iso->Sp.Start;
            }
            t[1] = ep;
            t[2] = mask;
            t[3] = SITD_ACTIVE | (len << 16) | ((e->IrqBuilt && i + 1 == n) ? SITD_IOC : 0);
            t[4] = addr;
            t[5] = ((addr + 0x1000) & ~0xFFFUL) | (p->DirIn ? 0 : (((sc == 1) ? 0UL : 1UL) << 3) | sc);
            t[6] = LINK_T;
            t[7] = 0;
            t[8] = 0;
            SW_FIRST(t) = i;
            SW_COUNT(t) = 1;
            SW_SLOT(t) = IsoSlot(iso);
            pk->Actual = 0;
            pk->Status = USB_ERR_BUSY;
            IsoLink(e, iso, k, e->IsoQueueMs ? plan.Frame + ((plan.Uf + i * per) >> 3) :
                    (start + i * per) >> 3);
            ndesc++;
        }
    } else {
        ULONG maxp = p->MaxPacket & 0x7FF;
        i = plan.Late;
        while (i < n) {
            ULONG uf = start + i * per;
            ULONG frame = uf >> 3;
            ULONG delta = (plan.Uf + i * per) >> 3;
            ULONG k = (iso->Head + ndesc) % iso->Count;
            ULONG *t = IsoTd(iso)[k];
            ULONG base = (X->Phys + X->Iso[i].Offset) & ~0xFFFUL;
            ULONG j, pg;
            if (!deep && iso->Used + ndesc + 1 > iso->Count) {
                goto busy;
            }
            for (j = 1; j <= 8; j++) {
                t[j] = 0;
            }
            for (pg = 0; pg < 7; pg++) {
                t[9 + pg] = !deep || pg <= (0xFFFFFFFFUL - base) / 0x1000 ? base + pg * 0x1000 : 0;
            }
            for (j = 16; j < 23; j++) {
                t[j] = 0;
            }
            t[9] |= p->Dev->Address | ((ULONG)p->Endpoint << 8);
            t[10] |= (p->DirIn ? 0x800 : 0) | maxp;
            t[11] |= p->Mult;
            SW_FIRST(t) = i;
            SW_SLOT(t) = uf & 7;
            j = 0;
            while (i < n && ((plan.Uf + i * per) >> 3) == delta) {
                USB_ISO_PACKET *pk = &X->Iso[i];
                ULONG addr = X->Phys + pk->Offset;
                ULONG slot = (start + i * per) & 7;
                pg = (addr >> 12) - (base >> 12);
                if (!deep && (pg > 6 || (pk->Length &&
                    ((addr + pk->Length - 1) >> 12) - (base >> 12) > 6))) {
                    goto bad;
                }
                t[1 + slot] = ITD_ACTIVE | ((ULONG)pk->Length << 16) | (pg << 12) | (addr & 0xFFF) |
                              ((e->IrqBuilt && i + 1 == n) ? ITD_IOC : 0);
                pk->Actual = 0;
                pk->Status = USB_ERR_BUSY;
                i++;
                j++;
            }
            SW_COUNT(t) = j;
            IsoLink(e, iso, k, e->IsoQueueMs ? plan.Frame + delta : frame);
            ndesc++;
        }
    }
    X->Hc[0] = start;
    X->Hc[1] = iso->Head;
    X->Hc[2] = per;
    X->Hc[3] = ndesc;
    X->IsoFrame = plan.Frame;
    iso->Head = (iso->Head + ndesc) % iso->Count;
    iso->Used += ndesc;
    iso->Started = TRUE;
    if (plan.Restarted) {
        p->IsoLate = 1;
    }
    iso->NextFrame = plan.NextFrame;
    iso->NextUf = plan.NextUf;
    /* the seam's field, in the microframes the other cores keep their start
       in; 32 bits cannot hold the axis's frame times eight, so the placement
       reads the two words above */
    p->IsoNext = plan.NextFrame * 8 + plan.NextUf;
    return USB_OK;

bad:
busy:
    /* take back the iTDs linked so far, those before Head + ndesc: on a
       full ring that one is the oldest still on the wire */
    for (i = 0; i < ndesc; i++) {
        IsoUnlink(e, IsoTd(iso)[(iso->Head + i) % iso->Count]);
    }
    return USB_ERR_BUSY;
}

/* lock held: completes transfers whose last frame has passed */
static void IsoPoll(EHC *e)
{
    EISO *iso;

    if (e->IsoList == NULL || e->Asleep) {
        return;
    }
    UframeUpdate(e);
    for (iso = e->IsoList; iso != NULL; iso = iso->Next) {
        USB_PIPE *p = iso->Pipe;
        USB_XFER *X;
        while ((X = p->Cur) != NULL && X->Busy && !X->HwOff) {
            ULONG n = X->IsoCount;
            ULONG lastFrame = (X->Hc[0] + (n - 1) * X->Hc[2]) >> 3;
            ULONG ndesc = X->Hc[3];
            ULONG total = 0;
            ULONG d, i;
            /* the difference taken in the microframe count's own lap, 2^29
               frames, so that a transfer whose frames straddle it is not
               taken as passed as soon as its first frame is queued */
            if ((LONG)((((e->UfExt >> 3) - (lastFrame + 2)) & 0x1FFFFFFFUL) << 3) < 0) {
                break;
            }
            /* the first one's slot comes up again 1,024 frames after it */
            if ((((e->UfExt - X->Hc[0]) >> 3) & 0x1FFFFFFFUL) >= 1022) {
                iso->Lapped = TRUE;
            }
            for (d = 0; d < ndesc; d++) {
                ULONG *t = IsoTd(iso)[(X->Hc[1] + d) % iso->Count];
                ULONG first = SW_FIRST(t);
                if (iso->Split) {
                    USB_ISO_PACKET *pk = &X->Iso[first];
                    ULONG st = t[3];
                    if (st & SITD_ACTIVE) {
                        t[3] = st & ~SITD_ACTIVE;
                        pk->Status = USB_ERR_IO;
                    } else {
                        ULONG left = (st >> 16) & 0x3FF;
                        pk->Actual = (USHORT)(pk->Length > left ? pk->Length - left : 0);
                        pk->Status = (st & SITD_ERRMASK) ? ((st & 0x10) ? USB_ERR_BABBLE : USB_ERR_IO) : USB_OK;
                    }
                    total += pk->Actual;
                } else {
                    for (i = 0; i < SW_COUNT(t); i++) {
                        USB_ISO_PACKET *pk = &X->Iso[first + i];
                        ULONG slot = (SW_SLOT(t) + i * X->Hc[2]) & 7;
                        ULONG st = t[1 + slot];
                        if (st & ITD_ACTIVE) {
                            t[1 + slot] = st & ~ITD_ACTIVE;
                            pk->Status = USB_ERR_IO;
                        } else if (st & (ITD_DBE | ITD_BABBLE | ITD_XACT)) {
                            pk->Status = (st & ITD_BABBLE) ? USB_ERR_BABBLE : USB_ERR_IO;
                            pk->Actual = (USHORT)(p->DirIn ? ((st >> 16) & 0xFFF) : 0);
                        } else {
                            pk->Status = USB_OK;
                            pk->Actual = (USHORT)(p->DirIn ? ((st >> 16) & 0xFFF) : pk->Length);
                        }
                        total += pk->Actual;
                    }
                }
                IsoUnlink(e, t);
            }
            iso->Used -= (iso->Used >= ndesc) ? ndesc : iso->Used;
            UsbXferDone(X, USB_OK, total);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Pipes                                                                */
/* ------------------------------------------------------------------ */

static int EhciDevUpdate(USB_DEV *Dev)
{
    EQH *q = (EQH *)Dev->Ep0.HcPriv;

    if (q != NULL) {
        QhSetEndpoint(q, &Dev->Ep0);
    }
    return USB_OK;
}

static int EhciPipeOpen(USB_PIPE *Pipe)
{
    EHC *e = EHCP(Pipe->Dev->Hc);
    EQH *q;

    if (Pipe->Type == USB_EP_ISOCH) {
        return IsoOpen(e, Pipe);
    }
    q = (EQH *)OsAlloc(sizeof(EQH));
    if (q == NULL) {
        return USB_ERR_NOMEM;
    }
    q->Pipe = Pipe;
    q->Periodic = (UCHAR)(Pipe->Type == USB_EP_INTERRUPT);
    q->ProbeDelay = 2;
    if (QhAlloc(Pipe->Dev->Hc, q, q->Periodic ? EHCI_QUEUE_INT + 1 :
                   (Pipe->Type == USB_EP_CONTROL) ? EHCI_CTL_TDS : EHCI_QUEUE_SLOTS) != USB_OK) {
        QhFree(Pipe->Dev->Hc, q);
        OsFree(q);
        return USB_ERR_NOMEM;
    }
    if (q->Periodic) {
        /* its node and microframes from its polling period, in the slots
           least loaded (record 0021, sections 3 and 4.1), its bus time
           charged and refused when it fits nowhere; a full- or low-speed
           endpoint's start-split and complete-splits placed against its
           hub's transaction translator as well (record 0022, sections 3.1
           to 3.3); a hub's status endpoint placed whatever the load, since
           every device behind the hub depends on it (section 4) */
        OS_IRQL irql;
        int r;
        BOOLEAN high = (BOOLEAN)(Pipe->Dev->Speed == USB_SPEED_HIGH);
        BOOLEAN hub = (BOOLEAN)(Pipe->Dev->IsHub != 0);
        BOOLEAN forced = FALSE;
        ULONG per = UsbSchedPeriod(Pipe->Dev->Speed, Pipe->Interval);
        ETT *spare = NULL;
        /* Round two endpoint service intervals up to the frame clock's
           millisecond granularity. */
        if (per > 8) {
            q->ProbeDelay = (per + 3) / 4;
        }
        if (!high && Pipe->Dev->TtHub == NULL) {
            QhFree(Pipe->Dev->Hc, q);
            OsFree(q);
            return USB_ERR_PARAM;
        }
        if (high) {
            q->Weight = UsbSchedBusTime(USB_SPEED_HIGH, FALSE, Pipe->DirIn, Pipe->MaxPacket, EHCI_HOST_DELAY_NS,
                                        TRUE) * ((Pipe->Mult > 1) ? Pipe->Mult : 1);
        } else {
            SplitTimes(Pipe, FALSE, &q->Split);
            spare = (ETT *)OsAlloc(sizeof(ETT));
        }
        irql = HsLock(Pipe->Dev->Hc);
        if (high) {
            r = UsbSchedPlace(e->Load, 8, per, 0xFF, q->Weight, USB_SCHED_HS_LIMIT, &q->Node, &q->Smask);
            if (r == USB_ERR_NOBW && hub) {
                forced = TRUE;
                r = UsbSchedPlace(e->Load, 8, per, 0xFF, q->Weight, USB_SCHED_NO_LIMIT, &q->Node, &q->Smask);
            }
        } else {
            ETT *tt = TtFind(e, Pipe->Dev->TtHub, TtKey(Pipe->Dev));
            if (tt == NULL && spare != NULL) {
                tt = spare;
                tt->Hub = Pipe->Dev->TtHub;
                tt->Port = TtKey(Pipe->Dev);
            }
            r = (tt == NULL) ? USB_ERR_NOMEM : TtPlace(e, tt, per, FALSE, hub, &q->Split, &forced);
            if (r == USB_OK) {
                TtTake(e, tt, &spare);
                TtOrder(tt, &q->Split, FALSE, TRUE);
                q->TtNext = tt->Ints;
                tt->Ints = q;
                q->Tt = tt;
                q->Node = q->Split.Node;
                q->Smask = q->Split.Smask;
            }
        }
        HsUnlock(Pipe->Dev->Hc, irql);
        if (spare != NULL) {
            OsFree(spare);
        }
        if (r == USB_ERR_NOBW || forced) {
            UsbSchedLogNoBw(Pipe, forced);
        }
        if (r != USB_OK) {
            QhFree(Pipe->Dev->Hc, q);
            OsFree(q);
            return r;
        }
    }
    QhSetEndpoint(q, Pipe);
    QhIdle(q, TRUE);
    Pipe->HcPriv = q;
    QhLink(e, q);
    return USB_OK;
}

static void EhciPipeClose(USB_PIPE *Pipe)
{
    EHC *e = EHCP(Pipe->Dev->Hc);
    EQH *q = (EQH *)Pipe->HcPriv;
    ETT *gone = NULL;

    if (q == NULL) {
        return;
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        IsoClose(e, Pipe);
        return;
    }
    if (!QhUnlink(e, q)) {
        QhKeep(e, q);
        return;
    }
    if (q->Periodic) {
        OS_IRQL irql = HsLock(Pipe->Dev->Hc);
        EQH **pp;
        if (q->Tt != NULL) {
            UsbSchedFreeSplit(e->Load, q->Tt->Time, q->Tt->Bytes, &q->Split);
            TtOrder(q->Tt, &q->Split, FALSE, FALSE);
            for (pp = &q->Tt->Ints; *pp != NULL; pp = &(*pp)->TtNext) {
                if (*pp == q) {
                    *pp = q->TtNext;
                    break;
                }
            }
            gone = TtDrop(e, q->Tt);
        } else {
            UsbSchedFree(e->Load, 8, q->Node, q->Smask, q->Weight);
        }
        HsUnlock(Pipe->Dev->Hc, irql);
        if (gone != NULL) {
            OsFree(gone);
        }
    }
    Pipe->HcPriv = NULL;
    QhFree(Pipe->Dev->Hc, q);
    OsFree(q);
}

static void FillTd(EQH *q, int i, ULONG Phys, ULONG Len, ULONG Token)
{
    ULONG *t = q->Td[i];
    ULONG page = Phys & ~0xFFFUL;
    int k;

    t[0] = LINK_T;
    t[1] = LINK_T;
    t[3] = Phys;
    for (k = 1; k < 5; k++) {
        t[3 + k] = page + 0x1000UL * k;
    }
    for (k = 8; k < 13; k++) {
        t[k] = 0;
    }
    q->TdLen[i] = Len;
    t[2] = Token | (Len << 16) | TOK_CERR3 | TOK_ACTIVE;
}

/* Program a qTD's buffer pointers. Any context, controller lock held.
   Length zero must not look up a page past the end of the request. */
static void FillTdX(EQH *q, int i, USB_XFER *X, ULONG Off, ULONG Len,
                    ULONG Next, ULONG Alt, ULONG Token)
{
    volatile ULONG *t = q->Td[i];
    ULONG run;
    ULONG phys = Len ? UsbXferPhys(X, Off, &run) : 0;
    ULONG next = Off + 0x1000 - (phys & 0xFFF);
    int k;

    t[0] = Next;
    t[1] = Alt;
    t[3] = phys;
    for (k = 1; k < 5; k++) {
        if (next < Off + Len) {
            t[3 + k] = UsbXferPhys(X, next, &run) & ~0xFFFUL;
        } else {
            t[3 + k] = 0;
        }
        next += 0x1000;
    }
    for (k = 8; k < 13; k++) {
        t[k] = 0;
    }
    q->TdLen[i] = Len;
    t[2] = Token;
}

/* EHCI 1.0, sections 3.5.3, 3.5.4 and 4.10.6.
   Any context, controller lock held. */
static ULONG QueuePiece(USB_XFER *x, ULONG off)
{
    ULONG run;
    ULONG phys = x->Length ? UsbXferPhys(x, off, &run) : x->Phys;
    ULONG len = x->Length - off;
    ULONG room = 0x5000 - (phys & 0xFFF);

    return len > room ? room - room % x->Pipe->MaxPacket : len;
}

/* Record 0117, sections 6.1 and 6.2. Any context, controller lock held. */
static void QueueProbe(EQH *q, ULONG now, BOOLEAN Poll);

static int QueueSubmit(EQH *q, USB_XFER *x)
{
    ULONG lengths[EHCI_QUEUE_BULK];
    UCHAR slots[EHCI_QUEUE_SLOTS];
    ULONG off = 0;
    ULONG alt, token = 0;
    ULONG pid = x->DirIn ? TOK_PID_IN : TOK_PID_OUT;
    unsigned n = 0, i;
    unsigned old = q->Dummy;
    volatile ULONG *td;
    volatile ULONG *qh = q->Qh;
    BOOLEAN zlp = UsbXferZlp(x);

    do {
        if (n == q->NTd - 1U) {
            return USB_ERR_PARAM;
        }
        lengths[n] = QueuePiece(x, off);
        off += lengths[n++];
    } while (off < x->Length);
    if (zlp) {
        if (n == q->NTd - 1U) {
            return USB_ERR_PARAM;
        }
        lengths[n++] = 0;
    }
    if (n > q->FreeN) {
        return USB_ERR_BUSY;
    }

    slots[0] = (UCHAR)old;
    for (i = 1; i <= n; ++i) {
        slots[i] = q->Free[--q->FreeN];
    }
    q->Dummy = slots[n];
    td = q->Td[q->Dummy];
    for (i = 0; i < 13; ++i) {
        td[i] = 0;
    }
    td[0] = td[1] = LINK_T;
    td[2] = TOK_HALTED;

    alt = x->DirIn ? q->TdPhys[q->Dummy] : LINK_T;
    for (i = n; i-- != 0;) {
        off -= lengths[i];
        token = pid | (lengths[i] << 16) | TOK_ACTIVE | TOK_CERR3;
        if (i + 1 == n) {
            token |= TOK_IOC;
        }
        q->SlotNext[slots[i]] = slots[i + 1];
        FillTdX(q, slots[i], x, off, lengths[i], q->TdPhys[slots[i + 1]], alt,
                i ? token : TOK_HALTED);
    }

    x->Hc[0] = n;
    x->Hc[2] = old;
    x->Hc[3] = q->Dummy;
    if (++q->Depth > q->Peak) {
        q->Peak = q->Depth;
    }
    td = q->Td[old];
    HsOrder();
    td[2] = token;
    if (!(qh[6] & TOK_ACTIVE) && (qh[4] & LINK_T)) {
        USB_HC *hc = x->Pipe->Dev->Hc;

        QueueProbe(q, hc->FrameWatch.Last, FALSE);
    }
    return USB_OK;
}

/* Bytes of the data qTD that starts at byte Off of a control data stage:
   what is left when the five buffer pointers reach it all, else the whole
   packets within them (EHCI 1.0, sections 3.5.3, 3.5.4 and 4.10.6), so that
   no packet crosses two qTDs (design record 0055, section 3.1). Called by
   EhciSubmit alone, in its context: any context, the lock held; it reads the
   transfer and writes nothing. */
static ULONG CtlPiece(USB_XFER *X, ULONG Off, ULONG Mp)
{
    ULONG len = X->Length - Off;
    ULONG room = 0x5000 - ((X->Phys + Off) & 0xFFF);

    if (len > room) {
        len = room - room % Mp;
    }
    return len;
}

static int EhciSubmit(USB_XFER *X)
{
    USB_PIPE *p = X->Pipe;
    EQH *q = (EQH *)p->HcPriv;
    int n = 0;
    int i;
    ULONG first;

    if (q == NULL) {
        return USB_ERR_NODEV;
    }
    if (p->Type == USB_EP_ISOCH) {
        return IsoSubmit(EHCP(p->Dev->Hc), X);
    }
    if (p->Type != USB_EP_CONTROL) {
        return QueueSubmit(q, X);
    }
    if (q->Qh[6] & TOK_ACTIVE) {
        return USB_ERR_BUSY;
    }
    q->DataTd = 0xFF;
    q->NData = 0;

    {
        ULONG mp = p->MaxPacket ? p->MaxPacket : 8;
        ULONG pid = X->DirIn ? TOK_PID_IN : TOK_PID_OUT;
        ULONG tog = TOK_TOGGLE;
        ULONG done;
        int nd = 0;
        /* the data stage in as many qTDs as it needs, counted before any is
           written (design record 0055, section 3.1) */
        for (done = 0; done < X->Length; done += CtlPiece(X, done, mp)) {
            if (nd + 2 >= q->NTd) {
                return USB_ERR_PARAM;
            }
            nd++;
        }
        FillTd(q, n++, X->SetupPhys, 8, TOK_PID_SETUP);
        if (nd != 0) {
            q->DataTd = (UCHAR)n;
            q->NData = (UCHAR)nd;
        }
        /* each brings its own toggle, the queue head's DTC being set (EHCI
           1.0, section 3.6.2): DATA1 first, flipped after an odd number of
           packets */
        done = 0;
        while (done < X->Length) {
            ULONG len = CtlPiece(X, done, mp);
            FillTd(q, n++, X->Phys + done, len, pid | tog);
            if ((len / mp) & 1) {
                tog ^= TOK_TOGGLE;
            }
            done += len;
        }
        FillTd(q, n++, 0, 0, ((X->Length == 0 || !X->DirIn) ? TOK_PID_IN : TOK_PID_OUT) | TOK_TOGGLE | TOK_IOC);
        /* a short packet in any of them goes on at STATUS (EHCI 1.0, section
           3.5.2) */
        for (i = 0; i < nd; i++) {
            q->Td[q->DataTd + i][1] = q->TdPhys[n - 1];
        }
    }
    for (i = 0; i + 1 < n; i++) {
        q->Td[i][0] = q->TdPhys[i + 1];
    }
    for (i = n; i < q->NTd; i++) {
        q->Td[i][2] = 0;
    }
    X->Hc[0] = (ULONG)n;

    first = q->TdPhys[0];
    q->Qh[5] = LINK_T;
    q->Qh[6] &= TOK_TOGGLE;
    q->Qh[4] = first;
    return USB_OK;
}

static int TokenStatus(ULONG tok)
{
    if (tok & TOK_BABBLE) {
        return USB_ERR_BABBLE;
    }
    if (tok & (TOK_DBERR | TOK_XACT | TOK_MMF)) {
        return ((tok >> 10) & 3) ? USB_ERR_STALL : USB_ERR_IO;
    }
    return ((tok >> 10) & 3) ? USB_ERR_STALL : USB_ERR_IO;
}

/* Only the token produced by the inactive dummy has this halted encoding.
   Any context, controller lock held. EHCI 1.0, section 3.5.3. */
static BOOLEAN DummyToken(ULONG tok)
{
    return (BOOLEAN)((tok & (TOK_ACTIVE | TOK_HALTED | TOK_CERR3 |
                             TOK_BABBLE | TOK_DBERR | TOK_XACT | TOK_MMF)) == TOK_HALTED);
}

/* Release the slots of a retired or unlinked request. Lock held. */
static void QueueFree(EQH *q, USB_XFER *x)
{
    ULONG i, slot = x->Hc[2];

    for (i = 0; i < x->Hc[0]; ++i) {
        ((volatile ULONG *)q->Td[slot])[2] = 0;
        q->Free[q->FreeN++] = (UCHAR)slot;
        slot = q->SlotNext[slot];
    }
    --q->Depth;
}

/* Any context, controller lock held. Only the oldest request is evaluated. */
static void CheckQueue(EQH *q)
{
    USB_XFER *x;

    while (q->Depth && !q->Stopped && (x = q->Pipe->Cur) != NULL && x->Hc[0] && !x->HwOff) {
        ULONG i, slot = x->Hc[2];
        ULONG actual = 0;
        ULONG errors = 0;
        int status = USB_OK;

        for (i = 0; i < x->Hc[0]; ++i) {
            ULONG tok = ((volatile ULONG *)q->Td[slot])[2];
            ULONG left = (tok >> 16) & 0x7fff;

            if ((tok & TOK_ACTIVE) || DummyToken(tok)) {
                return;
            }
            /* kept in the token when a later try went through (EHCI 1.0,
               section 3.5.3): what a hub that does not run an interrupt
               transaction late would show (record 0129) */
            if (tok & (TOK_XACT | TOK_MMF)) {
                errors++;
            }
            actual += q->TdLen[slot] - left;
            if (tok & TOK_HALTED) {
                status = TokenStatus(tok);
                break;
            }
            if (left) {
                break;
            }
            slot = q->SlotNext[slot];
        }
        /* once, with the request that ends */
        if (q->Tt != NULL && q->Tt->Before != 0) {
            q->Tt->Errors += errors;
        }
        QueueFree(q, x);
        UsbXferDone(x, status, actual);
        if (status != USB_OK) {
            if (status != USB_ERR_STALL) {
                UsbTtClearReport(q->Pipe);
            }
            if (q->Depth) {
                q->Stopped = 1;
            } else {
                QhIdle(q, FALSE);
            }
            return;
        }
    }
}

static void CheckQh(EQH *q)
{
    USB_XFER *X = q->Pipe->Cur;
    int n;
    int i;
    int passed;
    ULONG actual = 0;
    BOOLEAN control = (BOOLEAN)(q->Pipe->Type == USB_EP_CONTROL);

    /* a queue deferred by a Clear TT Buffer's hold was never given to
       this queue head: its transfers are not read here (record 0023,
       section 4.2) */
    if (X == NULL || (q->Pipe->TtHold & USB_TT_DEFERRED)) {
        return;
    }
    if (!control) {
        CheckQueue(q);
        return;
    }
    /* cancelled, its qTDs cleared by QhIdle */
    if (X->HwOff) {
        return;
    }
    n = (int)X->Hc[0];
    passed = n - 1;
    for (i = 0; i < n; i++) {
        ULONG tok = q->Td[i][2];
        ULONG left;
        BOOLEAN data = (BOOLEAN)(control && i >= q->DataTd && i < q->DataTd + q->NData);
        if (tok & TOK_ACTIVE) {
            return;
        }
        if (tok & TOK_HALTED) {
            UsbXferDone(X, TokenStatus(tok), actual);
            /* a halt that is not a stall (the error counter run out, or
               babble) may leave a transaction translator holding a buffer
               for a split control or bulk endpoint: the hub class clears it
               (record 0023, section 2) */
            if (TokenStatus(tok) != USB_ERR_STALL) {
                UsbTtClearReport(q->Pipe);
            }
            QhIdle(q, FALSE);
            return;
        }
        left = (tok >> 16) & 0x7FFF;
        if (!control || data) {
            actual += q->TdLen[i] - left;
        }
        if (left != 0 && i + 1 < n) {
            if (data) {
                /* a short packet: the controller goes to STATUS by the
                   alternate next pointer (EHCI 1.0, section 4.10.2) and
                   executes none of the data qTDs between (design record
                   0055, section 3.2) */
                passed = i + 1;
                i = n - 2;
                continue;
            }
            UsbXferDone(X, USB_OK, actual);
            QhIdle(q, FALSE);
            return;
        }
    }
    /* those passed over, still Active and out of the controller's reach now
       that STATUS has retired, are left inactive, as QhIdle leaves them */
    for (i = passed; i < n - 1; i++) {
        q->Td[i][2] = 0;
    }
    UsbXferDone(X, USB_OK, actual);
}

/*
 * Ends the transfers of a pipe of a failed controller with USB_ERR_IO; one
 * on client pages is held instead while the controller's halt is not seen
 * (record 0016's Held). Lock held.
 */
static void FailPipe(EHC *e, USB_PIPE *p, BOOLEAN Halted)
{
    while (p->Cur != NULL) {
        USB_XFER *x = p->Cur;
        if (!Halted && x->Pfn != NULL) {
            p->Cur = x->QNext;
            if (p->Cur == NULL) {
                p->Tail = NULL;
            }
            /* a client's request held kept, as QhKeep holds it */
            x->QNext = NULL;
            if (UsbXferHold(e->Hc, x)) {
                continue;
            }
            x->QNext = e->Held;
            e->Held = x;
        } else {
            UsbXferDone(x, USB_ERR_IO, 0);
        }
    }
}

/*
 * A fatal controller error, Host System Error (EHCI 1.0, section 2.3.2:
 * the controller clears Run/Stop itself). Logged once, its interrupts
 * masked, halted within 2 ms (16 microframes, section 2.3.1), counted in
 * stalls since the lock is held, or its memory kept (DmaKept); marked
 * failed, and every transfer on its schedule ended with USB_ERR_IO, with
 * those held for record 0016 once the halt is seen. Its ports then read
 * empty, so the worker removes every device behind it. No recovery (record
 * 0018). Why NULL for that error; else the cause the poll found, a frame
 * counter that stopped (design record 0074, section 4). Deferred context,
 * lock held (the poll).
 */
static void EhciFail(EHC *e, ULONG Sts, const char *Why)
{
    USB_HC *hc = e->Hc;
    BOOLEAN halted = FALSE;
    ULONG cmd;
    ULONG i;
    EQH *q;
    EISO *iso;

    UsbLog(LOG_ERR, "ehci: %s (status %08x); controller failed\n", Why != NULL ? Why : "host system error", Sts);
    e->CoreHalt = 1;                /* the core's mark, under the lock (design record 0056, section 5.7) */
    OpWr(e, EOP_USBINTR, 0);
    cmd = OpRd(e, EOP_USBCMD);
    if (cmd != 0xFFFFFFFF) {
        OpWr(e, EOP_USBCMD, cmd & ~(CMD_RS | CMD_PSE | CMD_ASE));
        for (i = 0; i <= 20; i++) {
            ULONG s = OpRd(e, EOP_USBSTS);
            if (s == 0xFFFFFFFF) {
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
        UsbLog(LOG_ERR, "ehci: did not halt after the error; its memory kept\n");
    }
    hc->Failed = 1;
    for (q = e->AsyncHead.Next; q != NULL; q = q->Next) {
        FailPipe(e, q->Pipe, halted);
    }
    for (q = e->IntHead.Next; q != NULL; q = q->Next) {
        FailPipe(e, q->Pipe, halted);
    }
    for (iso = e->IsoList; iso != NULL; iso = iso->Next) {
        FailPipe(e, iso->Pipe, halted);
    }
    while (halted && e->Held != NULL) {
        USB_XFER *x = e->Held;
        USB_PIPE *p = x->Pipe;
        e->Held = x->QNext;
        x->QNext = NULL;
        x->Pipe = NULL;
        UsbXferDone(x, USB_ERR_IO, 0);
        x->Pipe = p;
    }
}

/* The frame counter's watch (design record 0074, section 4): FRINDEX
   counts each microframe while Run/Stop is set and the controller is not
   halted (EHCI 1.0, sections 2.3.1, 2.3.2 and 2.3.4); then its reading
   unchanged over 250 ms that the passes saw, and over the stalls of three
   of them (design record 0125; Gone: a read of all ones in them), is a
   controller that stopped without saying so, which no status bit reports.
   TRUE then, logged; the poll fails the controller. A controller marked asleep is not polled. Deferred context,
   lock held (the poll). */
static BOOLEAN EhciFrameStopped(EHC *e, ULONG Sts, BOOLEAN *Gone)
{
    ULONG cmd = OpRd(e, EOP_USBCMD);
    ULONG fr = OpRd(e, EOP_FRINDEX);
    ULONG again;
    BOOLEAN counts;
    BOOLEAN moved = FALSE;
    int i;

    counts = (BOOLEAN)(cmd != 0xFFFFFFFF && fr != 0xFFFFFFFF && (cmd & CMD_RS) && !(Sts & STS_HALTED));
    if (!UsbFrameWatch(&e->Hc->FrameWatch, counts, fr & 0x3FFF, OsTimeMs())) {
        return FALSE;
    }
    for (i = 0; i < USB_FRAME_STALLS && !moved; i++) {
        OsStallUs(100);
        again = OpRd(e, EOP_FRINDEX);
        if (again == 0xFFFFFFFF) {
            /* gone: this pass does nothing more, the next one reads it in
               the status */
            *Gone = TRUE;
            e->Hc->FrameWatch.Synced = 0;
            return FALSE;
        }
        moved = (BOOLEAN)((again & 0x3FFF) != (fr & 0x3FFF));
    }
    if (!UsbFrameProved(&e->Hc->FrameWatch, moved)) {
        return FALSE;
    }
    UsbLog(LOG_ERR, "ehci: frame counter stopped at %04x for %u ms (command %08x)\n", fr & 0x3FFF,
           (unsigned)e->Hc->FrameWatch.Seen, cmd);
    return TRUE;
}

static void EhciPoll(USB_HC *Hc)
{
    BOOLEAN gone = FALSE;
    EHC *e = EHCP(Hc);
    EQH *q;
    ULONG sts;

    /* Deferred context, controller lock held. An asleep controller
       cannot service register accesses (design record 0042, section 5.1). */
    if (e == NULL || Hc->Removed || Hc->Failed || e->Asleep) {
        return;
    }
    /* USBSTS reading all ones is the conventional sign of a controller
       that no longer answers (removed, powered off, or its decoding
       disabled): bits 31:16, 11:6 are reserved and "should be set to zero"
       (EHCI 1.0, section 2.3.2). The controller is marked removed, as a
       removal marks it, and left alone; from then on its ports read empty,
       so the worker removes every device behind it. It is marked kept in
       the same hold of the lock, as every core marks a controller it finds
       removed: its halt cannot be read (design record 0041, question
       202) */
    sts = OpRd(e, EOP_USBSTS);
    if (sts == 0xFFFFFFFF) {
        Hc->Removed = 1;
        Hc->DmaKept = 1;
        UsbLog(LOG_ERR, "ehci: controller gone (status %08x)\n", sts);
        return;
    }
    /* a fatal error, kept by the handler or read here with interrupts off,
       fails the controller (record 0018) */
    /* the handler's word taken by an exchange (design record 0056, section
       5.4): an error it publishes after this is seen at the next poll */
    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0 || (sts & STS_HSE & ~e->IrqEnable)) {
        if (sts & STS_HSE) {
            OpWr(e, EOP_USBSTS, STS_HSE);
        }
        EhciFail(e, sts, NULL);
        return;
    }
    if (EhciFrameStopped(e, sts, &gone)) {
        EhciFail(e, sts, "frame counter stopped");
        return;
    }
    if (gone) {
        return;
    }
    for (q = e->AsyncHead.Next; q != NULL; q = q->Next) {
        CheckQh(q);
        QueueProbe(q, Hc->FrameWatch.Last, TRUE);
    }
    for (q = e->IntHead.Next; q != NULL; q = q->Next) {
        CheckQh(q);
        QueueProbe(q, Hc->FrameWatch.Last, TRUE);
    }
    IsoPoll(e);
    if (!Hc->Irq.Live) {
        sts &= ~e->IrqEnable & (STS_USBINT | STS_ERR | STS_PCD);
        if (sts) {
            OpWr(e, EOP_USBSTS, sts);
        }
    }
}

/* Return the first runnable slot for a swallowed overlay, or -1.
   Lock held. A stopped endpoint or an active overlay needs no refresh. */
static int RefreshSlot(EQH *q, BOOLEAN Persistent)
{
    volatile ULONG *qh = q->Qh;
    USB_XFER *x = q->Pipe->Cur;
    ULONG slot, i;

    if (!q->Depth || q->Stopped || q->TtPaused || !x || x->HwOff || (qh[6] & TOK_ACTIVE)) {
        return -1;
    }
    slot = x->Hc[2];
    for (i = 0; i < x->Hc[0]; ++i) {
        ULONG tok = ((volatile ULONG *)q->Td[slot])[2];

        if (DummyToken(tok) && qh[3] == q->TdPhys[slot]) {
            return (int)slot;
        }
        if (tok & TOK_ACTIVE) {
            if (!(qh[6] & TOK_HALTED) && (qh[4] & LINK_T)) {
                return (int)slot;
            }
            if (Persistent && qh[3] == q->TdPhys[slot]) {
                return (int)slot;
            }
            return -1;
        }
        slot = q->SlotNext[slot];
    }
    return -1;
}

/* Poll only owes work. Use the timestamp of the poll's frame watch.
   Lock held. */
static void QueueProbe(EQH *q, ULONG now, BOOLEAN Poll)
{
    ULONG current;
    int slot;

    if (q->Pipe->Type == USB_EP_CONTROL || q->RefreshOwed) {
        return;
    }
    slot = RefreshSlot(q, Poll);
    if (slot < 0) {
        if (Poll) {
            q->ProbeCurrent = 0;
        }
        return;
    }
    current = q->TdPhys[slot];
    if (RefreshSlot(q, FALSE) >= 0 ||
        (Poll && q->ProbeCurrent == current && now - q->ProbeAt >= q->ProbeDelay)) {
        q->RefreshOwed = 1;
        HsWake(q->Pipe->Dev->Hc);
    } else if (Poll && q->ProbeCurrent != current) {
        q->ProbeCurrent = current;
        q->ProbeAt = now;
    }
}

/* Interrupt context, no lock taken. */
static BOOLEAN EhciInterrupt(USB_HC *Hc)
{
    EHC *e = EHCP(Hc);
    ULONG sts;

    /* Suspend proves USBINTR masked before publishing the sleep gate. */
    if (e == NULL || Hc->Removed || Hc->Retired || !e->IrqEnable ||
        e->Asleep || (Hc->Sleeping && !e->IrqResumed)) {
        return FALSE;
    }
    /* ON enables only STS_INTR. A valid partial OFF read can leave
       PCD, FLR or IAA enabled as well (EHCI 1.0, section 2.3.3). */
    sts = OpRd(e, EOP_USBSTS);
    if (sts == 0xFFFFFFFF) {
        return FALSE;
    }
    sts &= e->IrqEnable;
    if (sts == 0) {
        return FALSE;
    }
    if (sts & STS_IAA) {
        /* A waiter that sees USBSTS cleared must be able to see the answer. */
        (void)RdcuSvcAtomicXchg(&e->IrqAdvance, 1);
    }
    OpWr(e, EOP_USBSTS, sts);
    if (sts & STS_HSE) {
        (void)RdcuSvcAtomicXchg(&e->FatalWord, 1);  /* for the poll (design record 0056, section 5.4) */
    }
    return TRUE;
}

/* Work context, lock held and unlink proven. Cached links can survive
   completion of the predecessor, so repair them independently of its TDs. */
static void QueueRemove(EQH *q, USB_XFER *x, USB_XFER *prev)
{
    volatile ULONG *qh = q->Qh;
    ULONG first = q->TdPhys[x->Hc[2]];
    ULONG after = q->TdPhys[x->Hc[3]];
    ULONG i, slot = x->Hc[2];
    BOOLEAN current = FALSE;

    for (i = 0; i < x->Hc[0]; ++i) {
        if (qh[3] == q->TdPhys[slot]) {
            current = TRUE;
        }
        slot = q->SlotNext[slot];
    }
    if (qh[4] == first) {
        qh[4] = after;
    }
    if (qh[5] == first) {
        qh[5] = after;
    }
    if (current) {
        qh[3] = 0;
        qh[4] = after;
        qh[5] = LINK_T;
        qh[6] &= TOK_TOGGLE | ((q->Stopped || q->TtPaused) ? TOK_HALTED : 0);
    }
    if (prev) {
        slot = prev->Hc[2];
        for (i = 0; i < prev->Hc[0]; ++i) {
            volatile ULONG *td = q->Td[slot];

            if (prev->DirIn) {
                td[1] = after;
            }
            if (i + 1 == prev->Hc[0]) {
                td[0] = after;
                q->SlotNext[slot] = (UCHAR)x->Hc[3];
            }
            slot = q->SlotNext[slot];
        }
        prev->Hc[3] = x->Hc[3];
    }
    QueueFree(q, x);
    x->HwOff = 1;
}

/* Work context, no lock held. QhKeep owns client-page retention. */
static void EndUnlinkedPipe(USB_PIPE *p)
{
    USB_HC *hc = p->Dev->Hc;
    OS_IRQL irql = HsLock(hc);

    while (p->Cur) {
        UsbXferDone(p->Cur, USB_ERR_ABORTED, 0);
    }
    HsUnlock(hc, irql);
    /* the callbacks are a deferred run's, which a refresh has no other way
       to ask for; a cancel's HwPart may ask as well, to no harm */
    HsKick(hc);
}

static void EhciCancel(USB_PIPE *Pipe);

/* Work context, no lock held, serialized with the schedule's owners. */
static void EhciCancelMarked(USB_PIPE *p)
{
    USB_HC *hc = p->Dev->Hc;
    EHC *e = EHCP(hc);
    EQH *q = p->HcPriv;
    USB_XFER *x, *prev = NULL;
    BOOLEAN ttRetry = FALSE;
    OS_IRQL irql;

    if (p->Type == USB_EP_CONTROL || p->Type == USB_EP_ISOCH) {
        EhciCancel(p);
        irql = HsLock(hc);
        for (x = p->Cur; x != NULL; x = x->QNext) {
            if (x->Marked) {
                x->HwOff = 1;
            }
        }
        HsUnlock(hc, irql);
        return;
    }
    if (!q) {
        EndUnlinkedPipe(p);
        return;
    }
    if (!QhUnlink(e, q)) {
        QhKeep(e, q);
        EndUnlinkedPipe(p);
        return;
    }
    irql = HsLock(hc);
    CheckQh(q);
    for (x = p->Cur; x != NULL; x = x->QNext) {
        if (x->Marked && !x->HwOff) {
            if (x == p->Cur && !q->Stopped && !q->TtPaused) {
                USB_DEV *hub = p->Dev->TtHub;

                UsbTtClearReport(p);
                ttRetry = (BOOLEAN)(p->Type == USB_EP_BULK && hub != NULL &&
                                    hub->Hub != NULL && !hub->Gone &&
                                    !(p->TtHold & USB_TT_HELD));
            }
            QueueRemove(q, x, prev);
        } else if (!x->HwOff) {
            prev = x;
        }
    }
    if (!q->Depth) {
        QhIdle(q, FALSE);
    } else if (!q->Stopped && ((p->TtHold & USB_TT_HELD) || ttRetry)) {
        /* No survivor may issue a start-split while the TT holds the
           cancelled transaction (records 0023 and 0117). */
        q->TtPaused = ttRetry ? EHCI_TT_RETRY : EHCI_TT_HELD;
        q->RefreshOwed = 0;
        q->ProbeCurrent = 0;
        q->Qh[6] = (q->Qh[6] & TOK_TOGGLE) | TOK_HALTED;
    }
    HsOrder();
    HsUnlock(hc, irql);
    QhLink(e, q);
}

static void EhciCancel(USB_PIPE *Pipe)
{
    EHC *e = EHCP(Pipe->Dev->Hc);
    EQH *q = (EQH *)Pipe->HcPriv;
    OS_IRQL irql;

    if (q == NULL) {
        return;
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        IsoCancel(e, (EISO *)q);
        return;
    }
    if (!QhUnlink(e, q)) {
        QhKeep(e, q);
        if (Pipe->Type != USB_EP_CONTROL) {
            EndUnlinkedPipe(Pipe);
        }
        return;
    }
    irql = HsLock(Pipe->Dev->Hc);
    CheckQh(q);
    /* CheckQh leaves the transfer on the pipe only while a qTD of it is
       still active: a split may be in progress, its start-split taken by
       the translator, whose buffer the hub class then clears (record 0023,
       section 2 and question 3) */
    if (Pipe->Cur != NULL) {
        UsbTtClearReport(Pipe);
    }
    CancelOff(Pipe);
    QhIdle(q, FALSE);
    HsUnlock(Pipe->Dev->Hc, irql);
    QhLink(e, q);
}

static int EhciPipeReset(USB_PIPE *Pipe)
{
    EHC *e = EHCP(Pipe->Dev->Hc);
    EQH *q = (EQH *)Pipe->HcPriv;

    if (q == NULL) {
        return USB_ERR_NODEV;
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        IsoCancel(e, (EISO *)q);
        return USB_OK;
    }
    if (!QhUnlink(e, q)) {
        QhKeep(e, q);
        return USB_ERR_NODEV;
    }
    QhIdle(q, TRUE);
    QhLink(e, q);
    return USB_OK;
}

static int EhciDevInit(USB_DEV *Dev)
{
    (void)Dev;
    return USB_OK;
}

/* a hub's device freed: its translators' budgets, its single TT's or each
   port's (record 0046, section 4), each kept while a split pipe behind it
   is still charged to it, are no longer found for it, nor for a device
   later in its slot (record 0022, section 2.4). Worker context, no lock
   held. */
static void EhciDevFree(USB_DEV *Dev)
{
    EHC *e = EHCP(Dev->Hc);
    ETT *t;
    OS_IRQL irql;

    if (e == NULL || !Dev->IsHub) {
        return;
    }
    irql = HsLock(Dev->Hc);
    for (t = e->Tts; t != NULL; t = t->Next) {
        if (t->Hub == Dev) {
            t->Hub = NULL;
        }
    }
    HsUnlock(Dev->Hc, irql);
}

/* Called only after every device/pipe is detached. Verify that DMA is
 * halted before returning private allocations. Work context, no lock held. */
static int EhciRelease(USB_HC *Hc)
{
    EHC *e = EHCP(Hc);
    ULONG i;
    ULONG sts;
    if (e == NULL) return USB_OK;
    /* a register user still counted (the host's halt in its loop, after a
       drain that ran out): nothing is freed while it may read EHC (design
       record 0042, section 4.1; question 195) */
    {
        OS_IRQL irql = HsLock(Hc);
        ULONG users = e->RegUsers;
        HsUnlock(Hc, irql);
        if (users != 0) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);
    }
    /* removed, or its halt not seen: the controller may still master this
       memory, which is kept for the rest of the run, nothing read or freed
       (records 0012 and 0016) */
    if (Hc->Removed || Hc->DmaKept) {
        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);
    }
    if (Hc->Running) return UsbCtlKeepRelease(Hc, USB_ERR_IO);
    sts = OpRd(e, EOP_USBSTS);
    if (sts == 0xFFFFFFFF || !(sts & STS_HALTED)) {
        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);
    }
    if (e->AsyncHead.Next != NULL || e->IntHead.Next != NULL || e->IsoList != NULL) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);
    /* halted: what an unanswered doorbell kept goes back (record 0016) */
    EndHeld(e);
    while (e->Kept != NULL) {
        EQH *q = e->Kept;
        e->Kept = q->Next;
        QhFree(Hc, q);
        OsFree(q);
    }
    /* a translator's budget still held by a kept queue head (record 0022) */
    while (e->Tts != NULL) {
        ETT *tt = e->Tts;
        e->Tts = tt->Next;
        OsFree(tt);
    }
    /* out of the seam's reach before its memory goes: UsbXferRetained
       reads Priv with the lock held, at any time, so it is cleared under
       the lock and nothing is freed while a query may still hold it
       (record 0036) */
    {
        OS_IRQL irql = HsLock(Hc);
        /* the start ended; EHC and IsoFirst stay, made at the create
           (design record 0056, section 5.6) */
        e->Started = 0;
        e->IsoQueueMs = 0;
        HsUnlock(Hc, irql);
    }
    QhFree(Hc, &e->AsyncHead);
    for (i = 0; i < USB_SCHED_NODES; i++) {
        HsDmaFree(Hc, e->Tree[i], QH_SIZE);
    }
    HsDmaFree(Hc, e->StopTd, TD_SIZE);
    HsDmaFree(Hc, e->Frames, EHCI_FRAME_BYTES);
    return USB_OK;
}

/*
 * The halt at the host's request (UsbHaltController; record 0018, section
 * 7): Run/Stop and both schedule enables cleared and the halt waited for in 500 stalls of 100 us, counted, not
 * timed. No memory is touched: the worker may be inside any call on this
 * controller. The lock is taken at the entry to set HostHalt, so that the
 * doorbell's read-modify-write of the command register, made under the
 * lock, either ends before it (and the Run/Stop it wrote is cleared by the
 * loop) or sees the mark and writes nothing: no write undoes the halt after
 * it is reported. Each pass that reads Run/Stop set writes it clear again,
 * and the halt is taken only with Run/Stop read clear. USB_OK when seen;
 * else DmaKept set, USB_ERR_DMAKEPT. Any thread that may stall, no lock
 * held.
 *
 * Beside a suspend and a resume (design record 0042, section 5.1, "The
 * host's halt"; question 195): HostHalt is set in the hold
 * at its entry and never cleared, so that no resume runs again the
 * controller the host halted; a controller marked asleep (seen halted by
 * a suspend, not run since, perhaps in a low-power state) is answered
 * USB_OK with no register touched; otherwise the halt is counted in
 * RegUsers, which the suspend and the resume drain and EhciRelease reads,
 * until it returns. Each pass of its loop reads Retired and Removed and
 * makes its accesses with the lock held, its stalls outside it, so that a
 * controller retired and its window unmapped after a drain that ran out
 * meets no access.
 */
/*
 * The contract build (design record 0056, section 5.7): no lock. 1:
 * HostHalt published by an exchange, its first act. 2: RegUsers raised,
 * so that a suspend does not answer while the halt is in its loop. 3: the
 * turns already begun (CtlWriters) drained in stalls of 10 us, at most
 * 100; one not ended by then leaves the halt not proven, the memory kept
 * (the table's member gives the notice). 4: only then Asleep read: set,
 * not proven, the memory kept, no register touched (question 1143: the
 * firmware may have run the controller in the sleep); clear, Run/Stop and both enables
 * cleared and the halt taken, in 500 stalls of 100 us, registers only.
 * RegUsers lowered last. Removed is read without the lock: at worst one
 * access to a window still mapped, since the release cannot run beside
 * it. Any thread that may stall.
 */
static int EhciHaltNow(USB_HC *Hc)
{
    EHC *e = EHCP(Hc);
    ULONG i;

    if (e == NULL) {
        return USB_OK;
    }
    (void)RdcuSvcAtomicXchg(&e->HostHalt, 1);
    (void)RdcuSvcAtomicAdd(&e->RegUsers, 1);
    for (i = 0; e->CtlWriters != 0; i++) {
        if (i >= 100) {
            Hc->DmaKept = 1;
            (void)RdcuSvcAtomicAdd(&e->RegUsers, -1);
            UsbLog(LOG_ERR, "ehci: a write of USBCMD did not end at the host's halt; its memory kept\n");
            return USB_ERR_DMAKEPT;
        }
        OsStallUs(10);
    }
    if (e->Asleep) {
        /* no register touched, and no proof: the firmware may have run the
           controller in the sleep, before a resume's first turn (question
           1143) */
        Hc->DmaKept = 1;
        (void)RdcuSvcAtomicAdd(&e->RegUsers, -1);
        UsbLog(LOG_ERR, "ehci: asleep at the host's halt; not proven, its memory kept\n");
        return USB_ERR_DMAKEPT;
    }
    for (i = 0; i <= 500; i++) {
        ULONG cmd;
        ULONG sts;
        if (Hc->Removed) {
            break;
        }
        cmd = OpRd(e, EOP_USBCMD);
        sts = OpRd(e, EOP_USBSTS);
        if (cmd == 0xFFFFFFFF || sts == 0xFFFFFFFF) {
            break;
        }
        if (!(cmd & CMD_RS) && (sts & STS_HALTED)) {
            (void)RdcuSvcAtomicAdd(&e->RegUsers, -1);
            return USB_OK;
        }
        if (cmd & (CMD_RS | CMD_PSE | CMD_ASE)) {
            OpWr(e, EOP_USBCMD, cmd & ~(CMD_RS | CMD_PSE | CMD_ASE));
        }
        OsStallUs(100);
    }
    Hc->DmaKept = 1;
    (void)RdcuSvcAtomicAdd(&e->RegUsers, -1);
    UsbLog(LOG_ERR, "ehci: did not halt at the host's request; its memory kept\n");
    return USB_ERR_DMAKEPT;
}

/* ------------------------------------------------------------------ */
/* Suspend and resume with the devices kept (design record 0042)        */
/* ------------------------------------------------------------------ */

/* the controller read all ones during a suspend or a resume: marked
   removed and kept in one hold, as the poll marks it (record 0041,
   question 202); USB_ERR_NODEV. No lock held. */
static int SleepGone(EHC *e, ULONG Sts)
{
    OS_IRQL irql = HsLock(e->Hc);

    e->Hc->Removed = 1;
    e->Hc->DmaKept = 1;
    HsUnlock(e->Hc, irql);
    UsbLog(LOG_ERR, "ehci: controller gone (status %08x)\n", Sts);
    return USB_ERR_NODEV;
}

/* the answer for a controller failed, kept or halted at the host's request
   since the suspend, or USB_OK; read at each hold of the suspend and the
   resume and before each of their answers, so that a halt the host asked
   for is never answered as anything else (section 5.1). Lock held. */
static int SleepRefused(EHC *e)
{
    if (e->HostHalt || e->Hc->Failed || e->Hc->DmaKept) {
        return e->Hc->DmaKept ? USB_ERR_DMAKEPT : USB_ERR_IO;
    }
    return USB_OK;
}

/* what refuses a turn of the suspend or the resume (design record 0056,
   section 5.7): SleepRefused's answer, or USB_ERR_IO for CoreHalt alone,
   the core's halt that marks no failure (the resume's, when the
   controller did not run). Lock held. */
static int TurnRefused(EHC *e)
{
    int r = SleepRefused(e);

    if (r == USB_OK && e->CoreHalt) {
        r = USB_ERR_IO;
    }
    return r;
}

/* a write of PORTSC by the resume, made under the lock only while no halt
   the host asked for is marked: the halt's passes are under the lock too,
   so a halt either ends its pass before the write or finds it made, and no
   Force Port Resume is ended on a controller the host halted. FALSE, nothing
   written, once HostHalt is set (design record 0042, section 5.1). No lock
   held. */
static BOOLEAN SleepPortWr(EHC *e, int Port, ULONG Val)
{
    OS_IRQL irql = HsLock(e->Hc);

    if (e->HostHalt) {
        HsUnlock(e->Hc, irql);
        return FALSE;
    }
    OpWr(e, EOP_PORTSC(Port), Val);
    HsUnlock(e->Hc, irql);
    return TRUE;
}

/* Controller lock held. */
static void EhciSleepMarks(USB_HC *Hc, UCHAR Mark);

/* Interrupt context inside HsIrqSync, controller lock held.
   Complete the USBINTR write (EHCI 1.0, section 2.3.3) before the
   sleep gate can decline an IRQ. */
static RDCU_U32 EhciSuspendMask(void *Ctx)
{
    EHC *e = (EHC *)Ctx;

    OpWr(e, EOP_USBINTR, 0);
    return OpRd(e, EOP_USBINTR);
}

/*
 * The suspend (design record 0042, section 5.1; EHCI 1.0, sections 4.3 and
 * 4.14): the interrupts masked and their causes acknowledged, the
 * schedules off, each enabled port the EHCI owns suspended, Run/Stop
 * cleared and the halt seen, the queue heads read once more, isochronous
 * and held transfers ended as aborted, Asleep set, and the counted
 * register users drained on every path once the marks are set.
 * Suspending is set before the first write of USBCMD and each write
 * of it is a read-modify-write under the lock, so that no doorbell runs
 * the controller again after its halt. CONFIGFLAG, the list bases and bus
 * mastering are not written. USB_OK; USB_ERR_DMAKEPT, the halt not seen
 * or the drain run out (DmaKept set); USB_ERR_IO, a host system error
 * pending (failed), an unproven interrupt mask or a halt the host asked
 * for; USB_ERR_NODEV for all-ones status (marked removed). Work context,
 * no lock held; may wait, typically a few milliseconds, at worst about
 * 175 ms.
 */
static int EhciSuspend(USB_HC *Hc)
{
    EHC *e = EHCP(Hc);
    OS_IRQL irql;
    ULONG sts;
    ULONG intr;
    ULONG cmd;
    ULONG sc;
    ULONG mask = 0;
    ULONG left = 0;
    HS_SEEN seen;
    ULONG n = 0;
    int port;
    int w;
    int r = USB_OK;
    EQH *q;
    EISO *iso;

    if (e == NULL) {
        return USB_ERR_NODEV;
    }
    /* 1: prove the interrupt mask before publishing the sleep marks.
       Acknowledge causes so a level-triggered shared line stays quiet
       through sleep (EHCI 1.0, sections 2.3.2 and 4.15). A host system
       error here fails the controller (record 0018). */
    irql = HsLock(Hc);
    r = SleepRefused(e);
    if (r != USB_OK) {
        HsUnlock(Hc, irql);
        goto out;
    }
    intr = HsIrqSync(Hc, EhciSuspendMask, e);
    sts = OpRd(e, EOP_USBSTS);
    if (sts == 0xFFFFFFFF) {
        HsUnlock(Hc, irql);
        r = SleepGone(e, sts);
        goto out;
    }
    if (intr == 0xFFFFFFFF || (intr & INTR_CAUSES)) {
        HsUnlock(Hc, irql);
        r = USB_ERR_IO;
        goto out;
    }
    EhciSleepMarks(Hc, USB_SLEEP_KEPT);
    e->Suspending = 1;
    OpWr(e, EOP_USBSTS, sts & STS_ACK_MASK);
    /* the error the handler acknowledged and kept (Fatal) as well as one
       still pending */
    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0 || (sts & STS_HSE)) {
        EhciFail(e, sts, NULL);
        HsUnlock(Hc, irql);
        r = Hc->DmaKept ? USB_ERR_DMAKEPT : USB_ERR_IO;
        goto out;
    }
    HsUnlock(Hc, irql);
    /* 2: the schedules off, Run/Stop kept, their status waited for, up to
       20 ms; not seen, the halt that follows stops both */
    /* a turn (design record 0056, section 5.7): Run/Stop written back as
       read, so not after a halt began; refused by HostHalt and CoreHalt,
       not by Suspending, its own */
    irql = HsLock(Hc);
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, 1);
    r = TurnRefused(e);
    if (r != USB_OK) {
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
        HsUnlock(Hc, irql);
        goto out;
    }
    cmd = OpRd(e, EOP_USBCMD);
    if (cmd == 0xFFFFFFFF) {
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
        HsUnlock(Hc, irql);
        r = SleepGone(e, cmd);
        goto out;
    }
    OpWr(e, EOP_USBCMD, cmd & ~CMD_SCHED);
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
    HsUnlock(Hc, irql);
    w = WaitOpGone(e, EOP_USBSTS, STS_PSS | STS_ASS, 0, 20);
    if (w < 0) {
        r = SleepGone(e, 0xFFFFFFFF);
        goto out;
    }
    if (w == 0) {
        UsbLog(LOG_ERR, "ehci: schedules not seen off at the suspend; halting all the same\n");
    }
    /* 3: each port the EHCI owns that is enabled and not suspended written
       with Suspend 1, its change bits 0 (EHCI 1.0, section 4.3.1); a
       companion's port is the companion's. Every one written first, then
       read until each reads Suspend 1, up to 5 ms for all of them */
    irql = HsLock(Hc);
    r = SleepRefused(e);
    HsUnlock(Hc, irql);
    if (r != USB_OK) {
        goto out;
    }
    for (port = 1; port <= Hc->NumPorts; port++) {
        sc = OpRd(e, EOP_PORTSC(port));
        if (sc == 0xFFFFFFFF) {
            r = SleepGone(e, sc);
            goto out;
        }
        if (!(sc & PORT_OWNER) && (sc & PORT_PED) && !(sc & PORT_SUSPEND)) {
            OpWr(e, EOP_PORTSC(port), (sc & ~PORT_RWC) | PORT_SUSPEND);
            mask |= 1UL << port;
        }
    }
    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        left = 0;
        for (port = 1; port <= Hc->NumPorts; port++) {
            if (!(mask & (1UL << port))) {
                continue;
            }
            sc = OpRd(e, EOP_PORTSC(port));
            if (sc == 0xFFFFFFFF) {
                r = SleepGone(e, sc);
                goto out;
            }
            if (!(sc & PORT_SUSPEND)) {
                left |= 1UL << port;
            }
        }
        if (left == 0 || HsSeenMs(&seen, OsTimeMs(), 5 + 1) > 5) {
            break;
        }
        OsStallUs(100);
    }
    for (port = 1; port <= Hc->NumPorts; port++) {
        if (mask & (1UL << port)) {
            n++;
            if (left & (1UL << port)) {
                UsbLog(LOG_ERR, "ehci: port %d did not read suspended\n", port);
            }
        }
    }
    e->SuspendAt = OsTimeMs();
    /* 4: Run/Stop cleared under the lock and the halt waited for, up to
       50 ms (section 2.3.1: within 16 microframes); seen, the causes the
       last microframes set acknowledged */
    /* a turn, as at step 2 (design record 0056, section 5.7) */
    irql = HsLock(Hc);
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, 1);
    r = TurnRefused(e);
    if (r != USB_OK) {
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
        HsUnlock(Hc, irql);
        goto out;
    }
    cmd = OpRd(e, EOP_USBCMD);
    if (cmd == 0xFFFFFFFF) {
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
        HsUnlock(Hc, irql);
        r = SleepGone(e, cmd);
        goto out;
    }
    OpWr(e, EOP_USBCMD, cmd & ~(CMD_RS | CMD_SCHED));
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
    HsUnlock(Hc, irql);
    w = WaitOpGone(e, EOP_USBSTS, STS_HALTED, STS_HALTED, 50);
    if (w < 0) {
        r = SleepGone(e, 0xFFFFFFFF);
        goto out;
    }
    if (w == 0) {
        Hc->DmaKept = 1;
        UsbLog(LOG_ERR, "ehci: did not halt at the suspend (status %08x); its memory kept\n", OpRd(e, EOP_USBSTS));
        r = USB_ERR_DMAKEPT;
        goto out;
    }
    sts = OpRd(e, EOP_USBSTS);
    if (sts == 0xFFFFFFFF) {
        r = SleepGone(e, sts);
        goto out;
    }
    OpWr(e, EOP_USBSTS, sts & STS_ACK_MASK);
    /* a host system error raised since step 1, pending or kept by a handler
       already past its check, fails the controller as at step 1: it is not
       acknowledged away (record 0018) */
    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0 || (sts & STS_HSE)) {
        irql = HsLock(Hc);
        EhciFail(e, sts, NULL);
        HsUnlock(Hc, irql);
        r = Hc->DmaKept ? USB_ERR_DMAKEPT : USB_ERR_IO;
        goto out;
    }
    /* 5: the halt seen: every queue head read once more, so that a
       transfer the controller finished before it halted ends now;
       isochronous descriptors unlinked in memory and their transfers ended
       as aborted, the frames they were placed in passing in the sleep
       (section 6); the held transfers ended as aborted, the halt the proof
       record 0016 waits for; then Asleep */
    irql = HsLock(Hc);
    r = SleepRefused(e);
    if (r == USB_OK && RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0) {
        EhciFail(e, sts, NULL);
        r = Hc->DmaKept ? USB_ERR_DMAKEPT : USB_ERR_IO;
    }
    if (r != USB_OK) {
        HsUnlock(Hc, irql);
        goto out;
    }
    for (q = e->AsyncHead.Next; q != NULL; q = q->Next) {
        CheckQh(q);
    }
    for (q = e->IntHead.Next; q != NULL; q = q->Next) {
        CheckQh(q);
    }
    for (iso = e->IsoList; iso != NULL; iso = iso->Next) {
        USB_XFER *x;
        IsoUnlinkAll(e, iso);
        while ((x = iso->Pipe->Cur) != NULL && x->Busy) {
            UsbXferDone(x, USB_ERR_ABORTED, 0);
        }
    }
    EndHeldLocked(e);
    /* by an exchange before the drain reads RegUsers, which the host's halt
       raises before it reads Asleep (design record 0056, section 5.7) */
    (void)RdcuSvcAtomicXchg(&e->Asleep, 1);
    HsUnlock(Hc, irql);
out:
    /* 6: the counted users drained, on this path and on every failure
       alike (section 4.1); then the host's halt read */
    if (!DrainUsers(e)) {
        r = USB_ERR_DMAKEPT;
    }
    irql = HsLock(Hc);
    if (r == USB_OK) {
        r = SleepRefused(e);
    }
    HsUnlock(Hc, irql);
    if (r == USB_OK) {
        UsbLog(LOG_INFO, "ehci: suspended, %u port(s) suspended\n", n);
    }
    return r;
}

/* Interrupt context inside HsIrqSync, controller lock held.
   Work and polling stay asleep until the retained devices are checked. */
static RDCU_U32 EhciResumeIrq(void *Ctx)
{
    EHC *e = (EHC *)Ctx;

    (void)RdcuSvcAtomicXchg(&e->Asleep, 0);
    e->IrqResumed = TRUE;
    /* The restored mask defines what the handler may claim after wake. */
    e->IrqEnable &= STS_INTR;
    OpWr(e, EOP_USBINTR, e->IrqEnable);
    return 0;
}

/*
 * The resume (design record 0042, sections 5.2 and 5.1; EHCI 1.0, sections
 * 4.1, 4.3 and 4.3.1), after the host raised D0: the chip fixes and the
 * firmware's hand-off made again; a lost state found (all ones first, a
 * controller found running, then CONFIGFLAG 0 and HCSPARAMS changed) and
 * answered USB_ERR_LOST with nothing else written; else the core-well
 * registers written back, Run/Stop set in the hold that reads HostHalt
 * clear and clears Suspending and Asleep, every suspended port
 * resumed together (one 20 ms resume, Force Port Resume ended while
 * running), 10 ms of recovery, the schedules on. A read of all ones at
 * any step: USB_ERR_NODEV. A controller failed, kept or halted at the
 * host's request: USB_ERR_IO or USB_ERR_DMAKEPT, never USB_ERR_LOST. Every
 * answer but USB_OK from the Run/Stop write on made after the counted
 * users are drained. Work context, no lock held; called by
 * UsbResumeController only; may wait, typically about 35 ms.
 */
static int EhciResume(USB_HC *Hc)
{
    EHC *e = EHCP(Hc);
    OS_IRQL irql;
    ULONG sts;
    ULONG cmd;
    ULONG sc;
    ULONG hcs;
    ULONG mask = 0;
    ULONG left = 0;
    HS_SEEN seen;
    ULONG n = 0;
    BOOLEAN running = FALSE;
    BOOLEAN gone;
    const char *lost = NULL;
    int port;
    int w;
    int r = USB_OK;

    if (e == NULL) {
        return USB_ERR_LOST;
    }
    /* Keep the hardware closed to the host's halt while negotiating
       ownership. The turn below rechecks whether a halt arrived. */
    irql = HsLock(Hc);
    r = TurnRefused(e);
    HsUnlock(Hc, irql);
    if (r != USB_OK) {
        return r;
    }
    /* 1 and 2: the chip fixes, before anything is written to the
       controller (offsets 4Bh and 53h are beyond the header a system
       restores), with the SMBus revision kept from the start; then the
       hand-off, made where the firmware took the controller back at the
       system's resume (records 0020 and 0017). The Command register read
       as FFFFh is the function gone */
    if ((HsPciRead(Hc, 4, 2) & 0xFFFF) == 0xFFFF) {
        return SleepGone(e, 0xFFFFFFFF);
    }
    EhciChipFixes(Hc);
    r = EhciHandoff(e, &gone);
    e->HandoffResult = r;
    if (r == USB_ERR_IO) {
        /* The firmware may own the controller. Skip the operational
           halt in UsbCtlStop and retain anything DMA could still reach. */
        irql = HsLock(Hc);
        Hc->Running = 0;
        Hc->DmaKept = 1;
        HsUnlock(Hc, irql);
        UsbLog(LOG_ERR, "ehci: PCI write failed at the resume hand-off; memory kept\n");
    }
    if (r != USB_OK) {
        return gone ? SleepGone(e, 0xFFFFFFFF) : r;
    }
    if ((HsPciRead(Hc, 4, 2) & 0xFFFF) == 0xFFFF) {
        return SleepGone(e, 0xFFFFFFFF);
    }
    /* Open the register path only after the firmware hand-off. */
    irql = HsLock(Hc);
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, 1);
    r = TurnRefused(e);
    if (r == USB_OK) {
        (void)RdcuSvcAtomicXchg(&e->Asleep, 0);
    }
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
    HsUnlock(Hc, irql);
    if (r != USB_OK) {
        return r;
    }
    /* 3: a lost state (question 168): all ones first, then a controller
       found running (halted first), then CONFIGFLAG 0 (the auxiliary well
       lost, or reset by someone else) and HCSPARAMS other than at the
       start. The list bases are not a sign: they are in the core well and
       read their defaults after every return from D3hot (Table 2-8,
       Appendix A.1.1) */
    sts = OpRd(e, EOP_USBSTS);
    if (sts == 0xFFFFFFFF) {
        return SleepGone(e, sts);
    }
    hcs = MmioRd32(e->Cap + 4);
    if (hcs == 0xFFFFFFFF) {
        return SleepGone(e, hcs);
    }
    irql = HsLock(Hc);
    r = SleepRefused(e);
    HsUnlock(Hc, irql);
    if (r != USB_OK) {
        return r;
    }
    if (!(sts & STS_HALTED)) {
        if (EhciHalt(e, FALSE) != USB_OK) {
            if (OpRd(e, EOP_USBSTS) == 0xFFFFFFFF) {
                return SleepGone(e, 0xFFFFFFFF);
            }
            Hc->DmaKept = 1;
            UsbLog(LOG_ERR, "ehci: running at the resume (status %08x), did not halt; its memory kept\n", sts);
            return USB_ERR_DMAKEPT;
        }
        lost = "found running";
    }
    if (lost == NULL) {
        sc = OpRd(e, EOP_CONFIGFLAG);
        if (sc == 0xFFFFFFFF) {
            return SleepGone(e, sc);
        }
        if (!(sc & 1)) {
            lost = "CONFIGFLAG 0";
        } else if (hcs != e->HcsParams) {
            lost = "HCSPARAMS changed";
        }
    }
    if (lost != NULL) {
        /* halted: the doorbell proves an unlink by HCHalted from here, and
           the stop that follows may write USBCMD */
        irql = HsLock(Hc);
        /* a turn that writes no register (design record 0056, section
           5.7): Asleep cleared only where no halt is marked, so that a halt
           waiting for the turn reads it afterwards */
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, 1);
        r = TurnRefused(e);
        if (r == USB_OK) {
            (void)RdcuSvcAtomicXchg(&e->Asleep, 0);
            e->Suspending = 0;
        }
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
        HsUnlock(Hc, irql);
        if (r != USB_OK) {
            return r;
        }
        UsbLog(LOG_INFO, "ehci: state lost in the sleep (%s); devices detached, the controller stopped for its host to start again\n", lost);
        return USB_ERR_LOST;
    }
    /* 4: kept: bus mastering on, the controller read halted (record 0018,
       section 8); the core-well registers written back as the start wrote
       them; Run/Stop with no schedule, in the hold that reads HostHalt
       clear and clears the marks: from that hold the controller runs and
       every path reaches it */
    EhciBusMaster(Hc, TRUE);
    if (e->HccParams & 1) {
        OpWr(e, EOP_CTRLDSSEGMENT, 0);
    }
    OpWr(e, EOP_PERIODICBASE, e->FramesPhys);
    OpWr(e, EOP_ASYNCLISTADDR, e->AsyncHead.QhPhys);
    OpWr(e, EOP_USBSTS, STS_ACK_MASK);
    /* the resume's turn, whole (design record 0056, section 5.7): the
       count raised; HostHalt and CoreHalt read, with Failed and DmaKept;
       one set, the count lowered, Suspending and Asleep left as they are;
       none, Run/Stop written, Suspending cleared, interrupt eligibility
       and USBINTR restored together, the count lowered */
    irql = HsLock(Hc);
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, 1);
    r = TurnRefused(e);
    if (r != USB_OK) {
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
        HsUnlock(Hc, irql);
        return r;
    }
    cmd = OpRd(e, EOP_USBCMD);
    if (cmd == 0xFFFFFFFF) {
        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
        HsUnlock(Hc, irql);
        return SleepGone(e, cmd);
    }
    OpWr(e, EOP_USBCMD, CMD_RS | CMD_ITC_1UF);
    e->Suspending = 0;
    HsIrqSync(Hc, EhciResumeIrq, e);
    running = TRUE;
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
    HsUnlock(Hc, irql);
    w = WaitOpGone(e, EOP_USBSTS, STS_HALTED, 0, 100);
    if (w < 0) {
        r = SleepGone(e, 0xFFFFFFFF);
        goto out;
    }
    if (w == 0) {
        irql = HsLock(Hc);
        r = SleepRefused(e);
        e->CoreHalt = 1;            /* the core's mark (design record 0056, section 5.7) */
        HsUnlock(Hc, irql);
        if (r != USB_OK) {
            goto out;
        }
        UsbLog(LOG_ERR, "ehci: did not run at the resume\n");
        if (EhciHalt(e, FALSE) != USB_OK) {
            Hc->DmaKept = 1;
            UsbLog(LOG_ERR, "ehci: did not halt after it did not run at the resume; its memory kept\n");
            r = USB_ERR_DMAKEPT;
        } else {
            r = USB_ERR_LOST;
        }
        goto out;
    }
    irql = HsLock(Hc);
    sc = OpRd(e, EOP_FRINDEX);
    HsUnlock(Hc, irql);
    if (sc == 0xFFFFFFFF) {
        r = SleepGone(e, sc);
        goto out;
    }
    /* 5: the ports (question 172): at least 10 ms after they read
       suspended (section 4.3.1); each reading Suspend 1 given Force Port
       Resume, unless the controller set it for a resume the device
       signalled; one 20 ms resume for all (USB 2.0, 7.1.7.7, TDRSMDN);
       Force Port Resume ended with the controller running; each read until
       it leaves suspend, up to 2 ms, one that does not disabled so that
       its device is detached; 10 ms of recovery (TRSMRCY) */
    left = OsTimeMs() - e->SuspendAt;
    if (left < 10) {
        HsSleepB(Hc, 10 - left, r = HsAbandon(Hc); goto out);
    }
    for (port = 1; port <= Hc->NumPorts; port++) {
        sc = OpRd(e, EOP_PORTSC(port));
        if (sc == 0xFFFFFFFF) {
            r = SleepGone(e, sc);
            goto out;
        }
        if (!(sc & PORT_OWNER) && (sc & PORT_SUSPEND)) {
            if (!(sc & PORT_FPR) && !SleepPortWr(e, port, (sc & ~PORT_RWC) | PORT_FPR)) {
                goto halted;
            }
            mask |= 1UL << port;
        }
    }
    if (mask != 0) {
        HsSleepB(Hc, 20, r = HsAbandon(Hc); goto out);
        for (port = 1; port <= Hc->NumPorts; port++) {
            if (!(mask & (1UL << port))) {
                continue;
            }
            sc = OpRd(e, EOP_PORTSC(port));
            if (sc == 0xFFFFFFFF) {
                r = SleepGone(e, sc);
                goto out;
            }
            if (!SleepPortWr(e, port, (sc & ~PORT_RWC) & ~PORT_FPR)) {
                goto halted;
            }
        }
        HsSeenStart(&seen, OsTimeMs());
        for (;;) {
            left = 0;
            for (port = 1; port <= Hc->NumPorts; port++) {
                if (!(mask & (1UL << port))) {
                    continue;
                }
                sc = OpRd(e, EOP_PORTSC(port));
                if (sc == 0xFFFFFFFF) {
                    r = SleepGone(e, sc);
                    goto out;
                }
                if (sc & (PORT_FPR | PORT_SUSPEND)) {
                    left |= 1UL << port;
                }
            }
            if (left == 0 || HsSeenMs(&seen, OsTimeMs(), 2 + 1) > 2) {
                break;
            }
            OsStallUs(100);
        }
        for (port = 1; port <= Hc->NumPorts; port++) {
            if (!(mask & (1UL << port))) {
                continue;
            }
            if (left & (1UL << port)) {
                sc = OpRd(e, EOP_PORTSC(port));
                if (sc == 0xFFFFFFFF) {
                    r = SleepGone(e, sc);
                    goto out;
                }
                UsbLog(LOG_ERR, "ehci: port %d did not leave suspend (%08x); disabled\n", port, sc);
                if (!SleepPortWr(e, port, (sc & ~PORT_RWC) & ~PORT_PED)) {
                    goto halted;
                }
            } else {
                n++;
            }
        }
        HsSleepB(Hc, 10, r = HsAbandon(Hc); goto out);
    }
    /* 6: the schedules on, by a read-modify-write under the lock not made
       once a halt mark is set, their status waited for, up to 20 ms */
    irql = HsLock(Hc);
    cmd = 0;
    /* a turn, refused by HostHalt and CoreHalt; Suspending is clear by
       then (design record 0056, section 5.7) */
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, 1);
    if (!e->HostHalt && !e->CoreHalt) {
        cmd = OpRd(e, EOP_USBCMD);
        if (cmd != 0xFFFFFFFF) {
            OpWr(e, EOP_USBCMD, cmd | CMD_SCHED);
        }
    }
    (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);
    HsUnlock(Hc, irql);
    if (cmd == 0xFFFFFFFF) {
        r = SleepGone(e, cmd);
        goto out;
    }
    w = WaitOpGone(e, EOP_USBSTS, STS_PSS | STS_ASS, STS_PSS | STS_ASS, 20);
    if (w < 0) {
        r = SleepGone(e, 0xFFFFFFFF);
        goto out;
    }
    if (w == 0) {
        UsbLog(LOG_ERR, "ehci: schedules not seen on at the resume\n");
    }
    goto out;
halted:
    /* the host halted the controller during the port resume: nothing more
       is written, and the answer below is the halt's */
    r = USB_ERR_IO;
out:
    /* every answer but USB_OK after the Run/Stop write waits out the
       counted users, so that the stop and the release that follow never
       free EHC under a halt still in its loop (section 4.1) */
    irql = HsLock(Hc);
    if (r == USB_OK) {
        r = SleepRefused(e);
    }
    HsUnlock(Hc, irql);
    if (r != USB_OK && running && !DrainUsers(e)) {
        r = USB_ERR_DMAKEPT;
    }
    /* a halt the host asked for, finished at any point up to here (before
       the fallback's own halt among them), is answered before any other
       error, never as USB_ERR_LOST; a controller gone stays USB_ERR_NODEV */
    if (r != USB_OK && r != USB_ERR_NODEV) {
        int h;
        irql = HsLock(Hc);
        h = SleepRefused(e);
        HsUnlock(Hc, irql);
        if (h != USB_OK) {
            r = h;
        }
    }
    if (r == USB_OK) {
        UsbLog(LOG_INFO, "ehci: resumed, %u port(s) resumed\n", n);
    }
    return r;
}

/* Restore decode and bus mastering before giving up ownership. Work
   context, serialized with the other PCI writers, no lock held. */
static int EhciBiosCommand(USB_HC *Hc)
{
    ULONG c;
    ULONG want;

    if (!Hc->Bios.CmdValid) {
        return USB_OK;
    }
    c = HsPciRead(Hc, 4, 2) & 0xFFFF;
    if (c == 0xFFFF) {
        return USB_ERR_NODEV;
    }
    want = (c & ~7UL) | (Hc->Bios.PciCmd & 7);
    if (want != c && EhciWriteCommandLow(Hc, want, 7) != RDCU_OK) {
        return USB_ERR_IO;
    }
    return USB_OK;
}

/*
 * The controller given back to its firmware (UsbBiosReturn; design record
 * 0043, section 5.3): with no USB Legacy Support capability found by the
 * walk the take-over makes, nothing. OS Owned clear leaves the firmware's
 * registers alone, including when an assertion may still be pending.
 * A late or unconfirmed assertion, or BIOS Owned still set, only
 * relinquishes OS Owned (EHCI 1.0, section 5.1). Otherwise HCRESET is
 * written only with HCHalted read set (section 2.3.1; question 368). It gives
 * every port back to the companions and
 * CONFIGFLAG its initial 0; the Command register put back; then
 * USBLEGCTLSTS read and OS Owned written 0, which relinquishes the
 * controller (section 5.1) and raises the firmware's SMI where it enabled
 * it (bit 13): the offer, after which nothing is written. OS Owned is
 * cleared whatever bit 13 reads, unlike WINUSB 1.2's legacy_release; which
 * of the two it was is the outcome. A reset not seen to complete offers
 * nothing, OS Owned left set, and turns bus mastering off. All ones at any
 * read, the reset's wait among them, refuses, nothing written from there on and the controller still
 * owed (question 362). Called with the
 * controller stopped and released, its window still mapped; work context,
 * no lock held; HCRESET waited for in 2,500 stalls of 100 us, counted,
 * never a sleep (question 365).
 */
static int EhciBiosReturn(USB_HC *Hc)
{
    EHC *e = (EHC *)Hc->Priv;
    UCHAR *cap = Hc->Mmio;
    UCHAR *op;
    ULONG hcc = MmioRd32(cap + 8);
    ULONG off;
    ULONG leg = 0;
    ULONG sts;
    ULONG cmd = 0;
    ULONG i;
    int guard = 0;
    int r;

    if (hcc == 0xFFFFFFFF) {
        goto gone;
    }
    for (off = (hcc >> 8) & 0xFF; off >= 0x40 && guard++ < 16; off = (leg >> 8) & 0xFF) {
        leg = HsPciRead(Hc, off, 4);
        if (leg == 0xFFFFFFFFUL) {
            goto gone;
        }
        if ((leg & 0xFF) == 1) {
            break;
        }
    }
    if (off < 0x40 || (leg & 0xFF) != 1) {
        Hc->Bios.Outcome = USB_BIOS_NO_CAPABILITY;
        return USB_ERR_NODEV;
    }
    if (!Hc->Bios.Owed) {
        Hc->Bios.Outcome = USB_BIOS_NOT_ACQUIRED;
        return USB_ERR_NODEV;
    }
    if (!(leg & (1UL << 24))) {
        /* A late assertion can still arrive after this read. */
        if (e->OsOwnedPending) {
            Hc->Bios.Outcome = USB_BIOS_REFUSED;
            return USB_ERR_IO;
        }
        if (!e->OsOwnedSeen) {
            Hc->Bios.Owed = 0;
            Hc->Bios.Outcome = USB_BIOS_NOT_ACQUIRED;
            return USB_ERR_NODEV;
        }
        goto restore_only;
    }
    /* A late assertion may arrive before firmware stops its schedule. */
    if (!e->OsOwnedSeen || e->OsOwnedPending || (leg & (1UL << 16))) {
        goto restore_only;
    }
    /* CAPLENGTH read as all ones is refused as any other read is, before
       it is taken as the operational registers' offset (question 362) */
    i = MmioRd8(cap);
    if (i == 0xFF) {
        goto gone;
    }
    op = cap + i;
    sts = MmioRd32(op + EOP_USBSTS);
    if (sts == 0xFFFFFFFF) {
        goto gone;
    }
    if (sts & STS_HALTED) {
        MmioWr32(op + EOP_USBCMD, CMD_HCRESET);
        for (i = 0; ; i++) {
            cmd = MmioRd32(op + EOP_USBCMD);
            if (cmd == 0xFFFFFFFF) {
                goto gone;
            }
            if (!(cmd & CMD_HCRESET) || i >= 2500) {
                break;
            }
            OsStallUs(100);
        }
    }
    if (!(sts & STS_HALTED) || (cmd & CMD_HCRESET)) {
        /* bus mastering off; the Command register read as all ones
           refuses here as at every other read (question 362) */
        i = HsPciRead(Hc, 4, 2) & 0xFFFF;
        if (i == 0xFFFF) {
            goto gone;
        }
        if (EhciWriteCommandLow(Hc, i & ~4UL, 4) != RDCU_OK) {
            UsbLog(LOG_ERR, "ehci: PCI Command bus-master disable failed at the hand-back\n");
        }
        Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;
        return USB_ERR_TIMEOUT;
    }
    r = EhciBiosCommand(Hc);
    if (r == USB_OK) {
        r = UsbIrqBiosCommand(Hc, 0, FALSE, TRUE);
    }
    if (r == USB_ERR_NODEV) {
        goto gone;
    }
    if (r != USB_OK) {
        goto write_failed;
    }
    goto relinquish;
restore_only:
    /* Firmware may already be using the operational window. */
    if (Hc->IrqCommand.Owned) {
        r = UsbIrqBiosCommand(Hc, 0, FALSE, FALSE);
        if (r == USB_ERR_NODEV) {
            goto gone;
        }
        if (r != USB_OK) {
            goto write_failed;
        }
    }
    if (!(leg & (1UL << 24))) {
        /* A previous clear may have raised an SMI we cannot verify. */
        leg = 0;
        goto returned;
    }
relinquish:
    leg = HsPciRead(Hc, off + 4, 4);
    if (leg == 0xFFFFFFFFUL) {
        goto gone;
    }
    if (EhciPciWrite(Hc, off + 3, 0, 1, 1, 0) != RDCU_OK) {
        goto write_failed;
    }
returned:
    e->OsOwnedSeen = FALSE;
    e->OsOwnedPending = FALSE;
    Hc->Bios.Owed = 0;
    Hc->Bios.Returned = 1;
    Hc->Bios.Outcome = (leg & LEGCTL_SMI_OS_OWN_EN) ?
                        USB_BIOS_NOTIFIED : USB_BIOS_SILENT;
    return USB_OK;
gone:
    Hc->Bios.Outcome = USB_BIOS_REFUSED;
    UsbLog(LOG_ERR, "ehci: reads all ones at the hand-back; nothing more written\n");
    return USB_ERR_NODEV;
write_failed:
    Hc->Bios.Outcome = USB_BIOS_REFUSED;
    UsbLog(LOG_ERR, "ehci: PCI write failed at the hand-back\n");
    return USB_ERR_IO;
}

/*
 * The interrupt switch, one step at a time (design record 0052, sections
 * 4.1 and 5; record 0049, section 5.2). USB_IRQ_ON, USB_IRQ_OFF and
 * USB_IRQ_PENDING inside HsIrqSync with the lock held, register
 * access alone. The common PCI step handles Command. USBINTR and USBSTS as EHCI 1.0,
 * sections 2.3.2 and 2.3.3, define them.
 */
static int EhciIrqStep(USB_HC *Hc, int Step)
{
    EHC *e = (EHC *)Hc->Priv;
    ULONG sts;

    if (e == NULL) {
        return USB_ERR_NODEV;
    }
    if (Step == USB_IRQ_PCI_OFF || Step == USB_IRQ_PCI_OFF_MASKED) {
        return USB_OK;
    }
    if (!e->Started) {
        return Step == USB_IRQ_OFF ? USB_OK : USB_ERR_NODEV;
    }
    switch (Step) {
    case USB_IRQ_PCI_ON:
        return e->IrqBuilt ? USB_OK : USB_ERR_PARAM;
    case USB_IRQ_ON:
        if (OpRd(e, EOP_USBSTS) == 0xFFFFFFFF) {
            return USB_ERR_NODEV;
        }
        /* a set USB interrupt, USB error interrupt or host system error
           raises the line at once and is claimed */
        OpWr(e, EOP_USBINTR, STS_INTR);
        e->IrqEnable = STS_INTR;
        return USB_OK;
    case USB_IRQ_OFF:
        /* Firmware may own the registers after a failed resume hand-off. */
        if (e->HandoffResult == USB_ERR_IO) {
            return USB_ERR_IO;
        }
        if (OpRd(e, EOP_USBSTS) == 0xFFFFFFFF) {
            return USB_ERR_NODEV;
        }
        OpWr(e, EOP_USBINTR, 0);
        sts = OpRd(e, EOP_USBINTR);
        if (sts == 0xFFFFFFFF) {
            return USB_ERR_IO;
        }
        /* A partial mask leaves only the enabled causes ours to claim. */
        e->IrqEnable = sts & INTR_CAUSES;
        return e->IrqEnable != 0 ? USB_ERR_IO : USB_OK;
    case USB_IRQ_PENDING:
        /* the causes USBINTR enables, as the handler reads them,
           acknowledging nothing; the poll acknowledges none of them while
           live */
        sts = OpRd(e, EOP_USBSTS);
        if (sts == 0xFFFFFFFF) {
            return 0;
        }
        return (sts & e->IrqEnable) ? 1 : 0;
    default:
        return USB_ERR_PARAM;
    }
}

/*
 * Retirement's part of the core (usbnt.h, HCD_OPS.Retire; design record
 * 0056, section 5.5), called by the stop after the halt or the fence.
 * Proven: every queue head's overlay and qTDs made inactive and every
 * isochronous descriptor unlinked in memory, none of them the
 * controller's now, and what Held kept ended as aborted (the stop ends it
 * at a halt it sees; a fence ends it here), so that the transfers the
 * shared layer then ends leave nothing behind and the detach's closes
 * find idle queue heads; no wait and no register access. Not proven: each
 * pipe's queue head, or isochronous ring, kept where it is on the
 * schedule's lists, the controller possibly still reading it, and no
 * longer named by its pipe, so that the detach frees nothing of it (the
 * state, its lists, Kept, Held and the translators' budgets kept for the
 * run). Work context, no lock held on entry.
 */
static void EhciRetire(USB_HC *Hc, BOOLEAN Proven)
{
    EHC *e = EHCP(Hc);
    OS_IRQL irql;
    EQH *q;
    EISO *iso;
    int k;

    if (e == NULL) {
        return;
    }
    irql = HsLock(Hc);
    for (k = 0; k < 2; k++) {
        for (q = (k == 0) ? e->AsyncHead.Next : e->IntHead.Next; q != NULL; q = q->Next) {
            if (Proven) {
                QhIdle(q, FALSE);
            } else if (q->Pipe != NULL) {
                q->Pipe->HcPriv = NULL;
            }
        }
    }
    for (iso = e->IsoList; iso != NULL; iso = iso->Next) {
        if (Proven) {
            IsoUnlinkAll(e, iso);
        } else if (iso->Pipe != NULL) {
            iso->Pipe->HcPriv = NULL;
        }
    }
    if (Proven) {
        (void)EndHeldLocked(e);
    }
    HsUnlock(Hc, irql);
}

/* HCD_OPS.FrameRead (record 0063, sections 4.1 and 5, step 3e): FRINDEX's
   frame bits 12:3 and the microframe of the same reading; FALSE while
   asleep or reading all ones. Lock held; reads registers alone, never
   waits. */
static BOOLEAN EhciFrameRead(USB_HC *Hc, ULONG *Raw, ULONG *Mask, ULONG *Uf)
{
    EHC *e = EHCP(Hc);
    ULONG fr;

    if (e == NULL || e->Asleep) {
        return FALSE;
    }
    fr = OpRd(e, EOP_FRINDEX);
    if (fr == 0xFFFFFFFF) {
        return FALSE;
    }
    *Raw = (fr >> 3) & 0x7FF;
    *Mask = 0x7FF;
    *Uf = fr & 7;
    return TRUE;
}

const HCD_OPS EhciOps = {
    "EHCI",
    EhciStartUp,
    EhciStop,
    EhciPortStatus,
    EhciPortClearChange,
    EhciPortReset,
    EhciPortDisable,
    EhciDevInit,
    NULL,
    EhciDevUpdate,
    EhciDevFree,
    EhciPipeOpen,
    EhciPipeClose,
    EhciSubmit,
    EhciCancel,
    EhciPipeReset,
    EhciPoll,
    EhciInterrupt,
    NULL,
    EhciRelease,
    EhciHaltNow,
    EhciRetained,
    EhciSuspend,
    EhciResume,
    EhciBiosReturn,
    EhciIrqStep,
    EhciRetire,
    EhciFrameRead,
    EhciCancelMarked
};

/* ------------------------------------------------------------------ */
/* The core's table on the host contract (design record 0056, step 6;    */
/* record 0057, section 4): each member the front calls for its entry   */
/* (rdcuhost.h states each one's form, context and answers), over the   */
/* shared layer's part (src/common/rdcuctl.c)                           */
/* ------------------------------------------------------------------ */

/* The RDCU_CTL the core gives out is the address of USB_HC's head, its
   first member */
#define CTL_HC(ctl)     ((USB_HC *)(void *)(ctl))

/* The state made once (section 5.6): the shared layer's, then EHC and its
   IsoFirst. The AMD-8111's EHCI is refused, nothing allocated (section
   6.1, G-a; rdcuhost.h, RdcuCtlCreate): its ports are its OHCI
   companions', as discovery leaves them on the seam */
static RDCU_STATUS EhciCtlCreate(RDCU_HOST *host, const RDCU_PCI_ID *id, RDCU_CTL **ctl)
{
    USB_HC *hc;
    EHC *e;

    if (id->Vendor == 0x1022 && id->Device == 0x7463) {
        return RDCU_E_NOT_SUPPLIED;
    }
    if (UsbCtlNew(host, id, &RdcuCoreEhci, &EhciOps, HC_EHCI, &hc) != USB_OK) {
        return RDCU_E_NOMEM;
    }
    e = (EHC *)OsAlloc(sizeof(EHC));
    if (e == NULL) {
        UsbCtlFree(hc);
        return RDCU_E_NOMEM;
    }
    UsbMemSet(e, 0, sizeof(EHC));
    e->IsoFirst = (ULONG **)OsAlloc(1024 * sizeof(ULONG *));
    if (e->IsoFirst == NULL) {
        OsFree(e);
        UsbCtlFree(hc);
        return RDCU_E_NOMEM;
    }
    UsbMemSet(e->IsoFirst, 0, 1024 * sizeof(ULONG *));
    e->Hc = hc;
    hc->Priv = e;
    hc->QueueOk = 1;
    *ctl = (RDCU_CTL *)(void *)&hc->Head;
    return RDCU_OK;
}

/* Work context, serialized with the lifecycle, no lock held. The
   schedule uses fixed-size pools independent of the hardware's ports. */
static RDCU_STATUS EhciCtlDmaNeed(RDCU_CTL *ctl, RDCU_DMA_NEED *need)
{
    USB_HC *hc = CTL_HC(ctl);
    EHC *e = (EHC *)hc->Priv;
    BOOLEAN mapped = e->Op != NULL;

    if (hc->Removed || (mapped && !hc->Closed && OpRd(e, EOP_USBSTS) == 0xFFFFFFFFUL)) {
        return RDCU_E_GONE;
    }

    need->Base = EHCI_DMA_BASE;
    /* Device page, endpoint zero and the largest configuration bounce
       run. A run aligned to its own length can lose at most length - 1
       pages to alignment; the same boundary then adds no further loss. */
    need->PerDevice = 1 + EHCI_PIPE_PAGES(EHCI_CTL_TDS) +
                      2 * EHCI_PAGE_COUNT(EHCI_CONFIG_DMA_ALIGN) - 1;
    need->PerBulkPipe = EHCI_PIPE_PAGES(EHCI_QUEUE_SLOTS);
    need->PerIntPipe = EHCI_PIPE_PAGES(EHCI_QUEUE_INT + 1);
    if (e->Started && e->IsoQueueMs != 0) {
        ULONG pages = EHCI_PAGE_COUNT(IsoGrant(e->IsoQueueMs, 1) * ISO_DESC_SIZE);
        if (pages > need->PerIntPipe) {
            need->PerIntPipe = pages;
        }
    }
    need->Align = EHCI_CONFIG_DMA_ALIGN;
    need->Boundary = EHCI_CONFIG_DMA_ALIGN;
    /* One largest run's slack per potentially outstanding device bounce.
       All other runs are one page, with no page-granular slack. */
    need->Margin = USB_MAX_DEVICES * (EHCI_PAGE_COUNT(EHCI_CONFIG_DMA_ALIGN) - 1);
    need->Exact = mapped ? RDCU_TRUE : RDCU_FALSE;
    return RDCU_OK;
}

/* A failed start stops the controller, its halt proven or its memory kept
   (rdcuhost.h, RdcuCtlStart); a host's step that failed answers the
   host's own status. Work context, power gate held, no contract lock
   held on entry. May wait. */
static RDCU_STATUS EhciCtlStart(RDCU_CTL *ctl, const RDCU_START *start, RDCU_STARTED *started)
{
    USB_HC *hc = CTL_HC(ctl);
    EHC *e = (EHC *)hc->Priv;
    RDCU_U32 cancel;
    UCHAR was;
    int r;

    if (start == RDCU_NULL || started == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    e->StepFail = RDCU_OK;
    was = e->Started;
    if (!was && start->Size >= sizeof(RDCU_START)) {
        e->ClockResolutionMs = (UCHAR)(start->ClockResolutionMs > 16 ? 16 : start->ClockResolutionMs);
    }
    r = UsbCtlStart(hc, start);
    /* an interrupt mode: the switch inside the start, after the masked
       start and RDCU_STEP_BEFORE_ENABLE, by whose return the host's
       handler is connected (design record 0056, section 6.1; record 0052),
       as the OHCI core makes it */
    if (r == USB_OK && hc->IrqMode != RDCU_IRQ_NONE) {
        r = UsbControllerInterrupts(hc);
    }
    if (r != USB_OK) {
        /* a start refused before this call's EhciStartUp began (a running
           controller, a table out of place) touches nothing */
        if (!e->Started || was) {
            return UsbCtlStatus(r);
        }
        /* Halt or keep the controller if the start could have run it.
           A failed takeover write must leave its registers alone. */
        if (e->HandoffResult == USB_OK) {
            /* The host still supplies exclusion until this start returns. */
            if (!hc->Removed && (hc->Irq.Armed || hc->Irq.Live)) {
                (void)UsbIrqQuiesce(hc);
            }
            /* No stop follows a failed start (rdcuhost.h): one cancelled
               after it took the ports gives them back here too. */
            cancel = RdcuSvcWaitCancelled(hc->Host);
            EhciStopCore(hc, (BOOLEAN)(cancel == RDCU_CANCEL_NONE ||
                                       (e->PortsTaken && cancel != RDCU_CANCEL_GONE)));
            /* one whose halt is not seen gives them back all the same: its
               memory is kept, and the companions serve them without it */
            if (hc->DmaKept && !hc->Removed && e->PortsTaken && e->HasCompanions &&
                cancel != RDCU_CANCEL_GONE && OpRd(e, EOP_USBSTS) != 0xFFFFFFFF) {
                OpWr(e, EOP_CONFIGFLAG, 0);
            }
        }
        /* EhciStopCore stalled for the halt or kept the DMA. Cutting
           bus mastering while the schedules run can raise a system
           error (design record 0018, section 8). */
        if (!hc->DmaKept && e->BmeOn) {
            EhciBusMaster(hc, FALSE);
            e->BmeOn = 0;
        }
        {
            OS_IRQL irql = HsLock(hc);
            hc->Running = 0;
            hc->Shut = 1;
            HsUnlock(hc, irql);
        }
        UsbCtlTell(hc);
        return e->StepFail != RDCU_OK ? e->StepFail : UsbCtlStatus(r);
    }
    e->IsoQueueMs = HsGetConfig(hc, RDCU_SET_ISO_QUEUE_MS, "RdcUsbIsoQueueMs",
                               RDCU_SET_ISO_QUEUE_MS_DEFAULT);
    started->DeferredPeriodMs = 10;
    started->WorkPeriodMs = 100;
    started->TimerCount = 0;
    started->WorkStackBytes = 0;
    return RDCU_OK;
}

/* Interrupt context, no lock taken. */
static RDCU_BOOL EhciCtlInterrupt(RDCU_CTL *ctl)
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
static RDCU_STATUS EhciCtlDelivery(RDCU_CTL *ctl, RDCU_U32 mode)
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

static void EhciCtlDeferred(RDCU_CTL *ctl)
{
    UsbCtlDeferred(CTL_HC(ctl));
}

/* Work context, no lock held on entry. The power gate serializes QH
   lifetime with close, cancel and stop. */
static void QueueRefresh(EHC *e, EQH *q)
{
    USB_HC *hc = e->Hc;
    OS_IRQL irql = HsLock(hc);
    BOOLEAN owed = (BOOLEAN)(q->RefreshOwed ||
                             (q->TtPaused == EHCI_TT_HELD && !q->Pipe->TtHold));
    int slot;

    if (q->TtPaused == EHCI_TT_RETRY) {
        /* Shared work has just drained eligible entries. Only an accepted
           report lets the hub worker release this pause. */
        UsbTtClearReport(q->Pipe);
        if (q->Pipe->TtHold & USB_TT_HELD) {
            q->TtPaused = EHCI_TT_HELD;
            HsWake(hc);
        }
    }
    HsUnlock(hc, irql);
    if (!owed) {
        return;
    }
    if (!QhUnlink(e, q)) {
        QhKeep(e, q);
        EndUnlinkedPipe(q->Pipe);
        return;
    }
    irql = HsLock(hc);
    slot = q->RefreshOwed ? RefreshSlot(q, (BOOLEAN)(q->ProbeCurrent == q->Qh[3])) : -1;
    q->RefreshOwed = 0;
    if (q->TtPaused == EHCI_TT_HELD && !q->Pipe->TtHold) {
        q->TtPaused = 0;
        if (!q->Stopped) {
            q->Qh[6] &= TOK_TOGGLE;
            HsOrder();
        }
    }
    q->ProbeCurrent = 0;
    if (slot >= 0) {
        volatile ULONG *td = q->Td[slot];
        volatile ULONG *qh = q->Qh;

        if (DummyToken(td[2])) {
            USB_XFER *x = q->Pipe->Cur;
            ULONG off = 0, prior = x->Hc[2];
            ULONG len = q->TdLen[slot];
            ULONG alt = x->DirIn ? q->TdPhys[x->Hc[3]] : LINK_T;
            ULONG token = (x->DirIn ? TOK_PID_IN : TOK_PID_OUT) |
                          (len << 16) | TOK_CERR3 | TOK_ACTIVE;

            while (prior != (ULONG)slot) {
                off += q->TdLen[prior];
                prior = q->SlotNext[prior];
            }
            if (q->SlotNext[slot] == x->Hc[3]) {
                token |= TOK_IOC;
            }
            /* The stale overlay can write back a buffer offset as well as
               the token (EHCI 1.0, section 4.10.3). */
            FillTdX(q, slot, x, off, len, q->TdPhys[q->SlotNext[slot]], alt, token);
        }
        qh[3] = 0;
        qh[4] = q->TdPhys[slot];
        qh[5] = td[1];
        qh[6] &= TOK_TOGGLE;
        HsOrder();
        if (q->Refreshes++ == 0) {
            UsbLog(LOG_ERR, "ehci: refreshed a swallowed dummy qTD\n");
        }
    }
    HsUnlock(hc, irql);
    QhLink(e, q);
}

static RDCU_U32 EhciCtlWork(RDCU_CTL *ctl, RDCU_U32 *not_before)
{
    USB_HC *hc = CTL_HC(ctl);
    RDCU_U32 result = UsbCtlWork(hc, not_before);
    EHC *e = EHCP(hc);
    EQH *q, *next;
    int k;

    if (!e || !hc->Running || hc->Sleeping || hc->Removed || hc->Failed ||
        hc->Retired || hc->Closed) {
        return result;
    }
    for (k = 0; k < 2; ++k) {
        for (q = k ? e->IntHead.Next : e->AsyncHead.Next; q != NULL; q = next) {
            if (RdcuSvcWaitCancelled(hc->Host) != RDCU_CANCEL_NONE) {
                return result;
            }
            next = q->Next;
            QueueRefresh(e, q);
        }
    }
    return result;
}

/* the sleep marks of the controller and its devices (usbnt.h,
   USB_HC.Sleeping, USB_DEV.Sleeping; design record 0042, section 4), with
   the controller lock held. The frame
   counter's watch and the ports' change runs start afresh at each: no
   pass is made in the sleep, and its time is not one the watch saw
   (design record 0074, sections 3 and 5) */
static void EhciSleepMarks(USB_HC *Hc, UCHAR Mark)
{
    int i;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *d = HsDev(Hc, i);
        if (d->InUse) {
            d->Sleeping = (UCHAR)(Mark == USB_SLEEP_KEPT ? 1 : 0);
        }
    }
    if (Mark == USB_SLEEP_KEPT) {
        /* The next running sample must exclude the sleep interval. */
        Hc->IsoAxis.Running = 0;
        EHCP(Hc)->IrqResumed = FALSE;
    }
    Hc->Sleeping = Mark;
    Hc->Irq.Looked = 0;
    Hc->FrameWatch.Synced = 0;
    for (i = 0; i <= USB_MAX_PORTS; i++) {
        Hc->PortStand[i] = 0;
    }
}

/* Work context, no lock held, when the kept window is no longer asleep. */
static void EhciCtlClearMarks(USB_HC *Hc)
{
    OS_IRQL irql = HsLock(Hc);

    EhciSleepMarks(Hc, 0);
    HsUnlock(Hc, irql);
}

/* The suspend with the devices kept (design record 0042, section 3.1):
   EhciSuspend masks USBINTR before setting the marks that gate the
   interrupt entry, deferred poll and hub service. On failure the stop's
   steps 1 to 3 run here, as on resume with RDCU_E_LOST
   (design record 0056, question 1140): RDCU_E_GONE for a controller gone,
   RDCU_E_FAILED otherwise, the memory kept and its notice made when the
   halt was not proven */
static RDCU_STATUS EhciCtlSuspend(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);
    int r;

    if (hc->Removed) {
        return RDCU_E_GONE;
    }
    if (hc->Failed || hc->DmaKept) {
        return RDCU_E_FAILED;
    }
    if (!hc->Running || hc->Sleeping || EHCP(hc) == NULL) {
        return RDCU_E_BUSY;
    }
    r = EhciSuspend(hc);
    if (r == USB_OK) {
        /* the callbacks of the transfers the suspend ended */
        HsPollAfter(hc);
        return RDCU_OK;
    }
    EhciCtlClearMarks(hc);
    (void)UsbCtlStop(hc, (BOOLEAN)(r == USB_ERR_NODEV));
    return (r == USB_ERR_NODEV) ? RDCU_E_GONE : RDCU_E_FAILED;
}

/* The resume (design record 0042, section 3.2; rdcuhost.h, RdcuCtlResume):
   resumed, each root port's device kept only on a port that reads
   connected and enabled, with no change and not another's, each kept hub
   reading every port at its next service, the marks cleared, a kick and a
   wake. The state lost: the stop's steps 1 to 3, RDCU_E_LOST with the halt
   proven, RDCU_E_FAILED without; gone: the same, RDCU_E_GONE; any other
   failure: the same, RDCU_E_FAILED */
static RDCU_STATUS EhciCtlResume(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);
    BOOLEAN proven;
    int port;
    int i;
    int r;

    if (hc->Sleeping != USB_SLEEP_KEPT) {
        return RDCU_E_BUSY;
    }
    r = EhciResume(hc);
    if (r == USB_OK) {
        for (port = 1; port <= hc->NumPorts && port <= USB_MAX_PORTS; port++) {
            USB_DEV *dev = hc->RootDev[port];
            ULONG st;
            if (dev == NULL) {
                continue;
            }
            st = hc->Ops->PortStatus(hc, port);
            if (!(st & PS_CONNECT) || !(st & PS_ENABLE) || (st & PS_CHANGE) || (st & PS_OTHER_OWNER)) {
                UsbDevDetach(dev);
                hc->RootDev[port] = NULL;
            }
        }
        for (i = 0; i < USB_MAX_DEVICES; i++) {
            USB_DEV *d = HsDev(hc, i);
            if (d->InUse && !d->Gone && d->IsHub) {
                HubResumed(d);
            }
        }
        EhciCtlClearMarks(hc);
        HsKick(hc);
        HsWake(hc);
        return RDCU_OK;
    }
    EhciCtlClearMarks(hc);
    /* a host's halt counted in RegUsers is waited out before the stop,
       which may not run beside it (rdcuhost.h, RdcuCtlHalt): the resume's
       early answers return without the drain its later ones make; one not
       ended within the drain's bound leaves the memory kept */
    if (EHCP(hc) != NULL) {
        (void)DrainUsers(EHCP(hc));
    }
    proven = UsbCtlStop(hc, (BOOLEAN)(r == USB_ERR_NODEV));
    if (r == USB_ERR_NODEV) {
        return RDCU_E_GONE;
    }
    return (r == USB_ERR_LOST && proven) ? RDCU_E_LOST : RDCU_E_FAILED;
}

static RDCU_BOOL EhciCtlStop(RDCU_CTL *ctl, RDCU_BOOL gone)
{
    return UsbCtlStop(CTL_HC(ctl), (BOOLEAN)(gone != RDCU_FALSE)) ? RDCU_TRUE : RDCU_FALSE;
}

/* no lock taken: the notice of memory kept made here, not by UsbCtlTell,
   which takes the lock */
static RDCU_BOOL EhciCtlHalt(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);

    if (EhciHaltNow(hc) == USB_OK) {
        return RDCU_TRUE;
    }
    /* once for the run with UsbCtlTell (USB_HC.KeptTold; design record
       0056, question 1133) */
    if (RdcuSvcAtomicXchg(&hc->KeptTold, 1) == 0) {
        RdcuSvcDmaKeep(hc->Host);
    }
    return RDCU_FALSE;
}

static void EhciCtlClose(RDCU_CTL *ctl)
{
    UsbCtlClose(CTL_HC(ctl));
}

static void EhciCtlRelease(RDCU_CTL *ctl)
{
    UsbCtlRelease(CTL_HC(ctl));
}

/* the hand-back (record 0057, question 552): after the release; its
   outcome is USB_HC.Bios.Outcome, and NOT_ACQUIRED and NO_CAPABILITY,
   nothing to relinquish, answer RDCU_OK */
static RDCU_STATUS EhciCtlBiosReturn(RDCU_CTL *ctl, RDCU_U32 *outcome)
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
    if (hc->Running || EHCP(hc) != NULL) {
        *outcome = RDCU_BIOS_REFUSED;
        return RDCU_E_BUSY;
    }
    r = EhciBiosReturn(hc);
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

/* EHC, its IsoFirst and the shared state freed, nothing of a controller
   whose halt was not proven (section 5.6) */
static void EhciCtlDestroy(RDCU_CTL *ctl)
{
    USB_HC *hc = CTL_HC(ctl);
    EHC *e = (EHC *)hc->Priv;

    if (!hc->DmaKept) {
        OsFree(e->IsoFirst);
        OsFree(e);
        hc->Priv = NULL;
    }
    UsbCtlFree(hc);
}

static RDCU_BOOL EhciCtlShutdown(RDCU_CTL *ctl)
{
    (void)ctl;
    return RDCU_FALSE;
}

/* The snapshot's EHCI part (design record 0072, section 2), the lock
   held: the capability registers' word 0, HCSPARAMS and HCCPARAMS, the
   operational registers USBCMD to ASYNCLISTADDR and CONFIGFLAG, and each
   PORTSC (EHCI 1.0, sections 2.2 and 2.3), none of which a read changes,
   while the core has started the controller and it is not asleep (Asleep,
   set inside the suspend's hold); read inside the lock, so not a counted
   register user. And the schedule's heads its start built, each pointer
   tested first */
static BOOLEAN EhciSnapRegs(USB_HC *Hc, ULONG *Out)
{
    EHC *e = EHCP(Hc);
    int port;

    if (e == NULL || e->Asleep || e->Cap == NULL || e->Op == NULL) {
        return FALSE;
    }
    Out[0] = MmioRd32(e->Cap);
    Out[1] = MmioRd32(e->Cap + 4);
    Out[2] = MmioRd32(e->Cap + 8);
    Out[3] = OpRd(e, EOP_USBCMD);
    Out[4] = OpRd(e, EOP_USBSTS);
    Out[5] = OpRd(e, EOP_USBINTR);
    Out[6] = OpRd(e, EOP_FRINDEX);
    Out[7] = OpRd(e, EOP_CTRLDSSEGMENT);
    Out[8] = OpRd(e, EOP_PERIODICBASE);
    Out[9] = OpRd(e, EOP_ASYNCLISTADDR);
    Out[10] = OpRd(e, EOP_CONFIGFLAG);
    for (port = 1; port <= Hc->NumPorts && port <= USB_MAX_PORTS; port++) {
        Out[10 + port] = OpRd(e, EOP_PORTSC(port));
    }
    return TRUE;
}

static BOOLEAN EhciSnapSched(USB_HC *Hc, ULONG *Out)
{
    /* the started word: the release frees the schedule before it clears
       it, and the state outlives the release (record 0072, section 2) */
    EHC *e = EHCP(Hc);

    if (e == NULL) {
        return FALSE;
    }
    Out[0] = e->Frames != NULL ? e->FramesPhys : RDCU_SNAP_NONE;
    Out[1] = e->Frames != NULL ? e->Frames[0] : RDCU_SNAP_NONE;
    Out[2] = e->AsyncHead.Qh != NULL ? e->AsyncHead.QhPhys : RDCU_SNAP_NONE;
    Out[3] = e->AsyncHead.Qh != NULL ? e->AsyncHead.Qh[0] : RDCU_SNAP_NONE;
    Out[4] = e->Tree[0] != NULL ? e->TreePhys[0] : RDCU_SNAP_NONE;
    return TRUE;
}

static const USB_SNAP_CORE EhciSnap = { 11, 5, EhciSnapRegs, EhciSnapSched };

static RDCU_STATUS EhciCtlSnapshot(RDCU_CTL *ctl, void *buffer, RDCU_SIZE max, RDCU_SIZE *bytes)
{
    return UsbCtlSnapshot(ctl, &EhciSnap, buffer, max, bytes);
}

/* The log's part, its root ports read by the same readers */
static RDCU_STATUS EhciCtlLogPart(RDCU_CTL *ctl, RDCU_LOG_PART *part)
{
    return UsbCtlLogPart(ctl, part, &EhciSnap);
}

/* The device layer's entries and a client's transfers are the shared
   layer's (src/common/rdcudev.c; record 0056, step 7), RdcuDevSelectAlt
   and RdcuDevReset among them since step 7's rest (question 1234),
   RdcuDevSelectConfig since record 0071, section 10 */

const RDCU_CORE RdcuCoreEhci = {
    RDCU_CONTRACT_VERSION, RDCU_PCI_CLASS_EHCI,
    EhciCtlCreate, EhciCtlStart, EhciCtlInterrupt, EhciCtlDelivery, EhciCtlDeferred, EhciCtlWork,
    EhciCtlSuspend, EhciCtlResume, EhciCtlStop, EhciCtlHalt, EhciCtlClose, EhciCtlRelease,
    EhciCtlBiosReturn, EhciCtlDestroy, EhciCtlShutdown, EhciCtlSnapshot,
    UsbDlXferSubmit, UsbDlXferCancelRequest, UsbDlXferCancel, UsbDlPipeClose, UsbDlPipeReset,
    UsbDlDevControl, UsbDlDevControlData, UsbDlDevInfo, UsbDlDevPipe0,
    UsbDlPipeOpen, UsbDlDevSelectAlt, UsbDlDevReset,
    USB_LOGX_ENTRIES, EhciCtlLogPart, UsbCtlLogClear,
    UsbDlCtlFrame, UsbDlPipeIsoInfo, UsbDlXferCancelOne, UsbDlDevSelectConfig,
    UsbCtlBiosRecord, EhciCtlDmaNeed
};
