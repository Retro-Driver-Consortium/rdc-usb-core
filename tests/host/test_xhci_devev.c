/*
 * test_xhci_devev.c - host test of the xHCI core's device layer
 * (src/xhci/xhci_devev.c, moved from rdc-usb-windows's rdcu_hcd_dev.c by
 * scripts/arrival/hcd-ranges.json), on a fake host and a model pipe, queue
 * and ring, driven through the layer's own entries:
 *
 * - the command completions handed to the waiter (XhciSlotCommandEvent,
 *   XhciSlotCommandAbortEnded, XhciSlotCommandLost): the code, control and
 *   TRB recorded, the waiter's event set, and a left command's end recorded
 *   only when the debt is owed, not yet ended, and its TRB and generation
 *   are the ones named;
 * - the slot-fatal marks (XhciSlotCommandSlotFatal and the Transfer Event
 *   path): a count for every event, a device marked only for a slot in
 *   range that holds one, its note once, the thread woken;
 * - a Transfer Event matched to a bulk, interrupt, EP0, hub-status and
 *   Bulk-Only pipe's queue and retired to the right path, its counts and
 *   notes, the progress of the location, a halt marking the pipe (or, on an
 *   isochronous pipe, owing the drain), a refused retire's wake;
 * - a foreign, unmatched, trailing, stale, high-half or refused event: what
 *   is counted, what is noted (the first eight unmatched only), what marks
 *   a device for the cycle at each tolerance, and what a fatal code
 *   stages for the reset's reason with and without the device it names;
 * - the isochronous pipe's Ring Underrun and Overrun, their counts and the
 *   doorbell put back or withheld for each of the pipe's states;
 * - endpoints with streams: the trace of every event, the stream a ring
 *   resolves to, a halt no stream claims drained on the endpoint;
 * - the stream trace's three entries (HcdTraceLocked, HcdTrace and
 *   HcdTraceCapture) and its wrap;
 * - the soft retry (a Transaction Error diverted three times, the fourth
 *   through, the replay by token and its counts);
 * - the stop's settle (HcdDevStopSettle) in the three verdicts, and the
 *   drain's settle (XhciSlotDrainSettled) of a short packet's held tail;
 * - the save gate (XhciSlotSaveBusy, XhciSlotSaveCommit, XhciSlotSaveSpoiled),
 *   the invalidation (XhciSlotInvalidateAll, XhciSlotInit) and the root
 *   ports' change marks (XhciRootHubInit, XhciRootHubPortEvent).
 *
 * xhci_devev.c is built in this unit (XHCI_DEVEV_C_PATH, so that an altered
 * copy can be built in its place), with the transfer engine (xhci_xfer.c),
 * the rings (xhci_ring.c), the tolerance rules (xhci_tol.c), the pipe's
 * packet rules (xhci_xpipe.c), the streams' (xhci_stream.c) and the
 * layer's own sum (xhci_devcall.c) linked; every other call it makes is a
 * fake below that records what it was asked, with the controller lock's
 * depth, and answers what the case sets. Selective suspend's edge
 * (xhci_suspedge.c) is not built here: without XHCI_SUSP the layer's calls
 * are empty expressions, and the last case checks the Device Notification
 * hook does nothing. The edge has its own suite, test_xhci_suspedge.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_DEVEV_C_PATH
#define XHCI_DEVEV_C_PATH "../../src/xhci/xhci_devev.c"
#endif
#include XHCI_DEVEV_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The model ------------------------------------------------------ */

#define RING_PA   0x0F001000UL
#define NDEV      3
#define NPIPE     8
#define NXFER     8
#define LOCATION  1
#define SLOT_A    5UL
#define SLOT_B    9UL

typedef struct _SG_BUFFER {
    USBPORT_SCATTER_GATHER_LIST List;
    USBPORT_SCATTER_GATHER_ELEMENT More[XHCI_XFER_MAX_DATA_TRBS];
} SG_BUFFER;

typedef struct _PIPEMEM {
    XHCI_TRB Mem[32];
    XHCI_TRANSFER Xfers[NXFER];
    SG_BUFFER Sg;
    XHCI_TRB Scratch[XHCI_XFER_MAX_CONTROL_TRBS];
    ULONG NextXfer;
} PIPEMEM;

static XHCI_CORE Core;
static HCD_USB_DEVICE Dev[NDEV];
static HCD_PIPE PipeStore[NPIPE];
static PIPEMEM PMem[NPIPE + 1];
static XHCI_TRB Ep0Mem[NDEV][32];
static HCD_STREAMS StreamsStore;
static HCD_ISO_BLOCK IsoStub;
static int HostToken;
#define HOST ((struct _HCD_CONTROLLER *)&HostToken)
#define RHOST ((RDCU_HOST *)&HostToken)

/* ---- The fake host: what the layer asked --------------------------- */

static ULONG LockDepth, LockFaults, Acquires, Releases;
static ULONG Wakes, WakeFaults, EventSets;
static RDCU_EVENT *EventSetLast;
static ULONG IoDeferredCalls, IoDeferredHostOk;
static ULONG Waiting, WaitingAsks, TotalFaults;
static PHCD_PIPE WaitingFor;
static PXHCI_TRANSFER Retired[16];
static ULONG RetiredCount, RetiredLockFaults;
static ULONG RefillFlushes;
static ULONG HubRetired, BotRetired;
static PHCD_USB_DEVICE HubRetiredDev, BotRetiredDev;
static ULONG BotHostOk;
static ULONG CycleMarks, CycleReason, CycleDci;
static PHCD_USB_DEVICE CycleDev;
static ULONG LeftHrcst, LeftHrcstLockOk;
static ULONG DryCalls, DryAt;
static PXHCI_ISO_TIMING DryTiming;
static ULONG Bells, BellSlot, BellValue;
static ULONG BudgetAnswer;
static ULONG BudgetAsks, BudgetCode;
static ULONG Units;
static ULONG VidPid;

#define MAXNOTE 32
static struct {
    char Label[24];
    ULONG Value;
    ULONG Locked;
} Notes[MAXNOTE];
static ULONG NoteCount;

static void note(const char *label, ULONG value, ULONG locked)
{
    if (NoteCount < MAXNOTE) {
        strncpy(Notes[NoteCount].Label, label, sizeof(Notes[0].Label) - 1);
        Notes[NoteCount].Label[sizeof(Notes[0].Label) - 1] = 0;
        Notes[NoteCount].Value = value;
        Notes[NoteCount].Locked = locked;
    }
    NoteCount++;
}

static ULONG notes_of(const char *label)
{
    ULONG i, n = 0;

    for (i = 0; i < NoteCount && i < MAXNOTE; i++)
        if (strcmp(Notes[i].Label, label) == 0)
            n++;
    return n;
}

static ULONG note_value(const char *label, ULONG nth)
{
    ULONG i;

    for (i = 0; i < NoteCount && i < MAXNOTE; i++)
        if (strcmp(Notes[i].Label, label) == 0 && nth-- == 0)
            return Notes[i].Value;
    return 0xDEADBEEFUL;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    Acquires++;
    if (LockDepth++ != 0)
        LockFaults++;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    Releases++;
    if (LockDepth-- != 1)
        LockFaults++;
}

void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    if (host != RHOST)
        WakeFaults++;
    EventSets++;
    EventSetLast = ev;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    if (host != RHOST)
        WakeFaults++;
    Wakes++;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    note(label, value, 0);
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    note(label, value, 1);
}

ULONG XhciLogErrorBudget(PXHCI_LOG log, ULONG completionCode)
{
    (void)log;
    BudgetAsks++;
    BudgetCode = completionCode;
    return BudgetAnswer;
}

ULONG hcdSysUnitsNow(VOID)
{
    return Units;
}

VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    IoDeferredCalls++;
    if (hc == HOST)
        IoDeferredHostOk++;
}

ULONG HcdPipeWaiting(PHCD_PIPE pipe)
{
    WaitingAsks++;
    return (Waiting != 0 && (WaitingFor == NULL || WaitingFor == pipe)) ? 1UL : 0UL;
}

VOID HcdIoRetired(PXHCI_CORE hc, PXHCI_TRANSFER t)
{
    if (hc != &Core || LockDepth != 1)
        RetiredLockFaults++;
    if (RetiredCount < 16)
        Retired[RetiredCount] = t;
    RetiredCount++;
}

VOID HcdIoRefillFlush(PXHCI_CORE hc)
{
    (void)hc;
    RefillFlushes++;
}

/* The doorbell again behind a completion (design record 0070): its own
 * suite is test_xhci_ringagain; here the unit only calls it, and a fake that
 * rings nothing keeps this suite on the layer above. */
static ULONG RingAgainCalls;
ULONG HcdIoRingAgainLocked(PXHCI_CORE hc, PHCD_PIPE pipe,
                           const XHCI_XFER_EVENT_RESULT *result)
{
    (void)hc;
    (void)pipe;
    (void)result;
    RingAgainCalls++;
    return 0;
}

VOID HcdHubXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    HubRetired++;
    HubRetiredDev = dev;
}

VOID XhciBotXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    BotRetired++;
    BotRetiredDev = dev;
    if (hc == &Core)
        BotHostOk++;
}

VOID HcdTolCycleMark(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG reason,
                     ULONG dci)
{
    (void)hc;
    CycleMarks++;
    CycleDev = dev;
    CycleReason = reason;
    CycleDci = dci;
}

VOID HcdEnumLeftHcrstLocked(PXHCI_CORE hc)
{
    (void)hc;
    LeftHrcst++;
    if (LockDepth == 1)
        LeftHrcstLockOk++;
}

ULONG HcdDeviceVidPid(PHCD_USB_DEVICE dev)
{
    (void)dev;
    return VidPid;
}

VOID XhciIsoTimingDry(PXHCI_ISO_TIMING t, ULONG at)
{
    DryCalls++;
    DryTiming = t;
    DryAt = at;
}

VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (void)ext;
    Bells++;
    BellSlot = slot;
    BellValue = value;
}

ULONG XhciQuirkOn(const XHCI_QUIRK_STATE *st, ULONG quirk)
{
    (void)st;
    (void)quirk;
    return 0;
}

VOID XhciQuirkOutcome(PXHCI_QUIRK_STATE st, ULONG quirk, ULONG outcome,
                      ULONG why)
{
    (void)st;
    (void)quirk;
    (void)outcome;
    (void)why;
}

ULONG XhciQuirkMatches(ULONG quirk, ULONG vendorDevice)
{
    (void)quirk;
    (void)vendorDevice;
    return 0;
}

/* ---- Event and request helpers (test_xfer.c's) --------------------- */

static ULONG event_dw2(ULONG completionCode, ULONG residual)
{
    return (residual & 0x00FFFFFFUL) | ((completionCode & 0xFFUL) << 24);
}

static ULONG event_dw3(ULONG slotId, ULONG dci)
{
    return (32UL << 10) | ((dci & 0x1FUL) << 16) | ((slotId & 0xFFUL) << 24);
}

static void event_make(XHCI_TRB *ev, ULONG pa, ULONG cc, ULONG residual,
                       ULONG slot, ULONG dci)
{
    ev->Param0 = pa;
    ev->Param1 = 0;
    ev->Status = event_dw2(cc, residual);
    ev->Control = event_dw3(slot, dci);
}

static void sg_init(SG_BUFFER *sg)
{
    memset(sg, 0, sizeof(*sg));
}

static void sg_add(SG_BUFFER *sg, ULONG pa, ULONG length, ULONG offset)
{
    USBPORT_SCATTER_GATHER_ELEMENT *e;

    e = &sg->List.SgElement[sg->List.SgElementCount];
    e->SgPhysicalAddressLo = pa;
    e->SgPhysicalAddressHi = 0;
    e->SgTransferLength = length;
    e->SgOffset = offset;
    sg->List.SgElementCount++;
}

static void reset_counts(void)
{
    TotalFaults += LockFaults + WakeFaults;
    LockDepth = LockFaults = Acquires = Releases = 0;
    Wakes = WakeFaults = EventSets = 0;
    EventSetLast = NULL;
    IoDeferredCalls = IoDeferredHostOk = 0;
    Waiting = WaitingAsks = 0;
    WaitingFor = NULL;
    memset(Retired, 0, sizeof(Retired));
    RetiredCount = RetiredLockFaults = 0;
    RefillFlushes = 0;
    HubRetired = BotRetired = 0;
    HubRetiredDev = BotRetiredDev = NULL;
    BotHostOk = 0;
    CycleMarks = CycleReason = CycleDci = 0;
    CycleDev = NULL;
    LeftHrcst = LeftHrcstLockOk = 0;
    DryCalls = DryAt = 0;
    DryTiming = NULL;
    Bells = BellSlot = BellValue = 0;
    BudgetAnswer = 1;
    BudgetAsks = BudgetCode = 0;
    Units = 0x1000;
    VidPid = 0x12345678UL;
    NoteCount = 0;
    memset(Notes, 0, sizeof(Notes));
}

/* A fresh controller with two devices on slots SLOT_A and SLOT_B and no
 * pipe open; Dev[0] is on location 1. */
static void reset_fake(void)
{
    ULONG i;

    memset(&Core, 0, sizeof(Core));
    memset(Dev, 0, sizeof(Dev));
    memset(PipeStore, 0, sizeof(PipeStore));
    memset(PMem, 0, sizeof(PMem));
    memset(&StreamsStore, 0, sizeof(StreamsStore));
    reset_counts();
    Core.Host = HOST;
    for (i = 0; i < NDEV; i++) {
        Dev[i].Controller = HOST;
        Dev[i].Location = LOCATION + i;
        Dev[i].Port = LOCATION + i;
        Dev[i].Route = 0x30 + i;
    }
    Dev[0].SlotId = SLOT_A;
    Dev[1].SlotId = SLOT_B;
    Core.SlotDevice[SLOT_A] = &Dev[0];
    Core.SlotDevice[SLOT_B] = &Dev[1];
    for (i = 0; i < NDEV; i++) {
        Dev[i].Ep0Pipe.Device = &Dev[i];
        Dev[i].Ep0Pipe.Dci = 1;
        Dev[i].Ep0Pipe.TransferType = XHCI_PIPE_XFER_CONTROL;
        Dev[i].Ep0Pipe.Queue = &Dev[i].Ep0Queue;
        Dev[i].Ep0Pipe.Ring = &Dev[i].Ep0;
        Dev[i].Ep0Pipe.XferCount = HCD_PIPE_XFERS;
        InitializeListHead(&Dev[i].Ep0Pipe.Held);
        XhciRingInit(&Dev[i].Ep0, Ep0Mem[i], RING_PA + 0x8000UL + i * 0x1000UL,
                     32, XHCI_RING_KIND_ENDPOINT);
        XhciXferQueueInit(&Dev[i].Ep0Queue);
    }
}

/* A pipe of device `d` at DCI `dci`, ring and queue its own. */
static PHCD_PIPE mkpipe(ULONG d, ULONG dci, ULONG type, ULONG which)
{
    PHCD_PIPE p;

    p = &PipeStore[which];
    memset(p, 0, sizeof(*p));
    p->Device = &Dev[d];
    p->Dci = dci;
    p->TransferType = type;
    p->MaxPacketSize = 64;
    p->Queue = &p->OwnQueue;
    p->Ring = &p->OwnRing;
    p->XferCount = HCD_PIPE_XFERS;
    InitializeListHead(&p->Held);
    XhciRingInit(p->Ring, PMem[which].Mem, RING_PA + which * 0x1000UL, 32,
                 XHCI_RING_KIND_ENDPOINT);
    XhciXferQueueInit(p->Queue);
    Dev[d].Pipes[dci] = p;
    return p;
}

/* One interrupt or bulk TD of `length` bytes in `nfrag` equal fragments (the
 * last takes the rest), the next record of the pipe's memory. */
static PXHCI_TRANSFER submit_td(ULONG which, PXHCI_TRANSFER_QUEUE q,
                                PXHCI_RING ring, ULONG length, ULONG nfrag,
                                PXHCI_TRANSFER use)
{
    PIPEMEM *m;
    XHCI_NORMAL_REQUEST req;
    PXHCI_TRANSFER t;
    ULONG i, each, off;

    m = &PMem[which];
    t = (use != NULL) ? use : &m->Xfers[m->NextXfer++];
    sg_init(&m->Sg);
    each = length / nfrag;
    for (i = 0, off = 0; i < nfrag; i++) {
        ULONG n = (i + 1 == nfrag) ? length - off : each;

        sg_add(&m->Sg, 0x0C000000UL + 0x400000UL * i, n, off);
        off += n;
    }
    req.TransferLength = length;
    req.DirectionIn = 1;
    req.MaxPacketSize = 64;
    req.SgList = &m->Sg.List;
    req.TdSizeForm = XHCI_TD_SIZE_FORM_PACKETS;
    req.MaxDataTrbs = 0;
    req.PacketAlign = 0;
    req.MaxBurstSize = 0;
    if (XhciXferSubmitNormal(q, ring, &req, 1, t, (PVOID)t, m->Scratch,
                             XHCI_XFER_MAX_CONTROL_TRBS) != XHCI_XFER_OK)
        return NULL;
    return t;
}

static PXHCI_TRANSFER td_on(PHCD_PIPE p, ULONG which, ULONG length,
                            ULONG nfrag)
{
    return submit_td(which, p->Queue, p->Ring, length, nfrag, NULL);
}

/* The Transfer Event for a record's first TRB. */
static void ev_at(XHCI_TRB *ev, PHCD_PIPE p, PXHCI_TRANSFER t, ULONG cc,
                  ULONG residual)
{
    event_make(ev, XhciRingTrbPA(p->Ring, t->FirstIndex), cc, residual,
               p->Device->SlotId, p->Dci);
}

static ULONG deliver(PHCD_PIPE p, PXHCI_TRANSFER t, ULONG cc, ULONG residual)
{
    XHCI_TRB ev;
    ULONG rc;

    ev_at(&ev, p, t, cc, residual);
    LockDepth = 1;
    rc = XhciSlotTransferEvent(&Core.Hc, &ev);
    LockDepth = 0;
    return rc;
}

static ULONG deliver_ev(const XHCI_TRB *ev)
{
    ULONG rc;

    LockDepth = 1;
    rc = XhciSlotTransferEvent(&Core.Hc, ev);
    LockDepth = 0;
    return rc;
}

/* ---- Slots and commands ------------------------------------------- */

static void case_slot_init(void)
{
    Case = "slot init";
    reset_fake();
    Core.SlotsUnproven = 1;
    Core.Hc.Retry.ReleaseProved = 1;
    XhciSlotInit(&Core.Hc);
    CHECK(Core.SlotsUnproven == 0, "the HCRST's proof clears SlotsUnproven");
    CHECK(Core.Hc.Retry.ReleaseProved == 0, "a proof ends with the HCRST");
    CHECK(LeftHrcst == 1, "the left command's debt ended once");
    CHECK(LeftHrcstLockOk == 1, "ended with the controller lock held");
    CHECK(Acquires == 1 && Releases == 1 && LockFaults == 0,
          "one hold of the lock, released");
}

static void left_owed(ULONG pa, ULONG gen)
{
    Core.Left.Owed = XHCI_LEFT_OWED;
    Core.Left.End = XHCI_LEFT_HOW_NONE;
    Core.Left.PA = pa;
    Core.Left.Gen = gen;
}

static void case_command_event(void)
{
    Case = "command event";
    reset_fake();
    Core.CmdDoneLost = 1;
    Core.Hc.LastCommandTrbPA = 0x0F002040UL;
    Core.Hc.CommandGeneration = 7;
    left_owed(0x0F002040UL, 7);
    XhciSlotCommandEvent(&Core.Hc, XHCI_CC_SUCCESS,
                         event_dw3(SLOT_A, 0));
    CHECK(Core.CmdDoneCode == XHCI_CC_SUCCESS, "code recorded");
    CHECK(Core.CmdDoneControl == event_dw3(SLOT_A, 0), "control recorded");
    CHECK(Core.CmdDoneLost == 0, "a completion is not a loss");
    CHECK(Core.CmdDonePA == 0x0F002040UL, "the engine's matched TRB kept");
    CHECK(EventSets == 1 && EventSetLast == &Core.CmdDoneEvent,
          "the waiter's event set, once");
    CHECK(Core.Left.End == XHCI_LEFT_HOW_DONE, "the left command ended done");
    CHECK(Core.Left.Code == XHCI_CC_SUCCESS, "its code kept");
    CHECK(Core.Left.SlotId == SLOT_A, "its slot kept");

    /* each term of the match alone defeats it */
    reset_fake();
    Core.Hc.LastCommandTrbPA = 0x0F002040UL;
    Core.Hc.CommandGeneration = 7;
    left_owed(0x0F002040UL, 8);
    XhciSlotCommandEvent(&Core.Hc, XHCI_CC_SUCCESS, event_dw3(SLOT_A, 0));
    CHECK(Core.Left.End == XHCI_LEFT_HOW_NONE, "another generation: not ours");
    left_owed(0x0F002050UL, 7);
    XhciSlotCommandEvent(&Core.Hc, XHCI_CC_SUCCESS, event_dw3(SLOT_A, 0));
    CHECK(Core.Left.End == XHCI_LEFT_HOW_NONE, "another TRB: not ours");
    left_owed(0x0F002040UL, 7);
    Core.Left.Owed = XHCI_LEFT_SETTLING;
    XhciSlotCommandEvent(&Core.Hc, XHCI_CC_SUCCESS, event_dw3(SLOT_A, 0));
    CHECK(Core.Left.End == XHCI_LEFT_HOW_NONE, "not owed: nothing recorded");
    left_owed(0x0F002040UL, 7);
    Core.Left.End = XHCI_LEFT_HOW_LOST;
    XhciSlotCommandEvent(&Core.Hc, XHCI_CC_SUCCESS, event_dw3(SLOT_A, 0));
    CHECK(Core.Left.End == XHCI_LEFT_HOW_LOST, "an ended debt is not ended again");
    CHECK(Core.Left.Code == 0 && Core.Left.SlotId == 0, "and keeps no code");
    CHECK(EventSets == 4, "the waiter is woken whatever the debt");
}

static void case_command_abort(void)
{
    Case = "command abort ended";
    reset_fake();
    Core.Hc.CommandAbortEndedPA = 0x0F003000UL;
    Core.Hc.CommandAbortEndedGen = 3;
    Core.Hc.CommandAbortEndedHow = 2;
    left_owed(0x0F003000UL, 3);
    XhciSlotCommandAbortEnded(&Core.Hc);
    CHECK(Core.CmdAbort.Set != 0 && Core.CmdAbort.PA == 0x0F003000UL &&
              Core.CmdAbort.Gen == 3 && Core.CmdAbort.How == 2,
          "the waiter's mark set from the abandoned TRB, generation, how");
    CHECK(Core.Left.End == XHCI_LEFT_HOW_LOST, "the left command lost");
    CHECK(EventSets == 1 && EventSetLast == &Core.CmdDoneEvent,
          "the waiter woken");

    left_owed(0x0F003000UL, 4);
    XhciSlotCommandAbortEnded(&Core.Hc);
    CHECK(Core.Left.End == XHCI_LEFT_HOW_NONE, "another generation: kept");
    left_owed(0x0F003010UL, 3);
    XhciSlotCommandAbortEnded(&Core.Hc);
    CHECK(Core.Left.End == XHCI_LEFT_HOW_NONE, "another TRB: kept");
    left_owed(0x0F003000UL, 3);
    Core.Left.Owed = XHCI_LEFT_CLEAR;
    XhciSlotCommandAbortEnded(&Core.Hc);
    CHECK(Core.Left.End == XHCI_LEFT_HOW_NONE, "not owed: kept");
    left_owed(0x0F003000UL, 3);
    Core.Left.End = XHCI_LEFT_HOW_DONE;
    XhciSlotCommandAbortEnded(&Core.Hc);
    CHECK(Core.Left.End == XHCI_LEFT_HOW_DONE, "already ended: kept");
    CHECK(EventSets == 5, "woken each time");
}

static void case_command_lost(void)
{
    Case = "command lost";
    reset_fake();
    Core.Hc.CommandGeneration = 6;
    left_owed(0x0F004000UL, 6);
    XhciSlotCommandLost(&Core.Hc);
    CHECK(Core.CmdDoneLost == 1, "the waiter told of the loss");
    CHECK(Core.Left.End == XHCI_LEFT_HOW_LOST, "the left command lost");
    CHECK(EventSets == 1 && EventSetLast == &Core.CmdDoneEvent, "woken");

    left_owed(0x0F004000UL, 5);
    XhciSlotCommandLost(&Core.Hc);
    CHECK(Core.Left.End == XHCI_LEFT_HOW_NONE, "a generation before: kept");
    left_owed(0x0F004000UL, 6);
    Core.Left.Owed = XHCI_LEFT_SETTLING;
    XhciSlotCommandLost(&Core.Hc);
    CHECK(Core.Left.End == XHCI_LEFT_HOW_NONE, "not owed: kept");
    left_owed(0x0F004000UL, 6);
    Core.Left.End = XHCI_LEFT_HOW_DONE;
    XhciSlotCommandLost(&Core.Hc);
    CHECK(Core.Left.End == XHCI_LEFT_HOW_DONE, "ended already: kept");
}

static void case_slot_fatal_command(void)
{
    Case = "slot fatal (command)";
    reset_fake();
    XhciSlotCommandSlotFatal(&Core.Hc, XHCI_CC_INCOMPATIBLE_DEVICE,
                             event_dw3(SLOT_A, 0));
    CHECK(Core.SlotFatalEvents == 1, "counted");
    CHECK(Dev[0].SlotFatal == 1, "the device on the slot marked");
    CHECK(Dev[1].SlotFatal == 0, "no other");
    CHECK(Wakes == 1, "the thread woken");
    CHECK(notes_of("slot.fatal") == 1 &&
              note_value("slot.fatal", 0) ==
                  ((SLOT_A << 8) | XHCI_CC_INCOMPATIBLE_DEVICE) &&
              Notes[0].Locked == 1,
          "noted under the lock with slot << 8 | code");

    XhciSlotCommandSlotFatal(&Core.Hc, XHCI_CC_INCOMPATIBLE_DEVICE,
                             event_dw3(SLOT_A, 0));
    CHECK(Core.SlotFatalEvents == 2, "counted again");
    CHECK(notes_of("slot.fatal") == 1, "the note only for the first mark");
    CHECK(Wakes == 2, "woken again");

    XhciSlotCommandSlotFatal(&Core.Hc, XHCI_CC_INCOMPATIBLE_DEVICE,
                             event_dw3(0, 0));
    CHECK(Core.SlotFatalEvents == 3 && Wakes == 2,
          "slot 0: counted, nothing marked, no wake");
    XhciSlotCommandSlotFatal(&Core.Hc, XHCI_CC_INCOMPATIBLE_DEVICE,
                             event_dw3(XHCI_MAX_SLOTS + 1, 0));
    CHECK(Core.SlotFatalEvents == 4 && Wakes == 2,
          "past the table: counted, nothing marked");
    XhciSlotCommandSlotFatal(&Core.Hc, XHCI_CC_INCOMPATIBLE_DEVICE,
                             event_dw3(7, 0));
    CHECK(Core.SlotFatalEvents == 5 && Wakes == 2 && notes_of("slot.fatal") == 1,
          "a slot holding no device: counted only");
    XhciSlotCommandSlotFatal(&Core.Hc, XHCI_CC_INCOMPATIBLE_DEVICE,
                             event_dw3(XHCI_MAX_SLOTS, 0));
    CHECK(Core.SlotFatalEvents == 6 && Wakes == 2,
          "the last slot in range is looked up (and holds none)");
    Core.SlotDevice[XHCI_MAX_SLOTS] = &Dev[2];
    Dev[2].SlotId = XHCI_MAX_SLOTS;
    XhciSlotCommandSlotFatal(&Core.Hc, XHCI_CC_INCOMPATIBLE_DEVICE,
                             event_dw3(XHCI_MAX_SLOTS, 0));
    CHECK(Dev[2].SlotFatal == 1, "the last slot marks its device");
    Core.SlotDevice[1] = &Dev[1];
    XhciSlotCommandSlotFatal(&Core.Hc, XHCI_CC_INCOMPATIBLE_DEVICE,
                             event_dw3(1, 0));
    CHECK(Dev[1].SlotFatal == 1, "slot 1, the first in range, marks its device");
}

static void case_deferred_work(void)
{
    Case = "deferred work";
    reset_fake();
    XhciSlotDeferredWork(&Core.Hc, 3);
    CHECK(IoDeferredCalls == 1 && IoDeferredHostOk == 1,
          "the completion pass asked once with the host's handle");
}

/* ---- Transfer events: matched ------------------------------------- */

static void case_event_bulk_success(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    ULONG rc;

    Case = "event: bulk success";
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    CHECK(t != NULL, "submitted");
    rc = deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(rc == 0, "no reset asked");
    CHECK(RetiredCount == 1 && Retired[0] == t, "the TD's record retired");
    CHECK(RetiredLockFaults == 0, "retired with the lock held");
    CHECK(Core.Counters.TransfersCompleted == 1, "counted completed");
    CHECK(RefillFlushes == 1, "the refills flushed once, after the walk");
    CHECK(p->Queue->Count == 0, "the queue emptied");
    CHECK(t->BytesTransferred == 8, "its length the whole request");
    CHECK(t->UsbdStatus == XHCI_USBD_STATUS_SUCCESS, "success");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 1,
          "the location's progress counted");
    CHECK(Core.Hc.Tol.Stats.Codes[XHCI_CC_SUCCESS] == 1,
          "the code in the histogram");
    CHECK(NoteCount == 0, "no note for a success");
    CHECK(BudgetAsks == 0, "the error budget not asked");
    CHECK(p->Halted == 0 && p->DrainPending == 0, "the pipe untouched");
    CHECK(Wakes == 0, "no wake");
    CHECK(Core.Hc.Why.Staged == 0, "no reason staged");

    /* the progress is the location's: out of range, none */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    Dev[0].Location = 0;
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(RetiredCount == 1, "retired still");
    CHECK(Core.Ports[0].TolCompletions == 0, "location 0 holds no count");
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    Dev[0].Location = HCD_PORT_COUNT + 1;
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(RetiredCount == 1, "retired still (location past the table)");
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    Dev[0].Location = HCD_PORT_COUNT;
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(Core.Ports[HCD_PORT_COUNT - 1].TolCompletions == 1,
          "the last location counts");
}

static void case_event_bulk_short(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;

    Case = "event: bulk short packet";
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_SHORT_PACKET, 3);
    CHECK(RetiredCount == 1 && Retired[0] == t, "a short packet on the last TRB retires");
    CHECK(t->BytesTransferred == 5, "5 of 8 bytes moved");
    CHECK(t->UsbdStatus == XHCI_USBD_STATUS_SUCCESS, "still a success");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 1, "counted as progress");
    CHECK(NoteCount == 0, "no note for a short packet");
    CHECK(Core.Hc.Tol.Stats.Codes[XHCI_CC_SHORT_PACKET] == 1,
          "histogram counts code 13");
}

static void case_event_bulk_stall(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    ULONG rc;

    Case = "event: bulk stall";
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    rc = deliver(p, t, XHCI_CC_STALL, 8);
    CHECK(rc == 0, "a stall asks no reset");
    CHECK(RetiredCount == 1 && Retired[0] == t, "retired");
    CHECK(t->UsbdStatus == XHCI_USBD_STATUS_STALL_PID, "stalled status");
    CHECK(p->Halted == 1, "the pipe halted, the client's to reset");
    CHECK(p->DrainPending == 0 && Core.CancelWork == 0, "no drain owed");
    CHECK(Core.Hc.Tol.Stats.QueueHalts == 1, "a halt on a matched TD counted");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 0,
          "a failed transfer is no progress");
    CHECK(BudgetAsks == 1 && BudgetCode == XHCI_CC_STALL,
          "the error budget asked for the code");
    CHECK(notes_of("xfer.error") == 1 &&
              note_value("xfer.error", 0) ==
                  ((SLOT_A << 16) | (2UL << 8) | XHCI_CC_STALL),
          "the first record noted with slot, endpoint and code");
    CHECK(notes_of("at") == 1 && note_value("at", 0) == 0x1000UL,
          "and when, in the same hold");
    CHECK(Core.Hc.LogErrorsOverBudget == 0, "none over budget");
    CHECK(CycleMarks == 0, "matched and claimed: no cycle mark");
    CHECK(StreamsStore.Count == 0 && p->StreamFault == 0, "no stream fault");

    /* over budget: counted, not noted */
    reset_fake();
    BudgetAnswer = 0;
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_STALL, 8);
    CHECK(notes_of("xfer.error") == 0 && notes_of("at") == 0,
          "over budget: no note");
    CHECK(Core.Hc.LogErrorsOverBudget == 1, "over budget: counted");

    /* a stall on a stream's own pipe: the endpoint's recovery moves it */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    p->StreamId = 3;
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_STALL, 8);
    CHECK(p->Halted == 1 && p->StreamFault == 1,
          "a stream pipe's stall marks the stream's own fault");
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_STALL, 8);
    CHECK(p->StreamFault == 0, "an endpoint pipe's stall is not a stream fault");
}

static void case_event_notes_by_code(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    static const ULONG quiet[] = {
        XHCI_CC_SUCCESS, XHCI_CC_SHORT_PACKET, XHCI_CC_STOPPED,
        XHCI_CC_STOPPED_LENGTH_INVALID, XHCI_CC_STOPPED_SHORT_PACKET,
        XHCI_CC_VENDOR_INFO_MIN, XHCI_CC_VENDOR_INFO_MAX, 230 };
    static const ULONG loud[] = {
        XHCI_CC_STALL, XHCI_CC_BABBLE, XHCI_CC_TRB_ERROR,
        XHCI_CC_EP_NOT_ENABLED, XHCI_CC_RING_UNDERRUN, XHCI_CC_EVENT_LOST,
        XHCI_CC_VENDOR_ERROR_MIN, XHCI_CC_VENDOR_ERROR_MAX,
        XHCI_CC_VENDOR_INFO_MIN - 1, XHCI_CC_INVALID };
    ULONG i;
    XHCI_TRB ev;

    Case = "event: the histogram and the error notes by code";
    for (i = 0; i < sizeof(quiet) / sizeof(quiet[0]); i++) {
        reset_fake();
        p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
        t = td_on(p, 0, 8, 1);
        (void)t;
        /* an unmatched pointer: only the counting of the code is under test */
        event_make(&ev, XhciRingTrbPA(p->Ring, 20), quiet[i], 0, SLOT_A, 2);
        deliver_ev(&ev);
        CHECK(Core.Hc.Tol.Stats.Codes[quiet[i]] == 1, "code counted");
        CHECK(notes_of("xfer.error") == 0 && BudgetAsks == 0,
              "a quiet code asks no budget and notes nothing");
    }
    for (i = 0; i < sizeof(loud) / sizeof(loud[0]); i++) {
        reset_fake();
        p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
        t = td_on(p, 0, 8, 1);
        (void)t;
        event_make(&ev, XhciRingTrbPA(p->Ring, 20), loud[i], 0, SLOT_A, 2);
        deliver_ev(&ev);
        CHECK(Core.Hc.Tol.Stats.Codes[loud[i]] == 1, "code counted");
        CHECK(BudgetAsks == 1 && BudgetCode == loud[i],
              "an error code asks the budget");
        CHECK(notes_of("xfer.error") == 1, "and is noted");
    }
}

/* One control TD of `length` data bytes (0 for none) on EP0's ring, recorded
 * in `t`. */
static PXHCI_TRANSFER ctl_td(PXHCI_TRANSFER t, ULONG length)
{
    static XHCI_CONTROL_REQUEST req;
    static SG_BUFFER sg;
    static XHCI_TRB scratch[XHCI_XFER_MAX_CONTROL_TRBS];
    PHCD_PIPE p;

    p = &Dev[0].Ep0Pipe;
    sg_init(&sg);
    if (length != 0)
        sg_add(&sg, 0x0A123000UL, length, 0);
    memset(&req, 0, sizeof(req));
    req.Setup.bmRequestType = 0x80;
    req.Setup.bRequest = 6;
    req.Setup.wValue = 0x0100;
    req.Setup.wLength = (USHORT)length;
    req.TransferLength = length;
    req.TransferFlagsIn = 1;
    req.MaxPacketSize = 64;
    req.SgList = &sg.List;
    req.TdSizeForm = XHCI_TD_SIZE_FORM_PACKETS;
    if (XhciXferSubmitControl(p->Queue, p->Ring, &req, t, (PVOID)t, scratch,
                              XHCI_XFER_MAX_CONTROL_TRBS) != XHCI_XFER_OK)
        return NULL;
    return t;
}

static void case_event_ep0(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG rc;

    Case = "event: endpoint 0";
    reset_fake();
    p = &Dev[0].Ep0Pipe;
    t = ctl_td(&Dev[0].Ep0Xfer, 18);
    CHECK(t != NULL, "control TD submitted");
    event_make(&ev, XhciRingTrbPA(p->Ring, t->LastIndex), XHCI_CC_SUCCESS, 0,
               SLOT_A, 1);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "no reset");
    CHECK(Dev[0].Ep0Done == 1, "the thread's own record: its wait ended");
    CHECK(EventSets == 1 && EventSetLast == &Core.XferDoneEvent,
          "the transfer-done event set");
    CHECK(RetiredCount == 0 && Core.Counters.TransfersCompleted == 0,
          "not a URB's: nothing handed to the deferred work");
    CHECK(RefillFlushes == 1, "refills flushed");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 1, "progress counted");
    CHECK(p->Queue->Count == 0, "retired from the queue");

    /* a URB's record on EP0 goes to the deferred work */
    reset_fake();
    p = &Dev[0].Ep0Pipe;
    t = ctl_td(&PMem[NPIPE].Xfers[0], 18);
    CHECK(t != NULL, "URB's control TD submitted");
    event_make(&ev, XhciRingTrbPA(p->Ring, t->LastIndex), XHCI_CC_SUCCESS, 0,
               SLOT_A, 1);
    deliver_ev(&ev);
    CHECK(Dev[0].Ep0Done == 0 && EventSets == 0, "the thread's wait untouched");
    CHECK(RetiredCount == 1 && Retired[0] == t, "the record retired");
    CHECK(Core.Counters.TransfersCompleted == 1, "counted");

    /* a stall: the thread owes Reset Endpoint and Set TR Dequeue */
    reset_fake();
    p = &Dev[0].Ep0Pipe;
    t = ctl_td(&Dev[0].Ep0Xfer, 18);
    event_make(&ev, XhciRingTrbPA(p->Ring, t->DataFirstIndex), XHCI_CC_STALL,
               18, SLOT_A, 1);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "a stall is not a reset");
    CHECK(Dev[0].Ep0Halted == 1, "EP0 halted for the thread");
    CHECK(Core.Ep0Recoveries == 1, "counted");
    CHECK(Wakes >= 1, "the thread woken");
    CHECK(Dev[0].Ep0Pipe.DrainPending == 0 && Core.CancelWork == 0,
          "no drain owed");
    CHECK(Dev[0].Ep0Done == 1, "the thread's record completed with its error");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 0, "no progress");

    /* a fatal code on EP0 names the device when the TD matched */
    reset_fake();
    VidPid = 0xABCD0123UL;
    p = &Dev[0].Ep0Pipe;
    t = ctl_td(&Dev[0].Ep0Xfer, 18);
    event_make(&ev, XhciRingTrbPA(p->Ring, t->DataFirstIndex),
               XHCI_CC_UNDEFINED_ERROR, 0, SLOT_A, 1);
    rc = deliver_ev(&ev);
    CHECK(rc == 1, "a fatal code asks a controller reset");
    CHECK(RetiredCount == 0 && Dev[0].Ep0Done == 0, "nothing retired by it");
    CHECK(Core.Hc.Why.Staged == XHCI_WHY_XFER_FATAL &&
              Core.Hc.Why.StagedExtra == XHCI_CC_UNDEFINED_ERROR,
          "the reason staged with the code");
    CHECK(Core.Hc.Why.StagedSlot == SLOT_A &&
              Core.Hc.Why.StagedPort == (Dev[0].Port & 0xFFUL) &&
              Core.Hc.Why.StagedRoute == Dev[0].Route &&
              Core.Hc.Why.StagedVidPid == 0xABCD0123UL,
          "naming the device whose TD matched");
}

static void case_event_hub_bot(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;

    Case = "event: hub status and Bulk-Only records";
    reset_fake();
    p = mkpipe(0, 3, XHCI_PIPE_XFER_INTERRUPT, 0);
    t = submit_td(0, p->Queue, p->Ring, 2, 1, &Dev[0].HubXfer);
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(HubRetired == 1 && HubRetiredDev == &Dev[0],
          "the hub's status report goes to the hub's own path");
    CHECK(RetiredCount == 0 && Core.Counters.TransfersCompleted == 0 &&
              BotRetired == 0,
          "not to the deferred work, not counted");
    CHECK(RefillFlushes == 1, "refills flushed after the walk");

    reset_fake();
    p = mkpipe(0, 3, XHCI_PIPE_XFER_BULK, 0);
    t = submit_td(0, p->Queue, p->Ring, 8, 1, &Dev[0].BotXfer);
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(BotRetired == 1 && BotRetiredDev == &Dev[0] && BotHostOk == 1,
          "the medium check goes to Bulk-Only's own path, core controller");
    CHECK(RetiredCount == 0 && HubRetired == 0 &&
              Core.Counters.TransfersCompleted == 0,
          "not to the deferred work");
}

/* ---- Transfer events: not matched ---------------------------------- */

static void case_event_no_pipe(void)
{
    XHCI_TRB ev;
    ULONG rc;

    Case = "event: no pipe";
    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_SUCCESS, 0, 7, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "a slot holding no device: no reset for a success");
    CHECK(Core.Counters.TransferEventsUnclaimed == 1, "counted unclaimed");
    CHECK(Core.Hc.Tol.Stats.Codes[XHCI_CC_SUCCESS] == 1, "the code counted");
    CHECK(CycleMarks == 0, "no device, no cycle");

    /* slot 0 and a slot past the table */
    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_SUCCESS, 0, 0, 2);
    deliver_ev(&ev);
    event_make(&ev, 0x0F001000UL, XHCI_CC_SUCCESS, 0, XHCI_MAX_SLOTS + 1, 2);
    deliver_ev(&ev);
    event_make(&ev, 0x0F001000UL, XHCI_CC_SUCCESS, 0, SLOT_A, 0);
    deliver_ev(&ev);
    CHECK(Core.Counters.TransferEventsUnclaimed == 3,
          "slot 0, slot 33 and endpoint 0 each name no pipe");

    /* a device without that pipe open */
    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_SUCCESS, 0, SLOT_A, 9);
    deliver_ev(&ev);
    CHECK(Core.Counters.TransferEventsUnclaimed == 1, "an endpoint not open");

    /* a fatal code: still escalated, no device named */
    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_UNDEFINED_ERROR, 0, 7, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 1, "a fatal code on no pipe still asks the reset");
    CHECK(Core.Hc.Why.Staged == XHCI_WHY_XFER_FATAL &&
              Core.Hc.Why.StagedExtra == XHCI_CC_UNDEFINED_ERROR,
          "the reason staged with the code");
    CHECK(Core.Hc.Why.StagedSlot == 0 && Core.Hc.Why.StagedPort == 0 &&
              Core.Hc.Why.StagedVidPid == 0,
          "no device named: the slot may have been recycled");

    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_EVENT_LOST, 0, 7, 2);
    CHECK(deliver_ev(&ev) == 1, "Event Lost on no pipe asks the reset");
    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_VENDOR_ERROR_MIN, 0, 7, 2);
    CHECK(deliver_ev(&ev) == 1, "a vendor error code is fatal too");
    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_STALL, 0, 7, 2);
    CHECK(deliver_ev(&ev) == 0, "a non-fatal error: no reset");
    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_EP_NOT_ENABLED, 0, 7, 2);
    CHECK(deliver_ev(&ev) == 0, "a refused code is not fatal");
}

static void case_event_no_pipe_cycle(void)
{
    XHCI_TRB ev;

    Case = "event: no pipe, the cycle mark";
    /* a refused code on a slot naming a device, tolerance on: marked */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    event_make(&ev, 0x0F001000UL, XHCI_CC_EP_NOT_ENABLED, 0, SLOT_A, 9);
    deliver_ev(&ev);
    CHECK(CycleMarks == 1 && CycleDev == &Dev[0] &&
              CycleReason == XHCI_TOL_CYCLE_REFUSED_CODE && CycleDci == 9,
          "the device marked for its refused code, with the endpoint");
    /* tolerance off: nothing */
    reset_fake();
    event_make(&ev, 0x0F001000UL, XHCI_CC_EP_NOT_ENABLED, 0, SLOT_A, 9);
    deliver_ev(&ev);
    CHECK(CycleMarks == 0, "RdcUsbTolerance 0: no mark");
    /* the slot holds no device */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    event_make(&ev, 0x0F001000UL, XHCI_CC_EP_NOT_ENABLED, 0, 7, 9);
    deliver_ev(&ev);
    CHECK(CycleMarks == 0, "no device on the slot: no mark");
    /* a claimed code: not a refused one */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    event_make(&ev, 0x0F001000UL, XHCI_CC_STALL, 0, SLOT_A, 9);
    deliver_ev(&ev);
    CHECK(CycleMarks == 0, "a claimed code with no endpoint open: no mark");
    /* an Event Data event carries no pointer to judge */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    event_make(&ev, 0x0F001000UL, XHCI_CC_EP_NOT_ENABLED, 0, SLOT_A, 9);
    ev.Control |= XHCI_TRB_ED;
    deliver_ev(&ev);
    CHECK(CycleMarks == 0, "an Event Data event is not judged");
    CHECK(Core.Counters.TransferEventsUnclaimed == 1, "still counted unclaimed");
}

static void case_event_unmatched(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG i;
    ULONG rc;

    Case = "event: unmatched, trailing and stale";
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    event_make(&ev, XhciRingTrbPA(p->Ring, 20), XHCI_CC_SUCCESS, 0, SLOT_A, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "an event inside no TD asks no reset");
    CHECK(p->Queue->UnmatchedEvents == 1, "counted by the queue");
    CHECK(Core.Hc.Tol.Stats.QueueUnmatched == 1, "summed on the controller");
    CHECK(notes_of("xfer.unmatched") == 1 &&
              note_value("xfer.unmatched", 0) == ((SLOT_A << 16) | (2UL << 8)),
          "noted with slot, endpoint and stream");
    CHECK(notes_of("xfer.unmatched.trb") == 1 &&
              note_value("xfer.unmatched.trb", 0) == ev.Param0,
          "and the TRB it names");
    CHECK(RetiredCount == 0 && p->Queue->Count == 1, "retires nothing");
    CHECK(Core.Counters.TransferEventsUnclaimed == 0,
          "it was the pipe's, not unclaimed");
    CHECK(CycleMarks == 0, "a success inside no TD: no mark");

    /* the first eight of a start only */
    for (i = 0; i < 12; i++)
        deliver_ev(&ev);
    CHECK(Core.Hc.Tol.Stats.QueueUnmatched == 13, "all counted");
    CHECK(notes_of("xfer.unmatched") == 8 && notes_of("xfer.unmatched.trb") == 8,
          "eight noted, no more");

    /* the same event twice: the second finds the TD gone (stale) */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(RetiredCount == 1, "retired by the first");
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(RetiredCount == 1, "never retired twice");
    CHECK(Core.Counters.TransfersCompleted == 1, "completed once");
    CHECK(p->Queue->UnmatchedEvents == 1 &&
              Core.Hc.Tol.Stats.QueueUnmatched == 1,
          "the second is an unmatched event");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 1, "and no progress");

    /* an unmatched stall: marked for the halt with no TD, tolerance on */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    event_make(&ev, XhciRingTrbPA(p->Ring, 20), XHCI_CC_STALL, 0, SLOT_A, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "no reset");
    CHECK(CycleMarks == 1 && CycleDev == &Dev[0] &&
              CycleReason == XHCI_TOL_CYCLE_HALT_NO_TD && CycleDci == 2,
          "a halt inside no TD marks the device");
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    event_make(&ev, XhciRingTrbPA(p->Ring, 20), XHCI_CC_STALL, 0, SLOT_A, 2);
    deliver_ev(&ev);
    CHECK(CycleMarks == 0, "RdcUsbTolerance 0: no mark");
    /* pointer zero: off the ring, unattributed too */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    event_make(&ev, 0, XHCI_CC_STALL, 0, SLOT_A, 2);
    deliver_ev(&ev);
    CHECK(CycleMarks == 1 && p->Queue->ForeignEvents == 1,
          "a zero pointer is unattributed: marked, counted foreign");
    CHECK(Core.Hc.Tol.Stats.QueueForeign == 1, "and summed");
    CHECK(Core.Hc.Tol.Stats.QueueUnmatched == 0 &&
              notes_of("xfer.unmatched") == 0,
          "not an unmatched one");
}

static void case_event_refused_code(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG rc;

    Case = "event: a refused code on an open pipe";
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_EP_NOT_ENABLED, 0);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "no reset");
    CHECK(RetiredCount == 0 && p->Queue->Count == 1, "nothing retired");
    CHECK(p->Queue->BadCodes == 1 && Core.Hc.Tol.Stats.QueueBadCodes == 1,
          "counted as a bad code, summed");
    CHECK(CycleMarks == 1 && CycleReason == XHCI_TOL_CYCLE_REFUSED_CODE &&
              CycleDev == &Dev[0] && CycleDci == 2,
          "the device marked: the Disable Slot takes the TRBs back");
    CHECK(p->Halted == 0, "the pipe not halted");

    /* an isochronous pipe's events never mark the device */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    p = mkpipe(0, 2, XHCI_PIPE_XFER_ISOCH, 0);
    p->Iso = &IsoStub;
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_EP_NOT_ENABLED, 0);
    deliver_ev(&ev);
    CHECK(CycleMarks == 0, "isochronous: no mark");
}

static void case_event_high_pointer(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG rc;

    Case = "event: a pointer above 4 GB";
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_SUCCESS, 0);
    ev.Param1 = 1;
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "a success: no reset");
    CHECK(RetiredCount == 0 && p->Queue->Count == 1,
          "refused as foreign: the low dword alone aliases the queued TD, not retired");
    CHECK(Core.Hc.Tol.Stats.QueueForeign >= 1, "counted foreign");
    CHECK(p->Queue->ForeignEvents == 1, "by the queue once");
    CHECK(Core.Counters.TransferEventsUnclaimed == 0, "the pipe's, not unclaimed");

    /* a fatal code is escalated, naming no device */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_UNDEFINED_ERROR, 0);
    ev.Param1 = 1;
    rc = deliver_ev(&ev);
    CHECK(rc == 1, "a fatal code above 4 GB asks the reset");
    CHECK(Core.Hc.Why.Staged == XHCI_WHY_XFER_FATAL &&
              Core.Hc.Why.StagedExtra == XHCI_CC_UNDEFINED_ERROR &&
              Core.Hc.Why.StagedSlot == 0,
          "the reason staged, no device named");
    CHECK(RetiredCount == 0, "nothing retired");

    /* its cycle mark: a refused code, tolerance on; a halt, pipe open */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_STALL, 0);
    ev.Param1 = 1;
    deliver_ev(&ev);
    CHECK(CycleMarks == 1 && CycleReason == XHCI_TOL_CYCLE_HALT_NO_TD,
          "a halt code above 4 GB: a halt with no TD, marked");
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_EP_NOT_ENABLED, 0);
    ev.Param1 = 1;
    deliver_ev(&ev);
    CHECK(CycleMarks == 1 && CycleReason == XHCI_TOL_CYCLE_REFUSED_CODE,
          "a refused code above 4 GB: marked as refused");
    /* an Event Data event's second dword is not a pointer */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_SUCCESS, 0);
    ev.Param1 = 1;
    ev.Control |= XHCI_TRB_ED;
    deliver_ev(&ev);
    CHECK(Core.Hc.Tol.Stats.QueueForeign == 0, "Event Data: not refused as foreign");
}

static void case_event_slot_fatal(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    ULONG rc;

    Case = "event: slot-fatal code";
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    rc = deliver(p, t, XHCI_CC_INCOMPATIBLE_DEVICE, 8);
    CHECK(rc == 0, "slot-fatal is not a controller reset");
    CHECK(Core.SlotFatalEvents == 1 && Dev[0].SlotFatal == 1,
          "the slot's device marked");
    CHECK(note_value("slot.fatal", 0) ==
              ((SLOT_A << 8) | XHCI_CC_INCOMPATIBLE_DEVICE),
          "noted");
    CHECK(Wakes >= 1, "the thread woken");
    CHECK(RetiredCount == 1, "the TD still retired as the engine reads the code");
    CHECK(Dev[1].SlotFatal == 0, "no other device");

    /* on a slot with no device it is counted only */
    reset_fake();
    {
        XHCI_TRB ev;

        event_make(&ev, 0x0F001000UL, XHCI_CC_INCOMPATIBLE_DEVICE, 0, 7, 2);
        rc = deliver_ev(&ev);
    }
    CHECK(Core.SlotFatalEvents == 1 && Wakes == 0, "no device: counted, no wake");

    /* an ordinary error is not a slot-fatal one */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_STALL, 8);
    CHECK(Core.SlotFatalEvents == 0 && Dev[0].SlotFatal == 0,
          "a stall marks no slot");
}

static void case_event_stopped(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    ULONG rc;
    ULONG c;
    static const ULONG codes[] = { XHCI_CC_STOPPED,
        XHCI_CC_STOPPED_LENGTH_INVALID, XHCI_CC_STOPPED_SHORT_PACKET };

    Case = "event: Stopped";
    for (c = 0; c < 3; c++) {
        reset_fake();
        p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
        t = td_on(p, 0, 8, 1);
        rc = deliver(p, t, codes[c], 3);
        CHECK(rc == 0, "no reset");
        CHECK(RetiredCount == 0 && p->Queue->Count == 1,
              "a Stop Endpoint's event completes nothing");
        CHECK(Core.Hc.Tol.Stats.Codes[codes[c]] == 1, "but is counted");
        CHECK(p->Queue->StoppedRefused == 0,
              "and never reaches the engine's event path");
        CHECK(p->Halted == 0, "not a halt");
        CHECK(notes_of("xfer.error") == 0, "no error note");
    }
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_STOPPED_SHORT_PACKET, 3);
    CHECK(t->BytesTransferred == 3 &&
              (t->Flags & XHCI_XFER_FLAG_LENGTH_FIXED) == 0,
          "Stopped - Short Packet: its EDTLA latched, the length still free");
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_STOPPED, 3);
    CHECK(t->BytesTransferred == 5 &&
              (t->Flags & XHCI_XFER_FLAG_LENGTH_FIXED) == 0,
          "Stopped: the TRB's length less its residual latched");
}

/* ---- The isochronous pipe ------------------------------------------ */

static PHCD_PIPE iso_pipe(void)
{
    PHCD_PIPE p;

    p = mkpipe(0, 4, XHCI_PIPE_XFER_ISOCH, 0);
    p->Iso = &IsoStub;
    p->IsoFlowFresh = 0;
    return p;
}

static void case_iso_underrun(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG rc;

    Case = "iso: ring underrun and overrun";
    reset_fake();
    p = iso_pipe();
    event_make(&ev, 0, XHCI_CC_RING_UNDERRUN, 0, SLOT_A, 4);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "no reset");
    CHECK(Core.Hc.IsoRingUnderruns == 1 && Core.Hc.IsoRingOverruns == 0,
          "underrun counted");
    CHECK(DryCalls == 1 && DryTiming == &p->IsoTiming && DryAt == 0x1000UL,
          "the stream's dry stamped with the time");
    CHECK(p->Queue->Count == 0, "nothing queued");
    CHECK(Core.Hc.IsoEventsUnattributed == 1,
          "an empty queue and nothing settled: unattributed");
    CHECK(Bells == 0, "no doorbell for an empty ring");
    CHECK(Core.Hc.Tol.Stats.Codes[XHCI_CC_RING_UNDERRUN] == 1, "code counted");

    reset_fake();
    p = iso_pipe();
    event_make(&ev, 0, XHCI_CC_RING_OVERRUN, 0, SLOT_A, 4);
    deliver_ev(&ev);
    CHECK(Core.Hc.IsoRingOverruns == 1 && Core.Hc.IsoRingUnderruns == 0,
          "overrun counted on its own");
    CHECK(DryCalls == 1, "stamped too");

    /* TDs queued, the pipe running: the doorbell puts the endpoint back */
    reset_fake();
    p = iso_pipe();
    t = td_on(p, 0, 8, 1);
    (void)t;
    event_make(&ev, 0, XHCI_CC_RING_UNDERRUN, 0, SLOT_A, 4);
    deliver_ev(&ev);
    CHECK(Bells == 1 && BellSlot == SLOT_A && BellValue == 4,
          "the doorbell rung for the slot and endpoint");
    CHECK(Core.Hc.IsoDoorbellsSuppressed == 0 &&
              Core.Hc.IsoEventsUnattributed == 0,
          "nothing withheld, nothing unattributed");
    CHECK(p->Queue->Count == 1, "the queue untouched");

    /* withheld in each state the thread or the teardown owns */
    {
        ULONG which;

        for (which = 0; which < 6; which++) {
            reset_fake();
            p = iso_pipe();
            td_on(p, 0, 8, 1);
            switch (which) {
            case 0: p->Paused = 1; break;
            case 1: p->Closed = 1; break;
            case 2: p->DrainPending = 1; break;
            case 3: p->CancelPending = 1; break;
            case 4: Dev[0].Gone = 1; break;
            default: Dev[0].FailedAlone = 1; break;
            }
            event_make(&ev, 0, XHCI_CC_RING_OVERRUN, 0, SLOT_A, 4);
            deliver_ev(&ev);
            CHECK(Bells == 0, "no doorbell");
            CHECK(Core.Hc.IsoDoorbellsSuppressed == 1,
                  "counted as suppressed");
        }
        for (which = 0; which < 3; which++) {
            reset_fake();
            p = iso_pipe();
            td_on(p, 0, 8, 1);
            switch (which) {
            case 0: Dev[0].AbortVerdict = 1; break;
            case 1: Dev[0].CmdLeft = 1; break;
            default: Dev[0].AdmitRefused = 1; break;
            }
            event_make(&ev, 0, XHCI_CC_RING_UNDERRUN, 0, SLOT_A, 4);
            deliver_ev(&ev);
            CHECK(Bells == 0 && Core.Hc.IsoDoorbellsSuppressed == 1,
                  "a frozen device: the doorbell withheld");
        }
    }
}

static void case_iso_error(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG rc;

    Case = "iso: an event the engine does not answer";
    reset_fake();
    p = iso_pipe();
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_SUCCESS, 0);
    rc = deliver_ev(&ev);
    /* a Normal TD on an isochronous pipe is no isochronous request: the
     * isochronous engine retires nothing for it */
    CHECK(rc == 0, "no reset");
    CHECK(RetiredCount == 0 && p->Queue->Count == 1, "nothing retired");
    CHECK(Core.Counters.TransfersCompleted == 0, "nothing completed");
    CHECK(Core.Hc.Tol.Stats.Codes[XHCI_CC_SUCCESS] == 1, "the code counted");
}

static void case_iso_drain_verdict(void)
{
    USBPORT_ISO_TRANSFER blocks[2];
    XHCI_ISO_REQUEST req;
    XHCI_ISO_LAYOUT layout;
    XHCI_TRB scratch[2];
    XHCI_TRANSFER t[2];
    XHCI_TRB ev;
    PHCD_PIPE p;
    ULONG i;
    ULONG loss;

    Case = "iso: drain verdict";
    for (loss = 0; loss < 2; loss++) {
        reset_fake();
        p = iso_pipe();
        CHECK(XhciRingInit(p->Ring, PMem[0].Mem, RING_PA, 32,
                           XHCI_RING_KIND_ISOCH) == XHCI_RING_OK,
              "isoch ring initialized");
        memset(blocks, 0, sizeof(blocks));
        memset(&req, 0, sizeof(req));
        req.DirectionIn = 1;
        req.MaxPacketSize = 1024;
        req.MaxEsitPayload = 1024;
        req.TdSizeForm = XHCI_TD_SIZE_FORM_PACKETS;
        for (i = 0; i < 2; i++) {
            req.Iso = &blocks[i];
            blocks[i].Signature = USBPORT_ISO_SIGNATURE;
            blocks[i].NumberOfPackets = 1;
            blocks[i].Packet[0].Length = 1024;
            blocks[i].Packet[0].FragmentCount = 1;
            blocks[i].Packet[0].Fragment0Length = 1024;
            blocks[i].Packet[0].Fragment0AddressLo = 0x600000UL + i * 4096UL;
            CHECK(XhciXferSubmitIso(p->Queue, p->Ring, &req, 1, &t[i],
                                   NULL, scratch, 2, &layout) == XHCI_XFER_OK,
                  "request published");
        }
        ev_at(&ev, p, &t[0], XHCI_CC_RING_OVERRUN, 0);
        CHECK(deliver_ev(&ev) == 0 && p->Queue->Count == 2 &&
              t[0].IsoPacketsAnswered == 0 && Bells == 1,
              "a dry pointer leaves both packets to the endpoint");
        ev_at(&ev, p, &t[0], XHCI_CC_STOPPED_SHORT_PACKET, 100);
        CHECK(deliver_ev(&ev) == 0 && t[0].BytesTransferred == 0 &&
              t[0].IsoPacketsAnswered == 0 && RetiredCount == 0,
              "stop does not measure partial iso bytes");
        Core.Hc.IsoDrainPending = 1;
        ev_at(&ev, p, &t[0], XHCI_CC_SHORT_PACKET, 100);
        CHECK(deliver_ev(&ev) == 0, "short event received");
        CHECK(RetiredCount == 0 && Core.Hc.IsoDrainHead == &t[0],
              "result stays away from the staging and callback path");
        CHECK(blocks[0].Packet[0].LengthTransferred == 924,
              "first measurement is provisional");

        Core.Hc.IsoLossLatched = loss;
        LockDepth = 1;
        XhciSlotIsoDrainVerdict(&Core.Hc);
        LockDepth = 0;
        CHECK(Core.Hc.IsoDrainHead == NULL, "verdict consumes provisional list");
        if (loss) {
            CHECK(RetiredCount == 0 && Core.Hc.IsoLostHead == &t[0],
                  "untrusted result remains owned until recovery");
            CHECK(p->Queue->Head == &t[1], "outstanding DMA remains queued");
            for (i = 0; i < 2; i++) {
                CHECK(blocks[i].Packet[0].LengthTransferred == 0 &&
                      blocks[i].Packet[0].Status == XHCI_USBD_STATUS_INTERNAL_HC_ERROR,
                      "loss invalidates both provisional and outstanding bytes");
            }
        } else {
            CHECK(RetiredCount == 1 && Retired[0] == &t[0] &&
                  blocks[0].Packet[0].LengthTransferred == 924,
                  "clean verdict hands the measured result onward once");
            CHECK((t[1].Flags & XHCI_XFER_FLAG_ISO_LOST) == 0,
                  "clean drain leaves outstanding work alone");
        }
    }
}

/* ---- Streams -------------------------------------------------------- */

#define STREAM_RING_PA(n) (RING_PA + 0x20000UL + (n) * 0x1000UL)

/* An endpoint at SLOT_A DCI 2 with `count` streams (rings and pipes 1..count). */
static PHCD_PIPE stream_endpoint(ULONG count)
{
    PHCD_PIPE ep, sp;
    ULONG i;

    ep = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    ep->Streams = &StreamsStore;
    StreamsStore.Count = count;
    StreamsStore.Live = 1;
    for (i = 1; i <= count; i++) {
        sp = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, i);
        Dev[0].Pipes[2] = ep;
        sp->StreamId = i;
        sp->Parent = ep;
        XhciRingInit(sp->Ring, PMem[i].Mem, STREAM_RING_PA(i), 32,
                     XHCI_RING_KIND_ENDPOINT);
        StreamsStore.Ring[i] = sp->Ring;
        StreamsStore.Pipe[i] = sp;
    }
    return ep;
}

static void case_stream_trace_and_match(void)
{
    PHCD_PIPE ep, s1, s2;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG rc;
    PULONG e;

    Case = "streams: the trace and the stream's own TD";
    reset_fake();
    ep = stream_endpoint(2);
    s1 = StreamsStore.Pipe[1];
    s2 = StreamsStore.Pipe[2];
    t = td_on(s2, 2, 8, 1);
    event_make(&ev, XhciRingTrbPA(s2->Ring, t->FirstIndex), XHCI_CC_SUCCESS, 0,
               SLOT_A, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "no reset");
    CHECK(RetiredCount == 1 && Retired[0] == t,
          "the stream's TD retired through its own pipe");
    CHECK(s2->Queue->Count == 0, "its queue emptied");
    CHECK(Core.TraceHead == 1, "the event traced");
    e = Core.Trace[0];
    CHECK(e[0] == 0x1000UL, "the entry's time");
    CHECK(e[1] == ((XHCI_TRACE_K_EVENT << 24) | (SLOT_A << 16) | (2UL << 8) | 2UL),
          "kind, slot, endpoint and the stream the ring held");
    CHECK(e[2] == ev.Param0, "the TRB pointer");
    CHECK(e[3] == ((XHCI_CC_SUCCESS << 24) | (ev.Status & 0x00FFFFFFUL)),
          "the code and the residual");
    (void)s1;
    (void)ep;

    /* the other stream's ring */
    reset_fake();
    ep = stream_endpoint(2);
    s1 = StreamsStore.Pipe[1];
    t = td_on(s1, 1, 8, 1);
    event_make(&ev, XhciRingTrbPA(s1->Ring, t->FirstIndex), XHCI_CC_SUCCESS, 0,
               SLOT_A, 2);
    deliver_ev(&ev);
    CHECK((Core.Trace[0][1] & 0xFFUL) == 1, "stream 1 traced as 1");
    CHECK(RetiredCount == 1, "retired");

    /* a pointer held by no ring: stream 0 in the trace, a success matches
     * nothing so it is unclaimed */
    reset_fake();
    ep = stream_endpoint(2);
    event_make(&ev, 0x0E000000UL, XHCI_CC_SUCCESS, 0, SLOT_A, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 0, "no reset");
    CHECK((Core.Trace[0][1] & 0xFFUL) == 0 && Core.TraceHead == 1,
          "no ring holds it: stream 0");
    CHECK(Core.Counters.TransferEventsUnclaimed == 1, "unclaimed");

    /* an Event Data event or a high half names no ring to resolve */
    reset_fake();
    ep = stream_endpoint(2);
    s2 = StreamsStore.Pipe[2];
    t = td_on(s2, 2, 8, 1);
    event_make(&ev, XhciRingTrbPA(s2->Ring, t->FirstIndex), XHCI_CC_SUCCESS, 0,
               SLOT_A, 2);
    ev.Control |= XHCI_TRB_ED;
    deliver_ev(&ev);
    CHECK((Core.Trace[0][1] & 0xFFUL) == 0, "Event Data: traced as stream 0");
    CHECK(RetiredCount == 0, "and resolves no TD");
    CHECK(s2->Queue->EventDataEvents == 0,
          "no stream's queue is handed an Event Data event");
    reset_fake();
    ep = stream_endpoint(2);
    s2 = StreamsStore.Pipe[2];
    t = td_on(s2, 2, 8, 1);
    event_make(&ev, XhciRingTrbPA(s2->Ring, t->FirstIndex), XHCI_CC_SUCCESS, 0,
               SLOT_A, 2);
    ev.Param1 = 1;
    deliver_ev(&ev);
    CHECK((Core.Trace[0][1] & 0xFFUL) == 0, "a high half: traced as stream 0");
    CHECK(RetiredCount == 0, "refused");

    /* an endpoint without streams is not traced */
    reset_fake();
    ep = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(ep, 0, 8, 1);
    deliver(ep, t, XHCI_CC_SUCCESS, 0);
    CHECK(Core.TraceHead == 0, "no streams, no trace");

    /* the trace records the code of a failed event too */
    reset_fake();
    ep = stream_endpoint(2);
    s2 = StreamsStore.Pipe[2];
    t = td_on(s2, 2, 8, 1);
    event_make(&ev, XhciRingTrbPA(s2->Ring, t->FirstIndex), XHCI_CC_STALL, 5,
               SLOT_A, 2);
    deliver_ev(&ev);
    CHECK(Core.Trace[0][3] == ((XHCI_CC_STALL << 24) | 5UL), "code << 24 | residual");
    CHECK(s2->Halted == 1 && s2->StreamFault == 1 && ep->Halted == 0,
          "the stream's pipe halts with its fault, not the endpoint's");
}

static void case_stream_halt_drain(void)
{
    PHCD_PIPE ep;
    XHCI_TRB ev;
    ULONG rc;
    ULONG c;
    static const ULONG halts[] = { XHCI_CC_STALL, XHCI_CC_USB_TRANSACTION_ERROR,
        XHCI_CC_BABBLE, XHCI_CC_SPLIT_TRANSACTION, XHCI_CC_INVALID_STREAM_ID,
        XHCI_CC_INVALID_STREAM_TYPE };

    Case = "streams: a halt no stream claims";
    for (c = 0; c < sizeof(halts) / sizeof(halts[0]); c++) {
        reset_fake();
        ep = stream_endpoint(2);
        event_make(&ev, 0x0E000000UL, halts[c], 0, SLOT_A, 2);
        rc = deliver_ev(&ev);
        CHECK(rc == 0, "no reset");
        CHECK(ep->Halted == 1 && ep->DrainPending == 1 && Core.CancelWork == 1,
              "the endpoint halted with its drain owed");
        CHECK(Wakes == 1, "the thread woken");
        CHECK(notes_of("tol.stream.halt") == 1 &&
                  note_value("tol.stream.halt", 0) ==
                      ((SLOT_A << 16) | (2UL << 8) | halts[c]),
              "noted with slot, endpoint, code");
        CHECK(notes_of("at") == 2, "and when, besides the error's own");
        CHECK(CycleMarks == 0, "no device cycle");
        CHECK(Core.Counters.TransferEventsUnclaimed == 0,
              "claimed as the endpoint's");
    }
    /* a non-halt code is not drained */
    reset_fake();
    ep = stream_endpoint(2);
    event_make(&ev, 0x0E000000UL, XHCI_CC_TRB_ERROR, 0, SLOT_A, 2);
    deliver_ev(&ev);
    CHECK(ep->Halted == 0 && ep->DrainPending == 0 && Wakes == 0,
          "a code that is no halt: left");
    CHECK(Core.Counters.TransferEventsUnclaimed == 1, "unclaimed");
    /* with a high half, the same drain: the pointer is never resolved */
    reset_fake();
    ep = stream_endpoint(2);
    event_make(&ev, 0x0E000000UL, XHCI_CC_STALL, 0, SLOT_A, 2);
    ev.Param1 = 1;
    rc = deliver_ev(&ev);
    CHECK(rc == 0 && ep->Halted == 1 && ep->DrainPending == 1,
          "a halt above 4 GB on streams: the endpoint's drain");
    CHECK(Core.Hc.Tol.Stats.QueueForeign == 1, "counted foreign");
    /* an Event Data halt is never drained */
    reset_fake();
    ep = stream_endpoint(2);
    event_make(&ev, 0x0E000000UL, XHCI_CC_STALL, 0, SLOT_A, 2);
    ev.Control |= XHCI_TRB_ED;
    deliver_ev(&ev);
    CHECK(ep->Halted == 0 && ep->DrainPending == 0, "Event Data: not drained");
    /* a fatal code with a high half escalates before it is drained */
    reset_fake();
    ep = stream_endpoint(2);
    event_make(&ev, 0x0E000000UL, XHCI_CC_UNDEFINED_ERROR, 0, SLOT_A, 2);
    ev.Param1 = 1;
    rc = deliver_ev(&ev);
    CHECK(rc == 1 && ep->DrainPending == 0, "a fatal code asks the reset");
    /* a halt on a stream ring, inside none of its TDs: the endpoint's */
    reset_fake();
    ep = stream_endpoint(2);
    event_make(&ev, XhciRingTrbPA(StreamsStore.Pipe[1]->Ring, 20),
               XHCI_CC_STALL, 0, SLOT_A, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 0 && ep->Halted == 1 && ep->DrainPending == 1,
          "inside none of the stream's TDs: the endpoint recovered");
    CHECK(StreamsStore.Pipe[1]->Halted == 0, "the stream's pipe left");
    CHECK(CycleMarks == 0, "not a device cycle");
}

static void case_invalid_stream_halt(void)
{
    static const struct {
        const char *Name;
        ULONG Code;
        ULONG OnRing;
    } cases[] = {
        { "streams: code 10 off TD", XHCI_CC_INVALID_STREAM_TYPE, 1 },
        { "streams: code 34 off TD", XHCI_CC_INVALID_STREAM_ID, 1 },
        { "streams: code 10 pointer zero", XHCI_CC_INVALID_STREAM_TYPE, 0 }
    };
    XHCI_XFER_CODE info;
    PHCD_PIPE ep;
    PHCD_PIPE stream;
    PXHCI_TRANSFER td;
    XHCI_TRB ev;
    ULONG i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        Case = cases[i].Name;
        reset_fake();
        Core.Hc.Tol.Stats.Tolerance = 1;
        ep = stream_endpoint(2);
        stream = StreamsStore.Pipe[1];
        td = td_on(stream, 1, 8, 1);
        CHECK(td != NULL, "stream TD queued");
        event_make(&ev, cases[i].OnRing ? XhciRingTrbPA(stream->Ring, 20) : 0,
                   cases[i].Code, 0, SLOT_A, 2);
        if (cases[i].OnRing) {
            CHECK(XhciXferCodeInfo(cases[i].Code, &info) == XHCI_XFER_OK &&
                      info.Class == XHCI_XFER_CC_ERROR &&
                      info.UsbdStatus == XHCI_USBD_STATUS_INTERNAL_HC_ERROR &&
                      info.ResidualIsBytes && !info.Fatal && !info.SlotFatal,
                  "decoded as a nonfatal host controller error with byte residual");
        }
        CHECK(deliver_ev(&ev) == 0, "no controller reset");
        CHECK(stream->Queue->BadCodes == 0 &&
                  stream->Queue->UnmatchedEvents == cases[i].OnRing,
              "no refusal and an unmatched event only for the ring pointer");
        CHECK(ep->Halted && ep->DrainPending && Core.CancelWork && Wakes == 1,
              "endpoint drain scheduled");
        CHECK(stream->Queue->Head == td && RetiredCount == 0 && !stream->Halted,
              "stream TD held for the endpoint drain");
        CHECK(CycleMarks == 0, "no device cycle");
    }
}

static void case_trace_entries(void)
{
    ULONG i;

    Case = "trace: entries, wrap and capture";
    reset_fake();
    Units = 0x5555;
    HcdTraceLocked(&Core, 0x1FUL, 0x1234UL, 0x321UL, 0x1A5UL, 11, 22);
    CHECK(Core.TraceHead == 1, "head moved");
    CHECK(Core.Trace[0][0] == 0x5555UL, "time");
    CHECK(Core.Trace[0][1] == ((0x1FUL << 24) | (0x34UL << 16) | (0x21UL << 8) | 0xA5UL),
          "kind, slot, endpoint and stream each one byte");
    CHECK(Core.Trace[0][2] == 11 && Core.Trace[0][3] == 22, "the two values");
    CHECK(Acquires == 0, "the Locked form takes no lock");
    HcdTrace(&Core, 7, 1, 2, 3, 4, 5);
    CHECK(Acquires == 1 && Releases == 1 && LockFaults == 0,
          "the other form holds the lock once");
    CHECK(Core.TraceHead == 2 && Core.Trace[1][2] == 4 && Core.Trace[1][3] == 5,
          "and writes the next entry");

    /* the ring wraps at its entry count */
    reset_fake();
    for (i = 0; i < XHCI_SNAPSHOT_TRACE_ENTRIES + 3; i++)
        HcdTraceLocked(&Core, 1, 1, 1, 0, i, 0);
    CHECK(Core.TraceHead == XHCI_SNAPSHOT_TRACE_ENTRIES + 3, "head keeps counting");
    CHECK(Core.Trace[0][2] == XHCI_SNAPSHOT_TRACE_ENTRIES &&
              Core.Trace[2][2] == XHCI_SNAPSHOT_TRACE_ENTRIES + 2 &&
              Core.Trace[3][2] == 3,
          "the oldest overwritten, in place, at head % entries");
    CHECK(Core.Trace[XHCI_SNAPSHOT_TRACE_ENTRIES - 1][2] ==
              XHCI_SNAPSHOT_TRACE_ENTRIES - 1,
          "the last slot's entry intact");
    HcdTraceCapture(&Core, 1);
    CHECK(Core.TraceCap[XHCI_SNAPSHOT_TRACE_ENTRIES - 1][2] ==
              XHCI_SNAPSHOT_TRACE_ENTRIES - 1 &&
              Core.TraceCap[0][2] == XHCI_SNAPSHOT_TRACE_ENTRIES,
          "a capture copies the whole ring, the last entry included");

    /* a capture copies the ring whole and numbers it; the live ring goes on */
    reset_fake();
    Units = 77;
    for (i = 0; i < 5; i++)
        HcdTraceLocked(&Core, 1, 1, 1, 0, 100 + i, i);
    HcdTraceCapture(&Core, 9);
    CHECK(Core.TraceCapSeq == 1 && Core.TraceCapWhy == 9, "numbered, with why");
    CHECK(Core.TraceCapAt == 77 && Core.TraceCapHead == 5, "when and where");
    CHECK(Core.TraceCap[0][2] == 100 && Core.TraceCap[4][2] == 104 &&
              Core.TraceCap[4][3] == 4 && Core.TraceCap[5][2] == 0,
          "copied entry for entry");
    CHECK(Core.TraceHead == 5 && Core.Trace[4][2] == 104, "the live ring untouched");
    CHECK(Acquires == 1 && Releases == 1 && LockFaults == 0, "one hold");
    CHECK(notes_of("trace.capture") == 1 &&
              note_value("trace.capture", 0) == ((1UL << 8) | 9UL) &&
              Notes[0].Locked == 0,
          "noted after the hold, seq << 8 | why");
    HcdTraceLocked(&Core, 1, 1, 1, 0, 999, 0);
    CHECK(Core.TraceCap[5][2] == 0, "a later entry is not in the capture");
    Units = 88;
    HcdTraceCapture(&Core, 4);
    CHECK(Core.TraceCapSeq == 2 && Core.TraceCapHead == 6 &&
              Core.TraceCap[5][2] == 999 && Core.TraceCapAt == 88,
          "the second capture numbered 2 with the later entry");
    CHECK(note_value("trace.capture", 1) == ((2UL << 8) | 4UL), "noted again");
}

/* ---- The soft retry ------------------------------------------------- */

static void case_retry(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    ULONG token, gen, i, rc;

    Case = "soft retry";
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    p->Queue->RetryScope = 1;
    t = td_on(p, 0, 8, 1);
    for (i = 0; i < XHCI_TOL_SOFT_RETRIES; i++) {
        Wakes = 0;
        rc = deliver(p, t, XHCI_CC_USB_TRANSACTION_ERROR, 8);
        CHECK(rc == 0, "no reset");
        CHECK(RetiredCount == 0 && p->Queue->Count == 1,
              "a Transaction Error diverted: nothing retired");
        CHECK(Core.Hc.Tol.Stats.RetryDiverts == i + 1, "the divert counted");
        CHECK(Core.RetryWork == 1 && Wakes == 1, "the thread owed a wake");
        CHECK(p->Halted == 0, "the pipe not halted");
        CHECK(XhciXferRetryPending(p->Queue, &token, &gen) == 1 &&
                  token == t->Token,
              "the queue wants the retry for this TD");
        Core.RetryWork = 0;
    }
    /* the replay by the wrong token does nothing */
    CHECK(HcdDevRetryReplay(&Core, p, t->Token + 1) == 0,
          "a token that is not the head's: nothing applied");
    CHECK(Core.Hc.Tol.Stats.RetryReplayed == 0 && RetiredCount == 0,
          "nothing counted or retired");
    /* the replay completes the TD as the error would have */
    NoteCount = 0;
    LockDepth = 1;
    rc = HcdDevRetryReplay(&Core, p, t->Token);
    LockDepth = 0;
    CHECK(rc == 1, "an outcome applied");
    CHECK(Core.Hc.Tol.Stats.RetryReplayed == 1, "counted replayed");
    CHECK(RetiredCount == 1 && Retired[0] == t, "the TD retired");
    CHECK(t->UsbdStatus == XHCI_USBD_STATUS_DEV_NOT_RESPONDING,
          "as today's Transaction Error would have");
    CHECK(p->Halted == 1, "the pipe left Halted");
    CHECK(Core.Hc.Tol.Stats.QueueHalts == 1, "a halt counted");
    CHECK(Core.Counters.TransfersCompleted == 1, "completed once");
    CHECK(RefillFlushes == 1, "refills flushed");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 0, "no progress");
    /* the same replay again finds nothing */
    CHECK(HcdDevRetryReplay(&Core, p, t->Token) == 0, "nothing left to replay");

    /* the fourth error is today's path */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    p->Queue->RetryScope = 1;
    t = td_on(p, 0, 8, 1);
    for (i = 0; i < XHCI_TOL_SOFT_RETRIES; i++)
        deliver(p, t, XHCI_CC_USB_TRANSACTION_ERROR, 8);
    Wakes = 0;
    Core.RetryWork = 0;
    deliver(p, t, XHCI_CC_USB_TRANSACTION_ERROR, 8);
    CHECK(RetiredCount == 1, "the fourth error retires");
    CHECK(Core.Hc.Tol.Stats.RetryExhausted == 1, "counted exhausted");
    CHECK(Core.Hc.Tol.Stats.RetryDiverts == XHCI_TOL_SOFT_RETRIES,
          "no fourth divert");
    CHECK(Core.RetryWork == 0, "no retry work");
    CHECK(p->Halted == 1, "halted");

    /* a diverted TD that later completes with success is recovered */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    p->Queue->RetryScope = 1;
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_USB_TRANSACTION_ERROR, 8);
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(RetiredCount == 1, "completed");
    CHECK(Core.Hc.Tol.Stats.RetryRecovered == 1, "counted recovered");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 1, "progress");
    CHECK(Core.Hc.Tol.Stats.RetryExhausted == 0, "not exhausted");

    /* a queue outside the scope is not diverted */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_USB_TRANSACTION_ERROR, 8);
    CHECK(RetiredCount == 1 && Core.Hc.Tol.Stats.RetryDiverts == 0,
          "out of scope: the ordinary path");
    CHECK(Core.Hc.Tol.Stats.RetryExhausted == 0, "not exhausted either");
}

/* ---- The settles ---------------------------------------------------- */

static void case_drain_settle(void)
{
    PHCD_PIPE p, ep, s1;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG rc;

    Case = "drain settle";
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 160, 3);
    CHECK(t != NULL && t->TrbCount == 3, "a three-TRB TD");
    rc = deliver(p, t, XHCI_CC_SHORT_PACKET, 32);
    CHECK(rc == 0, "no reset");
    CHECK(RetiredCount == 0 && p->Queue->Count == 1,
          "a short packet before the last TRB defers the TD");
    CHECK(XhciXferDeferralsArmed(p->Queue) == 1, "one held");
    LockDepth = 1;
    XhciSlotDrainSettled(&Core.Hc);
    LockDepth = 0;
    CHECK(RetiredCount == 1 && Retired[0] == t,
          "the drain's end settles the held tail's TD");
    CHECK(p->Queue->Count == 0, "queue emptied");
    CHECK(Core.Counters.TransfersCompleted == 1, "completed");
    CHECK(Core.Ports[LOCATION - 1].TolCompletions == 1, "progress");
    CHECK(RefillFlushes == 1, "refills flushed");
    CHECK(t->BytesTransferred == 21,
          "its short length latched: the first TRB's 53 less 32 left");

    /* every slot with a device, every endpoint, every stream */
    reset_fake();
    ep = stream_endpoint(2);
    s1 = StreamsStore.Pipe[2];
    t = td_on(s1, 2, 160, 3);
    ev_at(&ev, s1, t, XHCI_CC_SHORT_PACKET, 32);
    rc = deliver_ev(&ev);
    CHECK(RetiredCount == 0 && XhciXferDeferralsArmed(s1->Queue) == 1,
          "a stream's TD held");
    LockDepth = 1;
    XhciSlotDrainSettled(&Core.Hc);
    LockDepth = 0;
    CHECK(RetiredCount == 1 && Retired[0] == t, "the stream's held TD settled");
    (void)ep;

    /* a device on the last slot is reached; a pipe on its last endpoint */
    reset_fake();
    Core.SlotDevice[XHCI_MAX_SLOTS] = &Dev[2];
    Dev[2].SlotId = XHCI_MAX_SLOTS;
    Dev[2].Location = 3;
    p = mkpipe(2, 31, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 160, 3);
    deliver(p, t, XHCI_CC_SHORT_PACKET, 32);
    LockDepth = 1;
    XhciSlotDrainSettled(&Core.Hc);
    LockDepth = 0;
    CHECK(RetiredCount == 1, "slot 32, endpoint 31 settled");

    /* nothing held: nothing settled */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    td_on(p, 0, 8, 1);
    LockDepth = 1;
    XhciSlotDrainSettled(&Core.Hc);
    LockDepth = 0;
    CHECK(RetiredCount == 0 && p->Queue->Count == 1, "no deferral: untouched");
}

static void case_stop_settle(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER a, b;
    ULONG deq, rc;

    Case = "stop settle";
    /* A (three TRBs, short on the first) then B; the controller stopped in B */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    a = td_on(p, 0, 160, 3);
    b = td_on(p, 0, 8, 1);
    deliver(p, a, XHCI_CC_SHORT_PACKET, 32);
    CHECK(XhciXferDeferralsArmed(p->Queue) == 1, "A held");
    deq = XhciRingTrbPA(p->Ring, b->FirstIndex) | p->Ring->Cycle;
    LockDepth = 1;
    rc = HcdDevStopSettle(&Core, p, deq, 0);
    LockDepth = 0;
    CHECK(rc == XHCI_XFER_STOP_IN_TD, "the stop is in B");
    CHECK(RetiredCount == 1 && Retired[0] == a, "A, passed and held, settled");
    CHECK(p->Queue->Head == b && p->Queue->Count == 1,
          "the head is then the stopped TD");
    CHECK(Core.Counters.TransfersCompleted == 1, "completed");
    CHECK(p->DrainPending == 0 && Core.CancelWork == 0, "no drain owed");

    /* stopped at the enqueue position, past A */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    a = td_on(p, 0, 160, 3);
    deliver(p, a, XHCI_CC_SHORT_PACKET, 32);
    deq = XhciRingTrbPA(p->Ring, p->Ring->Enqueue) | p->Ring->Cycle;
    LockDepth = 1;
    rc = HcdDevStopSettle(&Core, p, deq, 0);
    LockDepth = 0;
    CHECK(rc == XHCI_XFER_STOP_BETWEEN, "between: no TD entered");
    CHECK(RetiredCount == 1 && Retired[0] == a, "A settled");

    /* the stop is in A itself: nothing is passed */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    a = td_on(p, 0, 160, 3);
    b = td_on(p, 0, 8, 1);
    deliver(p, a, XHCI_CC_SHORT_PACKET, 32);
    deq = XhciRingTrbPA(p->Ring, a->FirstIndex) | p->Ring->Cycle;
    LockDepth = 1;
    rc = HcdDevStopSettle(&Core, p, deq, 0);
    LockDepth = 0;
    CHECK(rc == XHCI_XFER_STOP_IN_TD, "in A");
    CHECK(RetiredCount == 0 && p->Queue->Count == 2, "nothing settled");

    /* a reading not to act on: a high half, off the ring, a wrong cycle */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    a = td_on(p, 0, 160, 3);
    b = td_on(p, 0, 8, 1);
    deliver(p, a, XHCI_CC_SHORT_PACKET, 32);
    deq = XhciRingTrbPA(p->Ring, b->FirstIndex) | p->Ring->Cycle;
    LockDepth = 1;
    rc = HcdDevStopSettle(&Core, p, deq, 1);
    CHECK(rc == XHCI_XFER_STOP_UNREAD, "a high dword: unread");
    rc = HcdDevStopSettle(&Core, p, 0x0E000000UL | 1UL, 0);
    CHECK(rc == XHCI_XFER_STOP_UNREAD, "off the ring: unread");
    rc = HcdDevStopSettle(&Core, p, deq ^ 1UL, 0);
    LockDepth = 0;
    CHECK(rc == XHCI_XFER_STOP_UNREAD, "a cycle that was not written there: unread");
    CHECK(RetiredCount == 0 && p->Queue->Count == 2,
          "an unread reading settles nothing");
    CHECK(Core.Hc.Tol.Stats.RetryReplayed == 0, "and counts nothing");
}

/* ---- The save gate -------------------------------------------------- */

static void case_save_gate(void)
{
    PHCD_PIPE p, ep;
    ULONG busy, i;

    Case = "save gate";
    reset_fake();
    Core.SavePublished = 1;
    busy = XhciSlotSaveBusy(&Core.Hc);
    CHECK(busy == 0, "nothing between submission and completion: idle");
    CHECK(Core.SavePublished == 0, "idle: the guard armed afresh");
    CHECK(Acquires == 1 && Releases == 1 && LockFaults == 0,
          "one hold of the lock");

    /* a TD on a queue */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    td_on(p, 0, 8, 1);
    Core.SavePublished = 1;
    busy = XhciSlotSaveBusy(&Core.Hc);
    CHECK(busy == 1, "a TD queued: busy");
    CHECK(Core.SavePublished == 1, "busy: the guard not armed");
    CHECK(Acquires == 1 && Releases == 1 && LockFaults == 0, "lock released");

    /* EP0's queue is a pipe too */
    reset_fake();
    ctl_td(&Dev[0].Ep0Xfer, 0);
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 1, "a TD on EP0: busy");

    /* requests that wait for a record */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    Waiting = 1;
    WaitingFor = p;
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 1, "a request waiting for a record: busy");
    CHECK(WaitingAsks >= 1, "the host asked");

    /* a record held */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    InsertTailList(&p->Held, &p->Xfers[0].Link);
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 1, "a record held: busy");

    /* each state of a record but FREE */
    for (i = HCD_XFER_MAPPING; i <= HCD_XFER_HELD; i++) {
        reset_fake();
        p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
        p->Xfers[HCD_PIPE_XFERS - 1].State = i;
        CHECK(XhciSlotSaveBusy(&Core.Hc) == 1,
              "a record in a state but FREE, the last of the pipe's: busy");
    }
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    p->Xfers[0].State = HCD_XFER_FREE;
    p->XferCount = 2;
    p->Xfers[2].State = HCD_XFER_ON_RING;
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 0,
          "a record past the pipe's own count is not read");

    /* the second device and a stream's pipe */
    reset_fake();
    p = mkpipe(1, 3, XHCI_PIPE_XFER_BULK, 0);
    td_on(p, 0, 8, 1);
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 1, "the second slot's device is read");
    reset_fake();
    ep = stream_endpoint(2);
    StreamsStore.Pipe[2]->Xfers[0].State = HCD_XFER_ON_RING;
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 1, "a stream's record in flight: busy");
    reset_fake();
    ep = stream_endpoint(2);
    td_on(StreamsStore.Pipe[1], 1, 8, 1);
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 1, "a TD on a stream: busy");
    reset_fake();
    ep = stream_endpoint(2);
    StreamsStore.Pipe[2] = NULL;
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 0,
          "a stream with no pipe is passed over");
    (void)ep;
    reset_fake();
    ep = stream_endpoint(2);
    Core.SavePublished = 1;
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 0 && Core.SavePublished == 0,
          "idle streams: idle, guard armed");

    /* a device on slot 1 and on the last endpoint is read */
    reset_fake();
    Core.SlotDevice[1] = &Dev[2];
    Dev[2].SlotId = 1;
    p = mkpipe(2, 31, XHCI_PIPE_XFER_BULK, 0);
    td_on(p, 0, 8, 1);
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 1, "slot 1, endpoint 31");
}

static void case_save_commit(void)
{
    ULONG v;

    Case = "save commit and spoil";
    reset_fake();
    Core.SavePublished = 0;
    v = XhciSlotSaveCommit(&Core.Hc);
    CHECK(v == 1, "nothing published since the gate: the image is valid");
    CHECK(Core.Hc.SavedStateValid == 1, "recorded valid");
    CHECK(Acquires == 1 && Releases == 1 && LockFaults == 0, "one hold");
    reset_fake();
    Core.SavePublished = 1;
    Core.Hc.SavedStateValid = 1;
    v = XhciSlotSaveCommit(&Core.Hc);
    CHECK(v == 0, "a publication since: invalid");
    CHECK(Core.Hc.SavedStateValid == 0, "recorded invalid");

    reset_fake();
    Core.SavePublished = 1;
    v = XhciSlotSaveSpoiled(&Core.Hc);
    CHECK(v == 1, "spoiled by a publication since the save");
    CHECK(Core.SavePublished == 1, "the reading leaves the guard as it was");
    CHECK(Acquires == 1 && Releases == 1 && LockFaults == 0, "one hold");
    Core.SavePublished = 0;
    v = XhciSlotSaveSpoiled(&Core.Hc);
    CHECK(v == 0, "not spoiled");
    CHECK(Core.SavePublished == 0, "the reading changes nothing");
}

/* ---- Invalidation and the root ports -------------------------------- */

static void case_invalidate(void)
{
    Case = "invalidate all";
    reset_fake();
    Core.ResumeInvalidating = 1;
    Core.ResumeKeepReady = 1;
    Core.Hc.Retry.ReleaseProved = 1;
    XhciSlotInvalidateAll(&Core.Hc, 0);
    CHECK(Core.SlotsInvalidated == 1, "every slot gone");
    CHECK(Core.ResumeSlotsInvalidated == 1,
          "a resume's invalidation may keep devices once it succeeds");
    CHECK(Core.ResumeKeepReady == 0, "a keep still owed dropped");
    CHECK(Core.SlotsUnproven == 1, "the controller not shown halted: unproven");
    CHECK(Core.Hc.Retry.ReleaseProved == 0, "proved afresh");
    CHECK(Wakes == 1, "the thread woken");

    reset_fake();
    Core.ResumeInvalidating = 0;
    Core.ResumeSlotsInvalidated = 1;
    XhciSlotInvalidateAll(&Core.Hc, 1);
    CHECK(Core.SlotsUnproven == 0, "the controller known halted: proven");
    CHECK(Core.ResumeSlotsInvalidated == 0, "any other invalidation drops a keep");
    reset_fake();
    Core.SlotsUnproven = 1;
    XhciSlotInvalidateAll(&Core.Hc, 1);
    CHECK(Core.SlotsUnproven == 1,
          "a stopped controller does not itself prove the earlier unproven");
}

static void case_root_ports(void)
{
    ULONG i, r;

    Case = "root hub";
    reset_fake();
    r = XhciRootHubInit(&Core.Hc, 0);
    CHECK(r == XHCI_RH_OK, "answers OK");
    for (i = 0; i < HCD_PORT_WORDS; i++)
        CHECK(Core.PortChange[i] == 0xFFFFFFFFUL, "every port looked at");

    reset_fake();
    XhciRootHubPortEvent(&Core.Hc, 1);
    CHECK(Core.PortChange[0] == 1UL && Core.PortEvents == 1, "port 1: bit 0");
    XhciRootHubPortEvent(&Core.Hc, 32);
    CHECK(Core.PortChange[0] == 0x80000001UL, "port 32: bit 31 of word 0");
    XhciRootHubPortEvent(&Core.Hc, 33);
    CHECK(Core.PortChange[1] == 1UL, "port 33: bit 0 of word 1");
    XhciRootHubPortEvent(&Core.Hc, XHCI_MAX_ROOT_PORTS);
    CHECK(Core.PortChange[(XHCI_MAX_ROOT_PORTS - 1) / 32] ==
              (1UL << ((XHCI_MAX_ROOT_PORTS - 1) % 32)),
          "the last root port");
    CHECK(Core.PortEvents == 4, "counted");
    XhciRootHubPortEvent(&Core.Hc, 0);
    XhciRootHubPortEvent(&Core.Hc, XHCI_MAX_ROOT_PORTS + 1);
    CHECK(Core.PortEvents == 6, "an event out of range is still counted");
    CHECK(Core.PortChange[(XHCI_MAX_ROOT_PORTS - 1) / 32] ==
              (1UL << ((XHCI_MAX_ROOT_PORTS - 1) % 32)),
          "the port past the last marks nothing");
    CHECK(Core.PortChange[0] == 0x80000001UL && Core.PortChange[1] == 1UL,
          "but marks no port");
    {
        ULONG sum = 0;

        for (i = 0; i < HCD_PORT_WORDS; i++)
            sum += Core.PortChange[i] != 0;
        CHECK(sum == 3, "no other word touched");
    }
}

static void case_notification_off(void)
{
    XHCI_TRB ev;

    Case = "device notification (no selective suspend)";
    reset_fake();
    event_make(&ev, 0x00000011UL, XHCI_CC_SUCCESS, 0, SLOT_A, 0);
    XhciDeviceNotificationEvent(&Core.Hc, &ev);
    CHECK(Wakes == 0 && CycleMarks == 0 && NoteCount == 0 && EventSets == 0,
          "built without XHCI_SUSP the hook does nothing");
}

static void case_more_matched(void)
{
    PHCD_PIPE p;
    PXHCI_TRANSFER t;
    XHCI_TRB ev;
    ULONG rc;

    Case = "event: fatal codes on an open pipe, device places";
    /* a fatal code on a TD of an ordinary pipe names the device */
    reset_fake();
    VidPid = 0x0BADF00DUL;
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    rc = deliver(p, t, XHCI_CC_UNDEFINED_ERROR, 0);
    CHECK(rc == 1, "a fatal code on a matched pipe TD asks the reset");
    CHECK(RetiredCount == 0, "nothing retired");
    CHECK(Core.Hc.Why.Staged == XHCI_WHY_XFER_FATAL &&
              Core.Hc.Why.StagedSlot == SLOT_A &&
              Core.Hc.Why.StagedVidPid == 0x0BADF00DUL,
          "naming the device whose TD matched");
    /* inside no TD it names none */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    event_make(&ev, XhciRingTrbPA(p->Ring, 20), XHCI_CC_UNDEFINED_ERROR, 0,
               SLOT_A, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 1, "a fatal code inside no TD still asks the reset");
    CHECK(Core.Hc.Why.Staged == XHCI_WHY_XFER_FATAL &&
              Core.Hc.Why.StagedSlot == 0 && Core.Hc.Why.StagedVidPid == 0,
          "and names no device");
    /* a bulk pipe is no isochronous one: an underrun is a refused code */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    event_make(&ev, 0, XHCI_CC_RING_UNDERRUN, 0, SLOT_A, 2);
    deliver_ev(&ev);
    CHECK(DryCalls == 0 && Core.Hc.IsoRingUnderruns == 0,
          "no dry stamp on a pipe that is not isochronous");
    /* an isochronous pipe's event above 4 GB is never a refused code */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    p = iso_pipe();
    t = td_on(p, 0, 8, 1);
    ev_at(&ev, p, t, XHCI_CC_EP_NOT_ENABLED, 0);
    ev.Param1 = 1;
    deliver_ev(&ev);
    CHECK(CycleMarks == 0, "isochronous above 4 GB: no mark");
    /* the device on slot 1 and on the last slot take their marks */
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    Core.SlotDevice[1] = &Dev[2];
    Dev[2].SlotId = 1;
    event_make(&ev, 0x0F001000UL, XHCI_CC_EP_NOT_ENABLED, 0, 1, 9);
    deliver_ev(&ev);
    CHECK(CycleMarks == 1 && CycleDev == &Dev[2], "slot 1's device marked");
    reset_fake();
    Core.Hc.Tol.Stats.Tolerance = 1;
    Core.SlotDevice[XHCI_MAX_SLOTS] = &Dev[2];
    Dev[2].SlotId = XHCI_MAX_SLOTS;
    event_make(&ev, 0x0F001000UL, XHCI_CC_EP_NOT_ENABLED, 0, XHCI_MAX_SLOTS, 9);
    deliver_ev(&ev);
    CHECK(CycleMarks == 1 && CycleDev == &Dev[2], "the last slot's device marked");
    /* an event on slot 1's pipe is found */
    reset_fake();
    Core.SlotDevice[1] = &Dev[2];
    Dev[2].SlotId = 1;
    Dev[2].Location = 3;
    p = mkpipe(2, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_SUCCESS, 0);
    CHECK(RetiredCount == 1, "slot 1's pipe found by its event");
    /* the matched stalls and retries name the sum of the queue's errors */
    reset_fake();
    p = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    p->Queue->RetryScope = 1;
    t = td_on(p, 0, 8, 1);
    deliver(p, t, XHCI_CC_USB_TRANSACTION_ERROR, 8);
    LockDepth = 1;
    HcdDevRetryReplay(&Core, p, t->Token);
    LockDepth = 0;
    CHECK(Core.Hc.Tol.Stats.QueueErrors == p->Queue->Errors &&
              p->Queue->Errors != 0,
          "the replay sums the queue's errors it moved");
}

static void case_more_streams(void)
{
    PHCD_PIPE ep, s1;
    PXHCI_TRANSFER t, a, b;
    XHCI_TRB ev;
    ULONG rc;

    Case = "streams: noted unmatched, two held TDs, the first slot";
    reset_fake();
    ep = stream_endpoint(2);
    s1 = StreamsStore.Pipe[2];
    td_on(s1, 2, 8, 1);
    event_make(&ev, XhciRingTrbPA(s1->Ring, 20), XHCI_CC_SUCCESS, 0, SLOT_A, 2);
    rc = deliver_ev(&ev);
    CHECK(rc == 0 && notes_of("xfer.unmatched") == 1 &&
              note_value("xfer.unmatched", 0) ==
                  ((SLOT_A << 16) | (2UL << 8) | 2UL),
          "an unmatched event on a stream is noted with its stream");
    (void)ep;

    /* two held TDs on one pipe both settle in one pass */
    reset_fake();
    ep = mkpipe(0, 2, XHCI_PIPE_XFER_BULK, 0);
    a = td_on(ep, 0, 160, 3);
    b = td_on(ep, 0, 160, 3);
    deliver(ep, a, XHCI_CC_SHORT_PACKET, 32);
    deliver(ep, b, XHCI_CC_SHORT_PACKET, 32);
    CHECK(XhciXferDeferralsArmed(ep->Queue) == 2, "two held");
    LockDepth = 1;
    XhciSlotDrainSettled(&Core.Hc);
    LockDepth = 0;
    CHECK(RetiredCount == 2, "both settled in the one pass");

    /* the first slot, the first stream */
    reset_fake();
    Core.SlotDevice[1] = &Dev[2];
    Dev[2].SlotId = 1;
    Dev[2].Location = 3;
    ep = mkpipe(2, 2, XHCI_PIPE_XFER_BULK, 0);
    t = td_on(ep, 0, 160, 3);
    deliver(ep, t, XHCI_CC_SHORT_PACKET, 32);
    LockDepth = 1;
    XhciSlotDrainSettled(&Core.Hc);
    LockDepth = 0;
    CHECK(RetiredCount == 1, "slot 1 settled");
    reset_fake();
    ep = stream_endpoint(2);
    s1 = StreamsStore.Pipe[1];
    t = td_on(s1, 1, 160, 3);
    ev_at(&ev, s1, t, XHCI_CC_SHORT_PACKET, 32);
    deliver_ev(&ev);
    LockDepth = 1;
    XhciSlotDrainSettled(&Core.Hc);
    LockDepth = 0;
    CHECK(RetiredCount == 1, "stream 1 settled");

    /* the last slot's device is read by the save gate */
    reset_fake();
    Core.SlotDevice[XHCI_MAX_SLOTS] = &Dev[2];
    Dev[2].SlotId = XHCI_MAX_SLOTS;
    ep = mkpipe(2, 3, XHCI_PIPE_XFER_BULK, 0);
    td_on(ep, 0, 8, 1);
    CHECK(XhciSlotSaveBusy(&Core.Hc) == 1, "slot 32 is read by the save gate");
}

/* One case: its name first when the program is run with an argument, so
 * that a crash names the case that made it. */
#define RUN(f) do { if (verbose) { puts(#f); fflush(stdout); } f(); } while (0)

int main(int argc, char **argv)
{
    int verbose = (argc > 1);

    (void)argv;

    RUN(case_slot_init);
    RUN(case_command_event);
    RUN(case_command_abort);
    RUN(case_command_lost);
    RUN(case_slot_fatal_command);
    RUN(case_deferred_work);
    RUN(case_event_bulk_success);
    RUN(case_event_bulk_short);
    RUN(case_event_bulk_stall);
    RUN(case_event_notes_by_code);
    RUN(case_event_ep0);
    RUN(case_event_hub_bot);
    RUN(case_event_no_pipe);
    RUN(case_event_no_pipe_cycle);
    RUN(case_event_unmatched);
    RUN(case_event_refused_code);
    RUN(case_event_high_pointer);
    RUN(case_event_slot_fatal);
    RUN(case_event_stopped);
    RUN(case_iso_underrun);
    RUN(case_iso_error);
    RUN(case_iso_drain_verdict);
    RUN(case_stream_trace_and_match);
    RUN(case_stream_halt_drain);
    RUN(case_invalid_stream_halt);
    RUN(case_trace_entries);
    RUN(case_retry);
    RUN(case_drain_settle);
    RUN(case_stop_settle);
    RUN(case_save_gate);
    RUN(case_save_commit);
    RUN(case_invalidate);
    RUN(case_root_ports);
    RUN(case_more_matched);
    RUN(case_more_streams);
    RUN(case_notification_off);
    reset_counts();
    CHECK(TotalFaults == 0, "no call reached the layer's host with another handle or lock state");
    printf("test_xhci_devev: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
