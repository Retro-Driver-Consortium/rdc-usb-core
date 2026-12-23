/*
 * test_x98_cfgdeq.c - host regression test of three fixes xHCI98 made to a
 * stream endpoint's Set TR Dequeue and Stop Endpoint after field reports, as
 * they stand in the xHCI core's configuration (src/xhci/xhci_cfgctl.c,
 * hcdCfgSetDequeueOne, hcdCfgStopBounded and hcdCfgFault), driven through the
 * code itself with the controller's answers scripted:
 *
 * - xHCI98's issue 24 (an FL1100 card under a UAS disk): a stream's Set TR
 *   Dequeue refused with Context State Error because the endpoint had started
 *   running again is retried, the endpoint stopped once more first, at most
 *   twice; still refused, the device is marked, so that its failure cycles
 *   the device alone (cases deq_retry and deq_refused);
 * - the same issue: a second fault for the same refused dequeue finds the
 *   cycle owed and requests neither a second cycle nor a controller reset,
 *   where an unmarked device's fault requests the reset (case fault_mark);
 * - xHCI98's issue 26 (a SMART read of a UAS flash drive on an Intel 7 Series
 *   controller): a stream's Set TR Dequeue is never sent to an endpoint read
 *   Running, which is stopped again first, bounded; an endpoint that will not
 *   stay stopped sends no Set TR Dequeue and marks the device (cases
 *   deq_running and deq_running_giveup).
 *
 * xhci_cfgctl.c is built in this unit (X98_CFGCTL_C_PATH, so that an altered
 * copy can be built in its place) with the bounded stop's rule (xhci_tol.c),
 * the pipe rules (xhci_pipe.c) and the switch's ownership steps (xhci_own.c);
 * the controller's commands, the endpoint's context and the calls these paths
 * make are faked here, and every other call the unit makes is a counting stub
 * in tests/host/x98_cfgdeq_rest.c, which the last case checks was never made.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef X98_CFGCTL_C_PATH
#define X98_CFGCTL_C_PATH "../../src/xhci/xhci_cfgctl.c"
#endif
#include X98_CFGCTL_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";
extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake controller --------------------------------------------- */

static XHCI_CORE Core;
static HCD_USB_DEVICE Dev;
static HCD_PIPE Ep;             /* the bulk endpoint with streams          */
static XHCI_RING Ring;
static XHCI_TRANSFER_QUEUE Queue;
static HCD_XFER Requests[3];
static ULONG Doorbells, CycleLocation, CycleSerial, RefuseRung, Refusals;
static ULONG OverrideState, PathPresent, ResetReason, HardwareRestarting;
#if defined(XHCI_FLAVOUR_QEMU)
static ULONG AlternatingReads;
#endif
static HCD_PIPE Stream;         /* its stream 1                            */
static int HostToken;

#define DCI         4UL
#define COMMON_DEVICE 0x100UL
static ULONG Common[256];

/* The scripted commands: for the n-th command its completion code and the
 * endpoint state the context reads after it (0xFF: unchanged). */
#define MAXCMD (XHCI_TOL_STOP_RESTART_WAITS + 8)
static ULONG ScriptCode[MAXCMD];
static ULONG ScriptState[MAXCMD];
static ULONG Scripted;
static ULONG Cmds;
static ULONG CmdType[MAXCMD];
static ULONG CmdStream[MAXCMD];
static ULONG CmdParam[MAXCMD];
static ULONG CmdOverrun;
static ULONG RingDuringStop;

/* What the paths asked of the rest of the driver. */
static ULONG Resets, Cycles, FailAlones, Sleeps, LockDepth, LockFaults;
#define MAXNOTE 32
static const char *Notes[MAXNOTE];
static ULONG NoteCount;

static void set_state(ULONG state)
{
    Common[(COMMON_DEVICE + 32UL * DCI) / 4UL] = state;
}

static ULONG ep_state(void)
{
    return Common[(COMMON_DEVICE + 32UL * DCI) / 4UL] & 7UL;
}

static void script(ULONG n, ULONG code, ULONG stateAfter)
{
    ScriptCode[n] = code;
    ScriptState[n] = stateAfter;
    if (n + 1 > Scripted)
        Scripted = n + 1;
}

/* Single-threaded fixture, no lock held. */
static void reset_fake(ULONG state)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Dev, 0, sizeof(Dev));
    memset(&Ep, 0, sizeof(Ep));
    memset(&Stream, 0, sizeof(Stream));
    memset(Common, 0, sizeof(Common));
    memset(CmdType, 0, sizeof(CmdType));
    memset(CmdStream, 0, sizeof(CmdStream));
    memset(&Ring, 0, sizeof(Ring));
    memset(&Queue, 0, sizeof(Queue));
    memset(Requests, 0, sizeof(Requests));
    InitializeListHead(&Ep.Held);
    Ep.Ring = &Ring;
    Ep.Queue = &Queue;
    Ep.Device = &Dev;
    Doorbells = CycleLocation = CycleSerial = RefuseRung = Refusals = 0;
    OverrideState = 0xFFUL;
#if defined(XHCI_FLAVOUR_QEMU)
    AlternatingReads = 0;
#endif
    PathPresent = 1;
    ResetReason = HardwareRestarting = 0;
    Core.Host = (struct _HCD_CONTROLLER *)&HostToken;
    Dev.SlotId = 1;
    Dev.Location = 1;
    Dev.Presented = 1;
    Dev.PdoGroup = 1;
    Core.Ports[0].Device = &Dev;
    Ep.Dci = DCI;
    Stream.Dci = DCI;
    Stream.StreamId = 1;
    Stream.Parent = &Ep;
    Dev.Pipes[DCI] = &Ep;
    set_state(state);
    Scripted = Cmds = CmdOverrun = RingDuringStop = 0;
    Resets = Cycles = FailAlones = Sleeps = LockDepth = LockFaults = 0;
    NoteCount = 0;
}

static ULONG noted(const char *label)
{
    ULONG i;
    ULONG n;

    n = 0;
    for (i = 0; i < NoteCount && i < MAXNOTE; i++)
        if (strcmp(Notes[i], label) == 0)
            n++;
    return n;
}

/* ---- The calls the paths make, faked --------------------------------- */

/* Work, controller lock not held. Models a matched completion. */
ULONG HcdThreadCommand(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control)
{
    ULONG code;

    (void)hc;
    *control = 0;
    if (Cmds >= Scripted || Cmds >= MAXCMD) {
        CmdOverrun++;
        Cmds++;
        return 0;
    }
    CmdType[Cmds] = XHCI_TRB_GET_TYPE(trb->Control);
    CmdStream[Cmds] = trb->Status >> 16;
    CmdParam[Cmds] = trb->Param0;
    code = ScriptCode[Cmds];
    if (RefuseRung && CmdType[Cmds] == XHCI_TRB_TYPE_SET_TR_DEQUEUE &&
        HardwareRestarting) {
        code = XHCI_CC_CONTEXT_STATE_ERROR;
        Refusals++;
    }
    if (CmdType[Cmds] == XHCI_TRB_TYPE_STOP_EP && code == XHCI_CC_SUCCESS) {
        /* A write while this command was pending survives its completion.
         * Here the hardware settled at Stopped despite the write. */
        if (RingDuringStop) {
            hc->Hc.EndpointDoorbells[Dev.SlotId] |= 1UL << DCI;
            RingDuringStop = 0;
        } else {
            hc->Hc.EndpointDoorbells[Dev.SlotId] &= ~(1UL << DCI);
        }
        HardwareRestarting = 0;
    }
    if (ScriptState[Cmds] != 0xFFUL)
        set_state(ScriptState[Cmds]);
    Cmds++;
    return code;
}

/* Work, controller lock not held. The raw commands use the same ring. */
ULONG HcdThreadCommandRaw(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control)
{
    CHECK(!LockDepth, "raw command keeps the controller lock released");
    return HcdThreadCommand(hc, trb, control);
}

/* Controller lock held. The fixture needs one placement on the stream. */
ULONG XhciRingResyncOwed(const XHCI_RING *ring, ULONG contextDw0,
                        PULONG pa, PULONG dcs)
{
    CHECK(LockDepth == 1 && ring == &Ring && contextDw0 == 0,
          "resync reads the held stream under the lock");
    *pa = 0x8000UL;
    *dcs = 1;
    return 1;
}

ULONG XhciTrbStopEndpoint(XHCI_TRB *trb, ULONG slotId, ULONG dci,
                          ULONG suspend)
{
    (void)suspend;
    memset(trb, 0, sizeof(*trb));
    trb->Control = ((ULONG)XHCI_TRB_TYPE_STOP_EP << XHCI_TRB_TYPE_SHIFT) |
                   (dci << 16) | (slotId << 24);
    return XHCI_RING_OK;
}

ULONG XhciTrbSetTrDequeue(XHCI_TRB *trb, ULONG slotId, ULONG dci,
                          ULONG dequeuePA, ULONG dcs)
{
    memset(trb, 0, sizeof(*trb));
    trb->Param0 = dequeuePA | dcs;
    trb->Control = ((ULONG)XHCI_TRB_TYPE_SET_TR_DEQUEUE << XHCI_TRB_TYPE_SHIFT) |
                   (dci << 16) | (slotId << 24);
    return XHCI_RING_OK;
}

ULONG XhciStreamSetDequeueTrb(XHCI_TRB *trb, ULONG slotId, ULONG dci,
                              ULONG streamId, ULONG dequeuePA, ULONG dcs,
                              ULONG sct)
{
    (void)sct;
    memset(trb, 0, sizeof(*trb));
    trb->Param0 = dequeuePA | dcs;
    trb->Status = streamId << 16;
    trb->Control = ((ULONG)XHCI_TRB_TYPE_SET_TR_DEQUEUE << XHCI_TRB_TYPE_SHIFT) |
                   (dci << 16) | (slotId << 24);
    return XHCI_STREAM_OK;
}

/* Exactly Stopped after the bounded stop, as xhci_stream.c answers it. */
ULONG XhciStreamAfterRestop(ULONG state)
{
    return state == XHCI_EP_STATE_STOPPED ? 1UL : 0UL;
}

ULONG XhciRingDequeuePA(const XHCI_RING *ring)
{
    return 0x1000UL + (ring != NULL ? ring->Dequeue * 16UL : 0UL);
}

ULONG XhciRingDequeueCycle(const XHCI_RING *ring)
{
    (void)ring;
    return 1;
}

ULONG XhciEndpointContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                                ULONG dci, ULONG *offset)
{
    (void)layout;
    (void)slotId;
    *offset = COMMON_DEVICE + 32UL * dci;
    return XHCI_LAYOUT_OK;
}

ULONG XhciInputControlContextOffset(const XHCI_HC_LAYOUT *layout, ULONG *offset)
{
    (void)layout;
    *offset = 0;
    return XHCI_LAYOUT_OK;
}

volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    (void)ext;
    return Common + (offset / 4UL) % 256UL;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    if (LockDepth++ != 0)
        LockFaults++;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    if (LockDepth-- != 1)
        LockFaults++;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)value;
    if (NoteCount < MAXNOTE)
        Notes[NoteCount] = label;
    NoteCount++;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    XhciLogNote(ext, label, value);
}

/* Work, controller lock not held. The fixture clock is frozen. */
RDCU_U32 RdcuSvcClockMs(void)
{
    return 0;
}

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
    Sleeps++;
    return 0;
}

VOID HcdTrace(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
              ULONG stream, ULONG a, ULONG b)
{
    (void)hc; (void)kind; (void)slot; (void)dci; (void)stream; (void)a; (void)b;
}

VOID HcdTraceLocked(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
                    ULONG stream, ULONG a, ULONG b)
{
    (void)hc; (void)kind; (void)slot; (void)dci; (void)stream; (void)a; (void)b;
}

VOID HcdTraceCapture(PXHCI_CORE hc, ULONG why)
{
    (void)hc;
    (void)why;
}

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext; (void)slot; (void)port; (void)extra;
    ResetReason = reason;
    Resets++;
}

ULONG HcdTolLocCharge(PXHCI_CORE hc, PHCD_PORT p, ULONG kind)
{
    (void)hc;
    (void)p;
    (void)kind;
    return 1;
}

/* Work, controller lock not held. */
VOID HcdEnumCycle(PXHCI_CORE hc, ULONG port, ULONG serial)
{
    (void)hc;
    CycleLocation = port;
    CycleSerial = serial;
    if (serial != 0) {
        Cycles++;
    }
}

ULONG HcdEnumFailAlone(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG kind,
                       ULONG what)
{
    (void)hc; (void)dev; (void)kind; (void)what;
    FailAlones++;
    return 1;
}

ULONG HcdHubPathPresent(PXHCI_CORE hc, PHCD_PORT q)
{
    (void)hc;
    (void)q;
    return PathPresent;
}

/* Single-threaded fixture, no lock held. */
static void seed_requests(void)
{
    ULONG i;

    Queue.Head = &Requests[0].Xfer;
    for (i = 0; i < 3; i++) {
        Requests[i].Xfer.TransferParameters = &Requests[i];
        Requests[i].Xfer.FirstIndex = i;
        if (i + 1 < 3) {
            Requests[i].Xfer.Next = &Requests[i + 1].Xfer;
        }
    }
}

/* Controller lock held in the cancel's publication. The context lags. */
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    CHECK(LockDepth == 1 && slot == Dev.SlotId && value == DCI,
          "the survivor's endpoint is rung under the lock");
    ext->EndpointDoorbells[slot] |= 1UL << value;
    HardwareRestarting = 1;
    Doorbells++;
}

/* Controller lock held. This replay only removes a cancelled head. */
ULONG XhciXferCancelPlace(const XHCI_TRANSFER_QUEUE *queue,
                         const XHCI_RING *ring,
                         PXHCI_TRANSFER const *cancelled, ULONG count,
                         ULONG error)
{
    (void)ring;
    (void)error;
    CHECK(count == 1 && cancelled[0] == queue->Head, "one cancelled head");
    return queue->Head->Next->FirstIndex;
}

/* Controller lock held. */
ULONG XhciXferQueueRemove(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER transfer)
{
    CHECK(queue->Head == transfer && queue->Count != 0, "remove the head");
    queue->Head = transfer->Next;
    queue->Count--;
    return 1;
}

/* Controller lock held. */
ULONG XhciRingSetDequeue(PXHCI_RING ring, ULONG pa)
{
    ring->Dequeue = (pa - 0x1000UL) / 16UL;
    return XHCI_RING_OK;
}

/* Controller lock held. */
ULONG XhciRingTrbPA(const XHCI_RING *ring, ULONG index)
{
    (void)ring;
    return 0x1000UL + index * 16;
}

/* Controller lock held. No Stop transfer event in this replay. */
ULONG HcdDevStopSettle(PXHCI_CORE hc, PHCD_PIPE pipe, ULONG lo, ULONG hi)
{
    (void)hc; (void)pipe; (void)lo; (void)hi;
    return 0;
}

/* Work, controller lock not held. */
VOID HcdIoDrainPipe(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    (void)hc; (void)usbd;
    pipe->Queue->Head = NULL;
    pipe->Queue->Count = 0;
}

/* Work, controller lock not held. */
ULONG HcdIoPipeCancelAll(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    (void)hc; (void)usbd;
    return pipe->Queue->Count;
}

/* Controller lock held. No pending refill or host completion to model. */
VOID HcdIoRefillFlush(PXHCI_CORE hc) { (void)hc; }
/* Controller lock held. */
VOID HcdIoRemoved(PXHCI_CORE hc, PXHCI_TRANSFER t) { (void)hc; (void)t; }
/* Controller lock held. */
ULONG HcdIoTruncating(PXHCI_TRANSFER t) { (void)t; return 0; }
/* Controller lock held. */
ULONG XhciSuspLinkActive(PHCD_USB_DEVICE dev) { (void)dev; return 1; }
/* Controller lock held. */
ULONG XhciStreamSurvivorDoorbell(ULONG count, ULONG debt) { return count && !debt; }
/* Controller lock held. */
ULONG XhciStreamDoorbell(ULONG dci, ULONG stream) { return dci | (stream << 16); }
/* Work, controller lock not held. */
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc) { (void)hc; }
/* Work, controller lock not held. */
VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe) { (void)hc; (void)pipe; }
/* Work, controller lock not held. */
VOID HcdIoPipeResume(PXHCI_CORE hc, PHCD_PIPE pipe) { (void)hc; (void)pipe; }
/* Work, controller lock not held. */
VOID HcdIoPipeWaitCancelled(PXHCI_CORE hc, PHCD_PIPE pipe) { (void)hc; (void)pipe; }
/* Work, controller lock not held. */
VOID HcdIoWaitPipe(PXHCI_CORE hc, PHCD_PIPE pipe) { (void)hc; (void)pipe; }

/* Context: any, no lock needed. The fixture exercises a mismatched stream. */
ULONG XhciStreamReadBack(ULONG lo, ULONG hi, ULONG pa, ULONG dcs)
{
    (void)lo; (void)hi; (void)pa; (void)dcs;
    return XHCI_STREAM_RB_DIFFER;
}

/* Context: any, no lock needed. */
ULONG XhciStreamMayResend(ULONG queued, ULONG state)
{
    return !queued && state == XHCI_EP_STATE_STOPPED;
}

#if defined(XHCI_FLAVOUR_QEMU)
/* Work, controller lock not held. */
ULONG XhciTestEpState(PXHCI_CORE hc, ULONG slot, ULONG dci, ULONG state)
{
    (void)hc; (void)slot; (void)dci;
    if (AlternatingReads != 0) {
        /* On the altered copy let the oscillation end so it fails a check. */
        return ++AlternatingReads > 31 ? XHCI_EP_STATE_HALTED
            : (AlternatingReads & 1) ? XHCI_EP_STATE_RUNNING : XHCI_EP_STATE_STOPPED;
    }
    return OverrideState == 0xFFUL ? state : OverrideState;
}

/* Work, controller lock not held. Other injections are inactive. */
ULONG XhciTestSelectConfigure(PXHCI_CORE hc, ULONG rollback, PULONG code)
{ (void)hc; (void)rollback; (void)code; return 0; }
/* Work, controller lock not held. */
ULONG XhciTestSetInterface(PXHCI_CORE hc, ULONG slot, PULONG stalled)
{ (void)hc; (void)slot; (void)stalled; return 0; }
/* Work, controller lock not held. */
VOID XhciTestRepairRace(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe)
{ (void)hc; (void)dev; (void)pipe; }
/* Work, controller lock not held. */
VOID XhciTestRestartRace(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe)
{ (void)hc; (void)dev; (void)pipe; }
/* Work, controller lock not held. */
ULONG XhciTestWithholds(PXHCI_CORE hc, ULONG slot, ULONG dci)
{ (void)hc; (void)slot; (void)dci; return 0; }
/* Work, controller lock not held. */
ULONG XhciTestClearHalt(PXHCI_CORE hc, ULONG slot, ULONG dci, PULONG outcome)
{ (void)hc; (void)slot; (void)dci; (void)outcome; return 0; }
/* Work, controller lock not held. */
ULONG XhciTestRecycleConfigure(PXHCI_CORE hc, ULONG slot, ULONG dci, PULONG code)
{ (void)hc; (void)slot; (void)dci; (void)code; return 0; }
/* Work, controller lock not held. */
VOID XhciTestRendezvous(PXHCI_CORE hc, RDCU_U32 point)
{ (void)hc; (void)point; }
/* Work, controller lock not held. */
VOID XhciTestStaleArm(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe, ULONG first)
{ (void)hc; (void)dev; (void)pipe; (void)first; }
#endif

/* ---- The cases --------------------------------------------------------- */

/* Single-threaded fixture. The placement engine has chosen a pad before
 * the segment Link and the configuration path must send that saved cycle. */
static void case_pad_dequeue(void)
{
    Case = "stream pad dequeue";
    reset_fake(XHCI_EP_STATE_STOPPED);
    Stream.Ring = &Ring;
    Stream.StreamId = 7;
    Ring.Dequeue = 62;
    script(0, XHCI_CC_SUCCESS, 0xFFUL);
    CHECK(hcdCfgSetDequeueCode(&Core, &Dev, &Stream) == XHCI_CC_SUCCESS,
          "Set TR Dequeue at pad succeeds");
    CHECK(CmdParam[0] == (0x1000UL + 62UL * 16UL + 1UL),
          "pad index and DCS transmitted");
    CHECK(CmdStream[0] == 7, "pad stream ID transmitted");
}

/* Issue 24: the endpoint Stopped when the command is built, the controller
 * restarts it meanwhile and refuses the stream's dequeue with Context State
 * Error; the driver reads Running, stops it again, and the dequeue sent again
 * succeeds. Without the retry this call fails, and the failed command reset
 * the controller. */
static void case_deq_retry(void)
{
    ULONG r;

    Case = "deq_retry";
    reset_fake(XHCI_EP_STATE_STOPPED);
    script(0, XHCI_CC_CONTEXT_STATE_ERROR, XHCI_EP_STATE_RUNNING);
    script(1, XHCI_CC_SUCCESS, XHCI_EP_STATE_STOPPED);
    script(2, XHCI_CC_SUCCESS, 0xFFUL);
    r = hcdCfgSetDequeueOne(&Core, &Dev, &Stream);
    CHECK(r == 1, "the dequeue sent again succeeds");
    CHECK(Cmds == 3 && CmdOverrun == 0, "three commands");
    CHECK(CmdType[0] == XHCI_TRB_TYPE_SET_TR_DEQUEUE && CmdStream[0] == 1,
          "first the stream's Set TR Dequeue");
    CHECK(CmdType[1] == XHCI_TRB_TYPE_STOP_EP, "then a Stop Endpoint");
    CHECK(CmdType[2] == XHCI_TRB_TYPE_SET_TR_DEQUEUE && CmdStream[2] == 1,
          "then the Set TR Dequeue again");
    CHECK(noted("cfg.deq.retry") == 1, "cfg.deq.retry noted once");
    CHECK(Core.EndpointDeqRefused == NULL, "the device not marked");
    CHECK(Resets == 0 && Cycles == 0, "no reset, no cycle");
    CHECK(LockDepth == 0 && LockFaults == 0, "the lock balanced");
}

/* Issue 24: refused every time, the endpoint restarted every time: two
 * retries (HCD_CFG_DEQ_RETRIES), then the refusal is the device's, marked so
 * that hcdCfgFault cycles it alone. */
static void case_deq_refused(void)
{
    ULONG r;
    ULONG i;

    Case = "deq_refused";
    reset_fake(XHCI_EP_STATE_STOPPED);
    for (i = 0; i < 6; i += 2) {
        script(i, XHCI_CC_CONTEXT_STATE_ERROR, XHCI_EP_STATE_RUNNING);
        script(i + 1, XHCI_CC_SUCCESS, XHCI_EP_STATE_STOPPED);
    }
    r = hcdCfgSetDequeueOne(&Core, &Dev, &Stream);
    CHECK(r == 0, "the dequeue fails");
    CHECK(Cmds == 5, "three dequeues, two stops between them");
    CHECK(CmdType[4] == XHCI_TRB_TYPE_SET_TR_DEQUEUE, "the last a dequeue");
    CHECK(noted("cfg.deq.retry") == 2, "two retries noted");
    CHECK(noted("cfg.deq.refused") == 1, "cfg.deq.refused noted");
    CHECK(Core.EndpointDeqRefused == &Dev && Core.EndpointDeqCycled == 0,
          "the device marked, its cycle not yet owed");
    CHECK(Resets == 0, "no reset requested by the dequeue itself");
}

/* Issue 24: the failure that follows the marked refusal (hcdCfgFault) cycles
 * the device once; the second fault for the same failure (as hcdCfgReset
 * after hcdCfgQuiesce) requests nothing; an unmarked device's fault requests
 * the controller reset. */
static void case_fault_mark(void)
{
    ULONG r;

    Case = "fault_mark";
    reset_fake(XHCI_EP_STATE_STOPPED);
    Core.EndpointDeqRefused = &Dev;
    Core.EndpointDeqCycled = 0;
    r = hcdCfgFault(&Core, &Dev);
    CHECK(r == 0 && Cycles == 1 && Resets == 0,
          "the first fault cycles the device alone, no reset");
    CHECK(noted("cfg.deq.cycle") == 1, "cfg.deq.cycle noted");
    r = hcdCfgFault(&Core, &Dev);
    CHECK(r == 0 && Cycles == 1 && Resets == 0,
          "the second fault finds the cycle owed: no cycle, no reset");
    CHECK(Core.EndpointDeqRefused == &Dev, "the mark kept until the device goes");

    Case = "fault_unmarked";
    reset_fake(XHCI_EP_STATE_STOPPED);
    r = hcdCfgFault(&Core, &Dev);
    CHECK(r == 1 && Resets == 1 && Cycles == 0,
          "an unmarked device's fault requests the controller reset");
}

/* Issue 26: the endpoint read Running when its stream's dequeue is due: no
 * Set TR Dequeue to a running endpoint; it is stopped first (cfg.deq.running),
 * then the dequeue sent. */
static void case_deq_running(void)
{
    ULONG r;

    Case = "deq_running";
    reset_fake(XHCI_EP_STATE_RUNNING);
    script(0, XHCI_CC_SUCCESS, XHCI_EP_STATE_STOPPED);
    script(1, XHCI_CC_SUCCESS, 0xFFUL);
    r = hcdCfgSetDequeueOne(&Core, &Dev, &Stream);
    CHECK(r == 1, "the dequeue succeeds");
    CHECK(Cmds == 2 && CmdType[0] == XHCI_TRB_TYPE_STOP_EP &&
              CmdType[1] == XHCI_TRB_TYPE_SET_TR_DEQUEUE,
          "Stop Endpoint before the Set TR Dequeue");
    CHECK(noted("cfg.deq.running") == 1, "cfg.deq.running noted");
    CHECK(Core.EndpointDeqRefused == NULL && Resets == 0, "nothing marked");
}

/* Issue 26: the endpoint keeps running whatever the Stops answer: the stop is
 * given up after its restops (XHCI_TOL_STOP_RESTOPS), no Set TR Dequeue is
 * sent at all, and the device is marked so that it alone is cycled. As xHCI98
 * 3.4.1.0 had it the dequeue went to the running endpoint. */
static void case_deq_running_giveup(void)
{
    ULONG r;
    ULONG i;
    ULONG deqs;

    Case = "deq_running_giveup";
    reset_fake(XHCI_EP_STATE_RUNNING);
    for (i = 0; i < 8; i++)
        script(i, XHCI_CC_SUCCESS, XHCI_EP_STATE_RUNNING);
    r = hcdCfgSetDequeueOne(&Core, &Dev, &Stream);
    deqs = 0;
    for (i = 0; i < Cmds && i < MAXCMD; i++)
        if (CmdType[i] == XHCI_TRB_TYPE_SET_TR_DEQUEUE)
            deqs++;
    CHECK(r == 0, "the dequeue fails");
    CHECK(deqs == 0, "no Set TR Dequeue sent to a running endpoint");
    CHECK(Cmds == 1 + XHCI_TOL_STOP_RESTOPS, "the stop bounded");
    CHECK(noted("cfg.stop.giveup") == 1, "cfg.stop.giveup noted");
    CHECK(Core.EndpointDeqRefused == &Dev, "the device marked");
    CHECK(Resets == 0, "no controller reset");
    CHECK(ep_state() == XHCI_EP_STATE_RUNNING, "the endpoint as left");
}

/* Single-threaded fixture, no lock held. */
static void reset_iso(void)
{
    reset_fake(XHCI_EP_STATE_STOPPED);
    Ep.EndpointAddress = 2;
    Ep.Ep.EpType = XHCI_PIPE_EPT_ISOCH_OUT;
}

/* Single-threaded fixture, no lock held. */
static void case_iso_retry(void)
{
    ULONG mode;
    ULONG i;
    static HCD_HUB hub;

    Case = "iso retry from Stopped";
    reset_iso();
    script(0, XHCI_CC_CONTEXT_STATE_ERROR, 0xFFUL);
    script(1, XHCI_CC_SUCCESS, 0xFFUL);
    script(2, XHCI_CC_SUCCESS, 0xFFUL);
    CHECK(hcdCfgSetDequeueOne(&Core, &Dev, &Ep) == 1, "retry succeeds");
    CHECK(Cmds == 3 && CmdType[1] == XHCI_TRB_TYPE_STOP_EP &&
          CmdType[2] == XHCI_TRB_TYPE_SET_TR_DEQUEUE && CmdStream[2] == 0,
          "Stop before retrying the non-stream dequeue");
    CHECK(Resets == 0 && Cycles == 0, "no recovery needed");

    for (mode = 0; mode < 6; mode++) {
        Case = "iso terminal refusal and Stop settlement";
        reset_iso();
        if (mode == 2) {
            Dev.Hub = &hub;
        } else if (mode == 3) {
            Dev.Presented = 0;
            Dev.PdoGroup = 0;
        }
        for (i = 0; i <= 2 * HCD_CFG_DEQ_RETRIES; i += 2) {
            script(i, XHCI_CC_CONTEXT_STATE_ERROR,
                   mode == 4 ? XHCI_EP_STATE_HALTED : XHCI_EP_STATE_STOPPED);
            script(i + 1, XHCI_CC_SUCCESS, 0xFFUL);
        }
        if (mode == 1) {
            Case = "iso retry with stale evidence at the Stop bound";
            Core.Hc.EndpointDoorbells[Dev.SlotId] = 1UL << DCI;
            for (i = 1; i <= 1 + XHCI_TOL_STOP_RESTART_WAITS; i++) {
                script(i, XHCI_CC_CONTEXT_STATE_ERROR, 0xFFUL);
            }
            script(i, XHCI_CC_SUCCESS, 0xFFUL);
            CHECK(hcdCfgSetDequeueOne(&Core, &Dev, &Ep) == 1,
                  "settles at rest and moves the dequeue");
            CHECK(Cmds == i + 1 && CmdType[i] == XHCI_TRB_TYPE_SET_TR_DEQUEUE &&
                  Sleeps == XHCI_TOL_STOP_RESTART_WAITS, "bounded restops");
            CHECK(!Core.Hc.EndpointDoorbells[Dev.SlotId] &&
                  !Core.EndpointDeqRefused && !Cycles && !Resets,
                  "stale evidence cleared without recovery");
            continue;
        }
        if (mode == 5) {
            script(1, XHCI_CC_COMMAND_ABORTED, 0xFFUL);
        }
        CHECK(hcdCfgSetDequeueOne(&Core, &Dev, &Ep) == 0, "dequeue fails");
        CHECK(Cmds == (mode == 4 ? 1UL : mode == 5 ? 2UL :
                       1 + 2 * HCD_CFG_DEQ_RETRIES),
              "command count follows settlement and retry bound");
        if (mode == 5) {
            CHECK(Resets == 1 && Core.EndpointDeqRefused == NULL,
                  "aborted Stop keeps the reset without a dequeue mark");
        } else {
            CHECK(Core.EndpointDeqRefused == &Dev, "only this device marked");
            (void)hcdCfgFault(&Core, &Dev);
            if (mode == 2) {
                CHECK(Cycles == 0 && Resets == 1, "hub resets");
            } else if (mode == 3) {
                CHECK(FailAlones == 1 && Cycles == 0 && Resets == 0,
                      "unpresented non-hub device fails its step alone");
            } else {
                (void)hcdCfgFault(&Core, &Dev);
                CHECK(Cycles == 1 && CycleLocation == Dev.Location &&
                      CycleSerial == Dev.PdoGroup && Resets == 0,
                      "only the marked device cycles, once, without reset");
            }
        }
    }

    Case = "frozen iso dequeue";
    reset_iso();
    Dev.FailedAlone = 1;
    /* The command gate returns a refusal without issuing a Stop. */
    script(0, XHCI_CC_CONTEXT_STATE_ERROR, 0xFFUL);
    CHECK(hcdCfgSetDequeueOne(&Core, &Dev, &Ep) == 0 && Cmds == 1,
          "frozen device issues no Stop");
    CHECK(Core.EndpointDeqRefused == NULL, "no new mark on a frozen device");
    (void)hcdCfgFault(&Core, &Dev);
    CHECK(FailAlones == 1 && Resets == 0, "the frozen settlement is retained");
}

/* Single-threaded fixture, no lock held. */
static void case_stop_pending_doorbell(void)
{
    ULONG i;
    HCD_CFG_STOP stop;

    Case = "doorbell during Stop, endpoint truly Stopped";
    reset_iso();
    set_state(XHCI_EP_STATE_RUNNING);
    RingDuringStop = 1;
    script(0, XHCI_CC_SUCCESS, XHCI_EP_STATE_STOPPED);
    /* Use a single successful Stop with the genuinely Stopped context;
     * subsequent refusals exercise the evidence that its completion kept. */
    stop.Hc = &Core;
    stop.Dev = &Dev;
    stop.Dci = DCI;
    CHECK(hcdCfgStopCmd(&stop) == XHCI_CC_SUCCESS &&
          xhciEndpointRung(&Core.Hc, Dev.SlotId, DCI),
          "matched Stop keeps the pending doorbell");
    for (i = 1; i <= 1 + XHCI_TOL_STOP_RESTART_WAITS; i++) {
        script(i, XHCI_CC_CONTEXT_STATE_ERROR, 0xFFUL);
    }
    script(i, XHCI_CC_SUCCESS, 0xFFUL);
    CHECK(hcdCfgAbort(&Core, &Dev, &Ep, HCD_USBD_CANCELED) ==
          XHCI_USBD_STATUS_SUCCESS, "next quiesce settles and aborts the pipe");
    CHECK(Cmds == i + 1 && CmdType[i] == XHCI_TRB_TYPE_SET_TR_DEQUEUE &&
          !Cycles && !Resets && !Core.Hc.EndpointDoorbells[Dev.SlotId],
          "quiesce moves the dequeue and clears evidence without recovery");
}

/* Single-threaded fixture, no lock held. */
static void case_iso_survivors(void)
{
    ULONG i;
    ULONG next;
    ULONG refusal;
    HCD_CFG_SWITCH sw;

    for (next = 0; next < 6; next++) {
        Case = "iso survivor then cancel, abort or SELECT_INTERFACE detach";
        reset_iso();
        set_state(XHCI_EP_STATE_RUNNING);
        memset(&sw, 0, sizeof(sw));
        RefuseRung = 1;
        for (i = 0; i < 3; i++) {
            Requests[i].Isoch = 1;
            Requests[i].Pipe = &Ep;
            Queue.Count++;
        }
        /* The queue and ring fakes need only the head and successor. */
        seed_requests();
        Requests[0].CancelRequested = 1;
        script(0, XHCI_CC_SUCCESS, XHCI_EP_STATE_STOPPED);
        script(1, XHCI_CC_SUCCESS, 0xFFUL);
        script(2, XHCI_CC_SUCCESS, 0xFFUL);
        script(3, XHCI_CC_SUCCESS, 0xFFUL);
        hcdCfgCancelPipe(&Core, &Dev, &Ep);
        CHECK(Cmds == 2 && CmdType[0] == XHCI_TRB_TYPE_STOP_EP &&
              CmdType[1] == XHCI_TRB_TYPE_SET_TR_DEQUEUE &&
              Doorbells == 1 && Queue.Count == 2 &&
              ep_state() == XHCI_EP_STATE_STOPPED, "survivors ring with a stale Stopped context");
        refusal = next >= 3;
        if (refusal) {
            for (i = 0; i <= HCD_CFG_DEQ_RETRIES; i++) {
                script(3 + 2 * i, XHCI_CC_CONTEXT_STATE_ERROR, 0xFFUL);
                script(4 + 2 * i, XHCI_CC_SUCCESS, 0xFFUL);
            }
        }
        if (next % 3 == 0) {
            Requests[1].CancelRequested = 1;
            hcdCfgCancelPipe(&Core, &Dev, &Ep);
        } else if (next % 3 == 1) {
            CHECK((hcdCfgAbort(&Core, &Dev, &Ep, HCD_USBD_CANCELED) ==
                   XHCI_USBD_STATUS_SUCCESS) == !refusal, "abort result");
        } else {
            CHECK(!!hcdCfgSwitchDetach(&Core, &Dev, &sw, 1UL << DCI) == !refusal,
                  "SELECT_INTERFACE detach result");
            CHECK(refusal ? Dev.Pipes[DCI] == &Ep
                          : sw.Old[DCI] == &Ep && Dev.Pipes[DCI] == NULL,
                  "the old pipe stays installed on failure");
        }
        CHECK(Cmds == 4 + refusal * 2 * HCD_CFG_DEQ_RETRIES && CmdType[2] == XHCI_TRB_TYPE_STOP_EP &&
              CmdType[3] == XHCI_TRB_TYPE_SET_TR_DEQUEUE,
              "Stop precedes moving the dequeue");
        CHECK(Refusals == 0 && noted("cfg.deq.retry") == refusal * HCD_CFG_DEQ_RETRIES &&
              Resets == 0 && Cycles == refusal,
              "only a persistent refusal causes recovery, with no controller reset");
        CHECK(!refusal || (CycleLocation == Dev.Location &&
                           CycleSerial == Dev.PdoGroup &&
                           Core.EndpointDeqRefused == &Dev),
              "only the audio device is cycled");
    }
}

/* Single-threaded fixture, no lock held. */
static void case_stop_state(void)
{
    ULONG state;

    Case = "Stop decision";
    for (state = 0; state < 8; state++) {
        CHECK(XhciTolStopState(state, 0) == state, "without a doorbell");
        CHECK(XhciTolStopState(state, 1) ==
              (state == XHCI_EP_STATE_STOPPED ? XHCI_EP_STATE_RUNNING : state),
              "with a doorbell");
    }
#if defined(XHCI_FLAVOUR_QEMU)
    reset_fake(XHCI_EP_STATE_RUNNING);
    OverrideState = XHCI_EP_STATE_STOPPED;
    CHECK(hcdCfgEffectiveState(&Core, &Dev, DCI) == XHCI_EP_STATE_STOPPED,
          "override supplies the Stopped context");
    Core.Hc.EndpointDoorbells[Dev.SlotId] = 1UL << DCI;
    CHECK(hcdCfgEffectiveState(&Core, &Dev, DCI) == XHCI_EP_STATE_RUNNING,
          "doorbell evidence applies after the override");
    OverrideState = XHCI_EP_STATE_HALTED;
    CHECK(hcdCfgEffectiveState(&Core, &Dev, DCI) == XHCI_EP_STATE_HALTED,
          "Halted override keeps its meaning with a doorbell");
#endif
}

#if defined(XHCI_FLAVOUR_QEMU)
/* Single-threaded fixture, no lock held. */
static void case_alternating_readback(void)
{
    HCD_STREAMS streams;
    ULONG contexts[2 * XHCI_STREAM_CONTEXT_BYTES / sizeof(ULONG)];

    Case = "stream state changes between read-back samples";
    reset_fake(XHCI_EP_STATE_STOPPED);
    memset(&streams, 0, sizeof(streams));
    memset(contexts, 0, sizeof(contexts));
    streams.Count = 1;
    streams.Va = contexts;
    Ep.Streams = &streams;
    Stream.Queue = &Queue;
    Core.StreamDeqRepair = 1;
    AlternatingReads = 1;
    CHECK(hcdCfgDeqReadBack(&Core, &Dev, &Stream) == 0 &&
          AlternatingReads == 1 + 2 * HCD_DEQ_READ_PASSES &&
          Cmds == 0 && Sleeps == 0 && !LockDepth,
          "oscillation spends the pass budget without a command or wait");
}
#endif

/* Single-threaded fixture, no lock held. */
static void case_qemu_resync(ULONG stopCode)
{
    HCD_STREAMS streams;
    ULONG contexts[2 * XHCI_STREAM_CONTEXT_BYTES / sizeof(ULONG)];
    ULONG result;

    Case = "QEMU stream resync";
    reset_fake(XHCI_EP_STATE_STOPPED);
    memset(&streams, 0, sizeof(streams));
    memset(contexts, 0, sizeof(contexts));
    streams.Count = 1;
    streams.Va = contexts;
    streams.Pipe[1] = &Stream;
    Stream.Ring = &Ring;
    Ep.Streams = &streams;
    Ep.Paused = 1;
    Core.QemuStreamQuirk = 1;
    Core.SlotDevice[Dev.SlotId] = &Dev;
    Core.Hc.EndpointDoorbells[Dev.SlotId] = 1UL << DCI;
    script(0, stopCode, 0xFFUL);
    if (stopCode == XHCI_CC_SUCCESS) {
        script(1, XHCI_CC_SUCCESS, 0xFFUL);
    }

    result = HcdCfgQemuStreamResync(&Core, Dev.SlotId, DCI);
    CHECK(CmdType[0] == XHCI_TRB_TYPE_STOP_EP && Sleeps == 0 &&
          CmdOverrun == 0 && Core.Counters.QemuStreamRestops == 1,
          "stale Stopped requires a Stop, with no retry waits");
    if (stopCode == XHCI_CC_SUCCESS) {
        CHECK(result == HCD_RESYNC_RESTOPPED && Cmds == 2 &&
              CmdType[1] == XHCI_TRB_TYPE_SET_TR_DEQUEUE && CmdStream[1] == 1 &&
              Resets == 0 && Core.Counters.QemuStreamResyncs == 1,
              "successful Stop permits stream placement");
    } else {
        CHECK(result == HCD_RESYNC_FAILED && Cmds == 1 &&
              Resets == 1 && ResetReason == XHCI_WHY_STREAMS,
              "refused restop keeps recovery and sends no Set TR Dequeue");
    }
}

/* Single-threaded fixture, no lock held. */
static void case_reset_quiet(void)
{
    static const ULONG codes[] = {
        XHCI_CC_CONTEXT_STATE_ERROR, XHCI_CC_CONTEXT_STATE_ERROR,
        XHCI_CC_CONTEXT_STATE_ERROR, XHCI_CC_COMMAND_ABORTED,
        XHCI_TOL_CMD_LEFT, XHCI_CC_TRB_ERROR
    };
    ULONG i;

    Case = "RESET_PORT quiet";
    for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        reset_fake(i == 2 ? XHCI_EP_STATE_STOPPED : XHCI_EP_STATE_RUNNING);
        seed_requests();
        Queue.Count = 3;
        Ep.Paused = 1;
        if (i == 2) {
            Core.Hc.EndpointDoorbells[Dev.SlotId] = 1UL << DCI;
        }
        script(0, codes[i], i == 0 ? XHCI_EP_STATE_STOPPED : 0xFFUL);
        CHECK(hcdCfgResetQuietAs(&Core, &Dev, &Ep, 0) == (i == 0 ? 1UL : 0UL),
              "only an inactive endpoint drains after Context State Error");
        CHECK(Cmds == 1 && Sleeps == 0, "quiet issues one Stop with no retry waits");
        CHECK(Queue.Count == (i == 0 ? 0UL : 3UL) &&
              Resets == (i < 3 ? 0UL : 1UL),
              "active refusal keeps requests for device teardown");
        CHECK(i < 3 || ResetReason == (i == 5 ? XHCI_WHY_CFG_FAULT
                                              : XHCI_WHY_CMD_KEPT),
              "abort and left retain CMD_KEPT");
        CHECK(CmdOverrun == 0 && Core.EndpointDeqRefused == NULL &&
              LockDepth == 0 && LockFaults == 0, "quiet leaves no mark or lock");
    }
}

/* Single-threaded fixture, no lock held. */
static void case_departing_mark(void)
{
    Case = "marked presented device with a departing hub path";
    reset_iso();
    PathPresent = 0;
    hcdCfgDeqMark(&Core, &Dev);
    Core.EndpointDeqCycled = 1;
    CHECK(!hcdCfgFault(&Core, &Dev) && Cycles == 1 &&
          CycleLocation == Dev.Location && CycleSerial == Dev.PdoGroup &&
          Resets == 0,
          "departure takes precedence over the dequeue cycle latch");
}

/* Single-threaded fixture, no lock held. */
static void case_configure_drop(void)
{
    XHCI_TRB trb;
    ULONG control;
    ULONG mask;

    Case = "Configure Endpoint replaces a DCI";
    reset_iso();
    Common[0] = 1UL << DCI;
    Common[1] = (1UL << DCI) | 1UL;
    mask = (1UL << DCI) | (1UL << 9) | (1UL << 1);
    Core.Hc.EndpointDoorbells[Dev.SlotId] = mask;
    memset(&trb, 0, sizeof(trb));
    trb.Control = (XHCI_TRB_TYPE_CONFIGURE_EP << XHCI_TRB_TYPE_SHIFT) |
                  (Dev.SlotId << 24);
    script(0, XHCI_CC_CONTEXT_STATE_ERROR, 0xFFUL);
    script(1, XHCI_CC_SUCCESS, 0xFFUL);
    script(2, XHCI_CC_SUCCESS, 0xFFUL);
    CHECK(hcdCfgCommand(&Core, &Dev, &trb, &control) == XHCI_CC_CONTEXT_STATE_ERROR &&
          Core.Hc.EndpointDoorbells[Dev.SlotId] == mask,
          "a refusal retains the endpoint evidence");
    CHECK(hcdCfgCommand(&Core, &Dev, &trb, &control) == XHCI_CC_SUCCESS &&
          Core.Hc.EndpointDoorbells[Dev.SlotId] == ((1UL << 9) | (1UL << 1)),
          "the replacement starts clean and unchanged endpoints retain evidence");
    trb.Control |= XHCI_TRB_DC;
    CHECK(hcdCfgCommand(&Core, &Dev, &trb, &control) == XHCI_CC_SUCCESS &&
          Core.Hc.EndpointDoorbells[Dev.SlotId] == (1UL << 1),
          "successful deconfigure leaves only the EP0 evidence");
}

/* Single-threaded fixture, no lock held. */
int main(void)
{
    case_pad_dequeue();
    case_deq_retry();
    case_deq_refused();
    case_fault_mark();
    case_deq_running();
    case_deq_running_giveup();
    case_iso_retry();
    case_stop_pending_doorbell();
    case_iso_survivors();
    case_stop_state();
#if defined(XHCI_FLAVOUR_QEMU)
    case_alternating_readback();
#endif
    case_qemu_resync(XHCI_CC_SUCCESS);
    case_qemu_resync(XHCI_CC_CONTEXT_STATE_ERROR);
    case_reset_quiet();
    case_departing_mark();
    case_configure_drop();
    Case = "stray";
    CHECK(RestStrayCalls == 0, "no call the suite does not drive");
    if (RestStrayCalls != 0)
        printf("  stray calls %lu, last %s\n", RestStrayCalls, RestStrayLast);
    printf("test_x98_cfgdeq: %d checks, %d failures\n", Checks, Fails);
    return Fails == 0 ? 0 : 1;
}
