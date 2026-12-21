/*
 * Issue 12's halt recovery order through hcdCfgReset on a scripted xHC.
 * docs/issues/12-e7250-xp64-boot-enable-slot-refused.md, section 3.2:
 * Reset Endpoint before TT clear before CLEAR_FEATURE before dequeue.
 * This is the protocol ordering finding, not a traced PORTSC value.
 * Fake context: EP State Halted=2, slot 1, bulk IN EP 0x81, DCI 3.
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
static ULONG Wire[32], WireCount, ClearOutcome;
static XHCI_TRANSFER_QUEUE Queue;
static void wire(ULONG v) { if (WireCount < 32) Wire[WireCount++] = v; }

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
    wire(XHCI_TRB_GET_TYPE(trb->Control));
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

/* These service fakes record the device wire and the pipe's pause rather
 * than only the selected pure rule. An unexercised dependency is counted
 * by x98_resetorder_rest.c and must stay untouched. */
VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE p)
{ (void)hc; p->Paused++; }
VOID HcdIoPipeResume(PXHCI_CORE hc, PHCD_PIPE p)
{ (void)hc; CHECK(p->Paused != 0, "resume owns a pause"); p->Paused--; wire(102); }
ULONG HcdPipeWaiting(PHCD_PIPE p) { (void)p; return 0; }
VOID HcdHubClearTt(PXHCI_CORE hc, PHCD_USB_DEVICE d, ULONG ep, ULONG type, ULONG why)
{
    (void)hc; (void)d; (void)why;
    CHECK(ep == 0x81 && type == XHCI_PIPE_XFER_BULK, "TT endpoint and type");
    if (d->TtSlot != 0) wire(100);
}
ULONG HcdThreadControlOutcome(PXHCI_CORE hc, PHCD_USB_DEVICE d, UCHAR rt,
                             UCHAR request, USHORT value, USHORT index,
                             ULONG length, PULONG bytes)
{
    (void)hc; (void)d;
    CHECK(rt == 2 && request == 1 && value == 0 && index == 0x81 && length == 0,
          "CLEAR_FEATURE ENDPOINT_HALT addressed to the device endpoint");
    *bytes = 0;
    wire(101);
    return ClearOutcome;
}
ULONG XhciTrbResetEndpoint(XHCI_TRB *t, ULONG slot, ULONG dci, ULONG tsp)
{
    CHECK(slot == 1 && dci == DCI && tsp == 0, "Reset Endpoint restarts host toggle");
    memset(t, 0, sizeof(*t));
    t->Control = ((ULONG)XHCI_TRB_TYPE_RESET_EP << XHCI_TRB_TYPE_SHIFT) |
                 (dci << 16) | (slot << 24);
    return XHCI_RING_OK;
}

/* Issue 12, docs/issues/12-e7250-xp64-boot-enable-slot-refused.md:
 * the formerly device-first reset, both with and without a TT.
 * Failed device clear must leave a paused, owed half. Retrying must finish
 * that half on Stopped, without sending a second Reset Endpoint.
 */
static void Recovery(int tt, int fail)
{
    LONG r;
    ULONG n;
    Case = fail ? "issue12 failed clear and retry" :
                  tt ? "issue12 halt behind TT" : "issue12 halt on root";
    reset_fake(XHCI_EP_STATE_HALTED);
    memset(&Queue, 0, sizeof(Queue));
    Ep.Queue = &Queue;
    InitializeListHead(&Ep.Held);
    Ep.Device = &Dev;
    Ep.TransferType = XHCI_PIPE_XFER_BULK;
    Ep.EndpointAddress = 0x81;
    Ep.Halted = Ep.SeqUsed = 1;
    WireCount = 0;
    Dev.TtSlot = tt ? 2 : 0;
    Dev.TtPort = tt ? 1 : 0;
    ClearOutcome = fail ? HCD_CTL_STALLED : HCD_CTL_DONE;
    script(0, XHCI_CC_SUCCESS, XHCI_EP_STATE_STOPPED);
    script(1, XHCI_CC_SUCCESS, 0xFFUL);
    r = hcdCfgReset(&Core, &Dev, &Ep, XHCI_PIPE_RESET_HOST | XHCI_PIPE_RESET_DEVICE);
    n = 0;
    CHECK(Wire[n++] == XHCI_TRB_TYPE_RESET_EP, "Reset Endpoint first");
    if (tt) CHECK(Wire[n++] == 100, "TT clear after Reset Endpoint");
    CHECK(Wire[n++] == 101, "device clear after host reset and TT");
    if (fail) {
        CHECK(r == XHCI_USBD_STATUS_STALL_PID, "failed device clear returned");
        CHECK(Ep.ClearOwed && Ep.Paused == 1 && Ep.Halted && Ep.SeqUsed,
              "failed clear keeps device half owed and pipe paused");
        CHECK(Cmds == 1 && WireCount == n, "no dequeue or resume on failure");
        ClearOutcome = HCD_CTL_DONE;
        WireCount = 0;
        r = hcdCfgReset(&Core, &Dev, &Ep, XHCI_PIPE_RESET_DEVICE);
        n = 0;
        if (tt) CHECK(Wire[n++] == 100, "owed retry clears TT first");
        CHECK(Wire[n++] == 101, "owed retry sends device clear");
    }
    CHECK(r == XHCI_USBD_STATUS_SUCCESS, "reset completed");
    CHECK(Wire[n++] == XHCI_TRB_TYPE_SET_TR_DEQUEUE, "dequeue only after device clear");
    CHECK(WireCount == n + (fail ? 2UL : 1UL) && Wire[n] == 102 && Wire[WireCount - 1] == 102, "only balanced resumes follow dequeue");
    CHECK(Cmds == 2 && !CmdOverrun, "one host reset and one dequeue");
    CHECK(!Ep.ClearOwed && !Ep.Paused && !Ep.Halted && !Ep.SeqUsed, "both halves settled");
    CHECK(!Resets && !Cycles, "no controller recovery");
    CHECK(!LockDepth && !LockFaults, "lock balanced");
}
int main(void)
{
    Recovery(0, 0);
    Recovery(1, 0);
    Recovery(1, 1);
    CHECK(RestStrayCalls == 0, "no dependency outside the driven paths");
    if (RestStrayCalls) printf("stray %lu last %s\n", RestStrayCalls, RestStrayLast);
    printf("test_x98_resetorder: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
