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
static HCD_PIPE Stream;         /* its stream 1                            */
static int HostToken;

#define DCI         3UL
#define COMMON_DEVICE 0x100UL
static ULONG Common[256];

/* The scripted commands: for the n-th command its completion code and the
 * endpoint state the context reads after it (0xFF: unchanged). */
#define MAXCMD 16
static ULONG ScriptCode[MAXCMD];
static ULONG ScriptState[MAXCMD];
static ULONG Scripted;
static ULONG Cmds;
static ULONG CmdType[MAXCMD];
static ULONG CmdStream[MAXCMD];
static ULONG CmdOverrun;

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

static void reset_fake(ULONG state)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Dev, 0, sizeof(Dev));
    memset(&Ep, 0, sizeof(Ep));
    memset(&Stream, 0, sizeof(Stream));
    memset(Common, 0, sizeof(Common));
    memset(CmdType, 0, sizeof(CmdType));
    memset(CmdStream, 0, sizeof(CmdStream));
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
    Scripted = Cmds = CmdOverrun = 0;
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
    code = ScriptCode[Cmds];
    if (ScriptState[Cmds] != 0xFFUL)
        set_state(ScriptState[Cmds]);
    Cmds++;
    return code;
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
    (void)ring;
    return 0x1000UL;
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
    (void)ext; (void)reason; (void)slot; (void)port; (void)extra;
    Resets++;
}

ULONG HcdTolLocCharge(PXHCI_CORE hc, PHCD_PORT p, ULONG kind)
{
    (void)hc;
    (void)p;
    (void)kind;
    return 1;
}

VOID HcdEnumCycle(PXHCI_CORE hc, ULONG port, ULONG serial)
{
    (void)hc;
    (void)port;
    (void)serial;
    Cycles++;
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
    return 1;
}

/* ---- The cases --------------------------------------------------------- */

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
    CHECK(Core.StreamDeqRefused == NULL, "the device not marked");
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
    CHECK(Core.StreamDeqRefused == &Dev && Core.StreamDeqCycled == 0,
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
    Core.StreamDeqRefused = &Dev;
    Core.StreamDeqCycled = 0;
    r = hcdCfgFault(&Core, &Dev);
    CHECK(r == 0 && Cycles == 1 && Resets == 0,
          "the first fault cycles the device alone, no reset");
    CHECK(noted("cfg.deq.cycle") == 1, "cfg.deq.cycle noted");
    r = hcdCfgFault(&Core, &Dev);
    CHECK(r == 0 && Cycles == 1 && Resets == 0,
          "the second fault finds the cycle owed: no cycle, no reset");
    CHECK(Core.StreamDeqRefused == &Dev, "the mark kept until the device goes");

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
    CHECK(Core.StreamDeqRefused == NULL && Resets == 0, "nothing marked");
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
    CHECK(Core.StreamDeqRefused == &Dev, "the device marked");
    CHECK(Resets == 0, "no controller reset");
    CHECK(ep_state() == XHCI_EP_STATE_RUNNING, "the endpoint as left");
}

int main(void)
{
    case_deq_retry();
    case_deq_refused();
    case_fault_mark();
    case_deq_running();
    case_deq_running_giveup();
    Case = "stray";
    CHECK(RestStrayCalls == 0, "no call the suite does not drive");
    if (RestStrayCalls != 0)
        printf("  stray calls %lu, last %s\n", RestStrayCalls, RestStrayLast);
    printf("test_x98_cfgdeq: %d checks, %d failures\n", Checks, Fails);
    return Fails == 0 ? 0 : 1;
}
