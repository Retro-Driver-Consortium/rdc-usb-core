/*
 * test_xhci_cfgctl.c - host test of the xHCI core's configuration (design
 * record 0050, section 5, pair 5: src/xhci/xhci_cfgctl.c, moved from
 * rdc-usb-windows's rdcu_hcd_cfg.c), on a fake host with counting stubs:
 *
 * - XHCI_CFG_SELECT through SELECT_CONFIGURATION's core part
 *   (hcdCfgSelectOnce): the unconfigure, SET_CONFIGURATION(0) and the
 *   handle written NULL, its failure writing nothing; a descriptor refused
 *   before any request; a configuration of interfaces with no endpoint
 *   selected, each entry's interface outputs answered, SET_CONFIGURATION
 *   with the descriptor's value and SET_INTERFACE for an interface at a
 *   non-zero alternate, the handle marked; a later entry malformed, past
 *   interface 31 or absent from the descriptor, answered
 *   INVALID_PARAMETER after the deconfigure with the earlier entries'
 *   outputs kept and the walk's stop marked; a short pipe capacity answered
 *   BUFFER_TOO_SMALL with the endpoint count the entry needs; a
 *   SET_CONFIGURATION refused, the answers kept and no handle;
 * - SELECT_INTERFACE's core part (hcdCfgSelectInterface): an interface
 *   past 31, outside a function's mask or absent, refused with nothing
 *   cleared; a short capacity answered with its needed count and nothing
 *   cleared; an endpoint refused after the validation, the handles of the
 *   descriptor's endpoints cleared and no interface output; a success
 *   answering the outputs, its SET_INTERFACE sent; a SET_INTERFACE refused,
 *   no output;
 * - a function's selection (hcdCfgSelectFunction): an unsplit device, a
 *   configuration value not the device's and a first entry short of its
 *   fixed part refused with nothing marked; a later entry not the
 *   function's, named twice or short of capacity refused with no handle of
 *   any entry cleared, only the short one's needed count; an endpoint of
 *   the second entry refused after the clearing, every entry's handles
 *   cleared and the outputs of the entries the opening loop reached, the
 *   failing one's included, answered; the unconfigure, its SET_INTERFACE to
 *   0 and the handle NULL; a success, every entry answered, the handle
 *   marked and the interfaces it named no longer held;
 * - the three selections opening pipes, on a fake ring pool, common buffer,
 *   context builders and Configure Endpoint: SELECT_CONFIGURATION's
 *   success, each pipe's answer (address, maximum packet, interval, type
 *   and its handle, the pipe published) written for the descriptor's
 *   endpoints only, one Configure Endpoint adding their DCIs, and the
 *   unconfigure closing them; an endpoint refused, and a pipe's ring
 *   refused, after earlier pipes opened, those answered and freed, nothing
 *   issued; the Configure Endpoint refused, and SET_CONFIGURATION or a
 *   SET_INTERFACE refused after it, every answer kept, the rolled-back
 *   pipes' handles included, and the pipes freed or taken back down;
 *   SELECT_INTERFACE's success with its pipe answered, and its Configure
 *   Endpoint refused, no output or pipe answered and the old pipe put
 *   back; a function's selection with pipes in two entries, its success
 *   and its Configure Endpoint refused (every entry's outputs, no pipe);
 * - the composite record's descriptor given as bytes and a length
 *   (hcdCfgFunctionEndpoint): the record's interval taken, and the device's
 *   when no record is given;
 * - the service (XhciCfgService): the releases owed walked first, then the
 *   host's slow queue (XhciCfgQueueRun) asked once with the host's handle;
 * - the release inside the host's hold of the device (record 0065, section
 *   14; case_release_gate): a function's release, with a submit and a
 *   cancel of the request path landing while its Configure Endpoint and
 *   its SET_INTERFACE run, made between HcdCfgReleaseEnter and
 *   HcdCfgReleaseLeave, once, with no lock held, before the slow queue;
 *   both calls held, no pipe freed with the gate open, the held call
 *   finding its pipe gone; a refused release held and owed again; a pass
 *   with nothing owed holding nothing;
 * - the stop's wait (hcdCfgStopWait): the contract's RdcuSvcSleep, one
 *   millisecond, with the host's handle;
 * - the pipe's waiting requests (hcdCfgPipeBusyOne) asked of the host by
 *   HcdPipeWaiting;
 * - the streams open (hcdCfgStreamsOpen) given the PDO's speed class: below
 *   SuperSpeed refused before the endpoint's companion is read;
 * - the replay's end (hcdCfgReplayResume) with a kept device's serial: the
 *   contract's serial hold and unhold (record 0050's pair 6, as record 0061,
 *   section 12 amends it) by the host's handle and the device's host part,
 *   the hold outside the controller lock and the lock inside the hold, with
 *   no twin and with one.
 *
 * xhci_cfgctl.c is built in this unit (XHCI_CFGCTL_C_PATH, so that an
 * altered copy can be built in its place), with the pipe rules
 * (xhci_pipe.c) and the switch's ownership steps (xhci_own.c) linked; the
 * calls it makes that this suite does not drive or fake are counting stubs
 * in tests/host/cfgctl_rest.c, and the last case checks none was made. The
 * host's write-back of the carrier into a URB (rdc-usb-windows's
 * rdcu_hcd_cfg.c, hcdCfgSelectWrite) is not here: the carrier's marks are
 * what this suite checks.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_CFGCTL_C_PATH
#define XHCI_CFGCTL_C_PATH "../../src/xhci/xhci_cfgctl.c"
#endif
#include XHCI_CFGCTL_C_PATH

static int Fails;
static const char *Case = "";
/* cfgctl_rest.c's counts of the calls this suite does not drive */
extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host ------------------------------------------------- */

static XHCI_CORE Core;
static int HostToken;
#define HOST ((struct _HCD_CONTROLLER *)&HostToken)
#define RHOST ((RDCU_HOST *)&HostToken)

static HCD_USB_DEVICE Dev;
static ULONG WrongHost;
static ULONG Seq;

/* The control requests the core sent, in order. */
#define MAXREQ 16
static struct {
    UCHAR Type;
    UCHAR Request;
    USHORT Value;
    USHORT Index;
} Req[MAXREQ];
static ULONG Reqs;
static ULONG ControlFailAt;     /* 1-based: that request fails           */
static ULONG ControlStalls;

static ULONG Sleeps, SleepMs, SlowRuns, SlowRunSeq, LinkAsks, LinkAskSeq;
static ULONG Waiting, WaitingAsks, Exponents, Allocs, Frees;

static void reset_fake(void)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Dev, 0, sizeof(Dev));
    Core.Host = HOST;
    Dev.SlotId = 1;
    Seq = 0;
    Reqs = 0;
    ControlFailAt = 0;
    ControlStalls = 0;
    Sleeps = SleepMs = SlowRuns = SlowRunSeq = LinkAsks = LinkAskSeq = 0;
    Waiting = WaitingAsks = Exponents = 0;
}

static void race_call(void);

static ULONG control(PXHCI_CORE hc, UCHAR requestType, UCHAR request,
                     USHORT value, USHORT index, PULONG stalled)
{
    if (hc != &Core)
        WrongHost++;
    /* A request path's call landing while the thread's control transfer
     * runs (record 0065, section 14). */
    race_call();
    if (Reqs < MAXREQ) {
        Req[Reqs].Type = requestType;
        Req[Reqs].Request = request;
        Req[Reqs].Value = value;
        Req[Reqs].Index = index;
    }
    Reqs++;
    if (stalled != NULL)
        *stalled = 0;
    if (Reqs == ControlFailAt) {
        if (stalled != NULL)
            *stalled = ControlStalls;
        return 0;
    }
    return 1;
}

ULONG HcdThreadControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                       UCHAR requestType, UCHAR request, USHORT value,
                       USHORT index, ULONG length, PULONG bytes)
{
    (void)dev;
    (void)length;
    *bytes = 0;
    return control(hc, requestType, request, value, index, NULL);
}

ULONG HcdThreadControlEx(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         UCHAR requestType, UCHAR request, USHORT value,
                         USHORT index, ULONG length, PULONG bytes,
                         PULONG stalled)
{
    (void)dev;
    (void)length;
    *bytes = 0;
    return control(hc, requestType, request, value, index, stalled);
}

/* The controller lock and the log, which every path takes: not stray. The
 * lock's depth is kept for the replay's serial hold (case_replay). */
static ULONG LockDepth, LockFaults;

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

/* The replay's end (hcdCfgReplayResume, record 0050's pair 6 as record
 * 0061, section 12 amends it): the contract's serial hold and unhold, the
 * pipes' unpause and release, each a step of the order it records. */
#define RS_HOLD     1UL
#define RS_UNPAUSE  2UL
#define RS_UNHOLD   3UL
#define RS_RELEASE  4UL
static ULONG RsOrder[8];
static ULONG RsCount, RsHeld, RsFaults;
static RDCU_BOOL RsUnique;

static void rs_note(ULONG what)
{
    if (RsCount < 8)
        RsOrder[RsCount] = what;
    RsCount++;
}

RDCU_BOOL RdcuSvcSerialHold(RDCU_HOST *host, RDCU_DEV *dev)
{
    if (host != RHOST)
        WrongHost++;
    if (dev != (RDCU_DEV *)(PVOID)Dev.Host || LockDepth != 0 || RsHeld != 0)
        RsFaults++;
    RsHeld = 1;
    rs_note(RS_HOLD);
    return RsUnique;
}

void RdcuSvcSerialUnhold(RDCU_HOST *host)
{
    if (host != RHOST)
        WrongHost++;
    if (LockDepth != 0 || RsHeld != 1)
        RsFaults++;
    RsHeld = 0;
    rs_note(RS_UNHOLD);
}

VOID HcdIoPipeUnpauseLocked(PHCD_PIPE pipe)
{
    if (pipe != &Dev.Ep0Pipe || LockDepth != 1 || RsHeld != 1)
        RsFaults++;
    rs_note(RS_UNPAUSE);
}

VOID HcdIoPipeRelease(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    if (hc != &Core || pipe != &Dev.Ep0Pipe || RsHeld != 0)
        RsFaults++;
    rs_note(RS_RELEASE);
}

#if defined(XHCI_ISOBUDGET_TEST)
static ULONG IsoClampNotes, IsoClampValue;
static ULONG IsoRetryNotes, IsoRetryValue;
#endif

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
#if defined(XHCI_ISOBUDGET_TEST)
    if (strcmp(label, "iso.clamp") == 0) {
        IsoClampNotes++;
        IsoClampValue = value;
    }
    if (strcmp(label, "iso.retry") == 0) {
        IsoRetryNotes++;
        IsoRetryValue = value;
    }
#endif
    (void)label;
    (void)value;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
}

#if defined(XHCI_ISOBUDGET_TEST)
static ULONG MemAttempts, MemFailAt;
static ULONG MemBytes;              /* the last request */
static ULONG OpenTrace;             /* every allocation, in order */
#define OPEN_TRACE(value) (OpenTrace = (OpenTrace ^ (ULONG)(value)) * 16777619UL)
#endif

void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
#if defined(XHCI_ISOBUDGET_TEST)
    OPEN_TRACE(bytes);
    MemBytes = (ULONG)bytes;
    if (++MemAttempts == MemFailAt) {
        return NULL;
    }
#endif
    Allocs++;
    return malloc(bytes != 0 ? bytes : 1);
}

/* The host's hold of a device around the core's own release (record 0065,
 * section 14), modelled on rdc-usb-windows's device gate: Enter closes it
 * (no lock held, not closed already, the host's handle and the device),
 * Leave opens it, and the request path's calls (race_call) are held while
 * it is closed. RacePipe[] are the function's pipes the release frees: one
 * freed while the gate is open is a free a request path's call could be
 * naming at that moment. */
static ULONG GateClosed, GateEnters, GateLeaves, GateFaults, GateEnterSeq, GateLeaveSeq;
static ULONG RaceArmed, RaceCalls, RaceHeld, RaceAdmitted, RaceFreedOpen, RaceFreed;
static ULONG RaceHeldRefused, RaceDci;
static PVOID RacePipe[32];

static void race_reset(void)
{
    GateClosed = GateEnters = GateLeaves = GateFaults = GateEnterSeq = GateLeaveSeq = 0;
    RaceArmed = RaceCalls = RaceHeld = RaceAdmitted = RaceFreedOpen = RaceFreed = 0;
    RaceHeldRefused = RaceDci = 0;
    memset(RacePipe, 0, sizeof(RacePipe));
}

/* A submit or cancel of the request path naming RaceDci's pipe, made while
 * the thread's release runs: admitted only while the gate is open, when it
 * would reach a pipe the release is about to free; held while it is shut,
 * to be made when the gate opens. */
static void race_call(void)
{
    if (!RaceArmed)
        return;
    RaceCalls++;
    if (GateClosed)
        RaceHeld++;
    else
        RaceAdmitted++;
}

VOID HcdCfgReleaseEnter(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    if (hc != HOST)
        WrongHost++;
    if (dev != &Dev || GateClosed || LockDepth != 0)
        GateFaults++;
    GateClosed = 1;
    GateEnters++;
    GateEnterSeq = ++Seq;
}

VOID HcdCfgReleaseLeave(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    if (hc != HOST)
        WrongHost++;
    if (dev != &Dev || !GateClosed || LockDepth != 0)
        GateFaults++;
    GateClosed = 0;
    GateLeaves++;
    GateLeaveSeq = ++Seq;
    /* The held call, made now, finds its pipe gone and is refused, as the
     * host's request path refuses a handle the device no longer has. */
    if (RaceHeld != 0 && RaceDci != 0 && Dev.Pipes[RaceDci] != RacePipe[RaceDci])
        RaceHeldRefused++;
}

VOID XhciMemFree(PVOID p)
{
    ULONG dci;

    if (p != NULL) {
        if (RaceArmed) {
            for (dci = 0; dci < 32; dci++) {
                if (RacePipe[dci] == p) {
                    RaceFreed++;
                    if (!GateClosed)
                        RaceFreedOpen++;
                }
            }
        }
        Frees++;
        free(p);
    }
}

static ULONG PipeSpeedOverride;

ULONG HcdDevicePipeSpeed(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
    return PipeSpeedOverride ? PipeSpeedOverride : XHCI_PIPE_SPEED_HIGH;
}

VOID XhciCfgQueueRun(PXHCI_CORE hc)
{
    if (hc != &Core)
        WrongHost++;
    SlowRuns++;
    SlowRunSeq = ++Seq;
}

ULONG XhciSuspLinkActive(PHCD_USB_DEVICE dev)
{
    (void)dev;
    LinkAsks++;
    LinkAskSeq = ++Seq;
    return 1;
}

void RdcuSvcKick(RDCU_HOST *host)
{
    if (host != RHOST)
        WrongHost++;
}

/* Work, controller lock not held. The fixture clock is frozen. */
RDCU_U32 RdcuSvcClockMs(void)
{
    return 0;
}

static ULONG SleepDrains;     /* a sleep lets a clean event drain run */

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    if (host != RHOST)
        WrongHost++;
    Sleeps++;
    SleepMs = ms;
    if (SleepDrains)
        Core.IsoFenceEpoch++;
    return 0;
}

ULONG HcdPipeWaiting(PHCD_PIPE pipe)
{
    (void)pipe;
    WaitingAsks++;
    return Waiting;
}

/* The streams' controller rules, answered so the open reaches its endpoint
 * check: the controller has streams; the companion's exponent asked. */
ULONG XhciBarReader(PVOID context, ULONG byteOffset)
{
    (void)context;
    (void)byteOffset;
    return 0;
}

ULONG XhciQuirkOn(const XHCI_QUIRK_STATE *st, ULONG quirk)
{
    return st->On[quirk] != 0;
}

ULONG XhciQuirkStreamsHcc1(ULONG streamsOff, ULONG hccparams1)
{
    (void)streamsOff;
    return hccparams1;
}

ULONG XhciStreamHcEntries(ULONG hccparams1)
{
    (void)hccparams1;
    return 16;
}

static ULONG GrantProbe;
static ULONG GrantCalls;

RDCU_U32 XhciStreamGrantOk(RDCU_U32 requested, RDCU_U32 planned,
                           RDCU_U32 exact)
{
    GrantCalls++;
    CHECK(requested == 4 && planned == 3 && exact == 1,
          "grant receives the exact request and plan");
    return 0;
}

ULONG XhciStreamPlan(ULONG requested, ULONG exponent, ULONG hcEntries,
                      ULONG maxEntries, PXHCI_STREAM_PLAN plan)
{
    (void)requested;
    (void)exponent;
    (void)hcEntries;
    (void)maxEntries;
    memset(plan, 0, sizeof(*plan));
    plan->Streams = 3;
    return XHCI_STREAM_OK;
}

ULONG XhciStreamCompanionExponent(const UCHAR *config, ULONG length,
                                  ULONG endpointOffset, PULONG exponent)
{
    (void)config;
    (void)length;
    (void)endpointOffset;
    Exponents++;
    *exponent = GrantProbe ? 2 : 0;
    return GrantProbe ? XHCI_STREAM_OK : XHCI_STREAM_EP_NONE;
}

/* ---- Opening a pipe ---------------------------------------------------
 *
 * What a pipe's opening and the Configure Endpoint ask, faked so that the
 * selections can open endpoints: the ring pool (each ring taken and given
 * back by its index, a taking made to fail), the controller's common
 * buffer (the input context, the device's contexts and the pool's rings
 * as words of one array), the context builders (the Input Control
 * Context's Add and Drop flags recorded), the command (its completion code
 * scripted) and the host's transfer layer around a pipe's close (counted).
 * The device's contexts stay zero, so every endpoint reads Disabled: a
 * rollback's deconfigure sends no command of its own and closes the pipes
 * (hcdCfgDeconfigure), which is the path the suite holds; an endpoint the
 * controller still runs is not modelled. */

#define COMMON_WORDS        (9 * 1024)
#define COMMON_INPUT        0x0000UL    /* input context                   */
#define COMMON_DEVICE       0x0800UL    /* the slot's device context       */
#define COMMON_RINGS        0x1000UL    /* the pool's rings                */
#define POOL_RING_TRBS      16UL
#define POOL_RINGS          32UL

static ULONG Common[COMMON_WORDS];
static ULONG CommonBad;
static ULONG PoolHeld;          /* bit per pool index held                  */
static ULONG PoolOwners[POOL_RINGS];
static ULONG PoolTakes, PoolGives, PoolBadGives, PoolFailAt, PoolOtherHeld;
static ULONG PoolLastReserved, PoolCapRejects;
static XHCI_EP_PARAMS LastEndpoint;
static ULONG Commands, CommandDc, CommandType, CommandCode, LastAdd, LastDrop;
static LONG StageOpenStatus;
static ULONG StageOpens, StageCloses, Drains, PipeWaits, HostInits, Resumes;

/* Called by the opening cases after reset_fake. */
static void open_reset(void)
{
    memset(Common, 0, sizeof(Common));
    memset(PoolOwners, 0, sizeof(PoolOwners));
    PoolHeld = PoolLastReserved = PoolCapRejects = 0;
    PoolTakes = PoolGives = PoolBadGives = PoolFailAt = PoolOtherHeld = 0;
    Commands = CommandDc = CommandType = LastAdd = LastDrop = 0;
    CommandCode = XHCI_CC_SUCCESS;
    StageOpenStatus = XHCI_USBD_STATUS_SUCCESS;
    StageOpens = StageCloses = Drains = PipeWaits = HostInits = Resumes = 0;
    Core.Hc.Layout.InputContextOffset = COMMON_INPUT;
    Core.Hc.Layout.InputContextBytes = 33UL * 32UL;
    Core.Hc.Layout.PoolRingTrbs = POOL_RING_TRBS;
}

volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    (void)ext;
    if (offset >= sizeof(Common)) {
        CommonBad++;
        return Common;
    }
    return Common + offset / 4UL;
}

ULONG XhciCommonPA(PXHCI_EXTENSION ext, ULONG offset)
{
    (void)ext;
    return 0x100000UL + offset;
}

ULONG XhciPoolAcquireReserved(PXHCI_RING_POOL pool, ULONG deviceRef,
                              ULONG ringless, ULONG reserved,
                              ULONG *poolIndex)
{
    ULONG i;
    ULONG held;

    (void)pool;
    (void)ringless;
    PoolLastReserved = reserved;
    PoolTakes++;
    held = 0;
    for (i = 0; i < POOL_RINGS; i++) {
        if ((PoolHeld & (1UL << i)) != 0 && PoolOwners[i] == deviceRef) {
            held++;
        }
    }
    if ((reserved <= held ? held - reserved : held) >= XHCI_POOL_DEVICE_RINGS) {
        PoolCapRejects++;
        return XHCI_POOL_AT_CAP;
    }
    if (PoolTakes == PoolFailAt)
        return XHCI_POOL_EMPTY;
    for (i = 0; i < POOL_RINGS; i++) {
        if (((PoolHeld | PoolOtherHeld) & (1UL << i)) == 0) {
            PoolHeld |= 1UL << i;
            PoolOwners[i] = deviceRef;
            *poolIndex = i;
            return XHCI_POOL_OK;
        }
    }
    return XHCI_POOL_EMPTY;
}

ULONG XhciPoolRelease(PXHCI_RING_POOL pool, ULONG deviceRef, ULONG poolIndex)
{
    (void)pool;
    if (poolIndex >= POOL_RINGS || (PoolHeld & (1UL << poolIndex)) == 0 ||
        PoolOwners[poolIndex] != deviceRef) {
        PoolBadGives++;
        return XHCI_POOL_EMPTY;
    }
    PoolHeld &= ~(1UL << poolIndex);
    PoolGives++;
    return XHCI_POOL_OK;
}

ULONG XhciPoolRingOffset(const XHCI_HC_LAYOUT *layout, ULONG poolIndex,
                         ULONG *offset)
{
    *offset = COMMON_RINGS + poolIndex * layout->PoolRingTrbs * 16UL;
    return XHCI_LAYOUT_OK;
}

ULONG XhciRingInit(PXHCI_RING ring, volatile XHCI_TRB *base, ULONG basePA,
                   ULONG trbs, ULONG kind)
{
    ring->Base = base;
    ring->BasePA = basePA;
    ring->Trbs = trbs;
    ring->Kind = kind;
    return XHCI_RING_OK;
}

ULONG XhciRingDequeuePA(const XHCI_RING *ring)
{
    (void)ring;
    return 0;
}

ULONG XhciRingDequeueCycle(const XHCI_RING *ring)
{
    (void)ring;
    return 1;
}

VOID XhciXferQueueInit(PXHCI_TRANSFER_QUEUE queue)
{
    (void)queue;
}

ULONG XhciXferIsoFlowNext(ULONG fresh, ULONG event, ULONG queued)
{
    (void)event;
    (void)queued;
    return fresh;
}

VOID XhciStreamDebtClosed(PULONG debt)
{
    *debt = 0;
}

ULONG HcdPipeHostBytes(ULONG records, ULONG iso)
{
    (void)records;
    (void)iso;
    return 0;
}

VOID HcdPipeHostInit(PHCD_PIPE pipe, PHCD_USB_DEVICE dev, ULONG records,
                     ULONG iso)
{
    ULONG i;

    pipe->Device = dev;
    pipe->XferCount = records;
    for (i = 0; i < records; i++) {
        pipe->Xfers[i].Pipe = pipe;
    }
    (void)iso;
    if (dev != &Dev)
        WrongHost++;
    HostInits++;
}

LONG HcdStagePipeOpen(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)pipe;
    if (hc != &Core)
        WrongHost++;
    StageOpens++;
    return StageOpenStatus;
}

VOID HcdStagePipeClose(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)pipe;
    if (hc != &Core)
        WrongHost++;
    StageCloses++;
}

VOID HcdIoDrainPipe(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    (void)pipe;
    (void)usbd;
    if (hc != &Core)
        WrongHost++;
    Drains++;
}

VOID HcdIoWaitPipe(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)pipe;
    if (hc != &Core)
        WrongHost++;
    PipeWaits++;
}

VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)hc;
    (void)pipe;
}

ULONG HcdIoPipeCancelAll(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    (void)hc;
    (void)pipe;
    (void)usbd;
    return 0;
}

VOID HcdIoPipeResume(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)pipe;
    if (hc != &Core)
        WrongHost++;
    Resumes++;
}

VOID HcdIoPipeWaitCancelled(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)hc;
    (void)pipe;
}

ULONG XhciRingTrbPA(const XHCI_RING *ring, ULONG index)
{
    (void)ring;
    return index * 16UL;
}

ULONG XhciRingSetDequeue(PXHCI_RING ring, ULONG dequeuePA)
{
    (void)ring;
    (void)dequeuePA;
    return XHCI_RING_OK;
}

/* The device's speed class, which an interrupt endpoint's interval cap
 * asks. */
ULONG HcdDeviceSpeedClass(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
    return XHCI_SPEED_HIGH;
}

ULONG HcdEnumLeftInputOk(PXHCI_CORE hc)
{
    (void)hc;
    return 1;
}

VOID HcdDeviceSlotParams(PHCD_USB_DEVICE dev, ULONG withHub,
                         PXHCI_SLOT_PARAMS sp)
{
    (void)dev;
    (void)withHub;
    memset(sp, 0, sizeof(*sp));
}

ULONG XhciInputControlContextOffset(const XHCI_HC_LAYOUT *layout,
                                    ULONG *offset)
{
    *offset = layout->InputContextOffset;
    return XHCI_LAYOUT_OK;
}

ULONG XhciInputSlotContextOffset(const XHCI_HC_LAYOUT *layout, ULONG *offset)
{
    *offset = layout->InputContextOffset + 32UL;
    return XHCI_LAYOUT_OK;
}

ULONG XhciInputEndpointContextOffset(const XHCI_HC_LAYOUT *layout, ULONG dci,
                                     ULONG *offset)
{
    *offset = layout->InputContextOffset + 32UL * (dci + 1UL);
    return XHCI_LAYOUT_OK;
}

ULONG XhciSlotContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                            ULONG *offset)
{
    (void)layout;
    (void)slotId;
    *offset = COMMON_DEVICE;
    return XHCI_LAYOUT_OK;
}

ULONG XhciEndpointContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                                ULONG dci, ULONG *offset)
{
    (void)layout;
    (void)slotId;
    *offset = COMMON_DEVICE + 32UL * dci;
    return XHCI_LAYOUT_OK;
}

ULONG XhciBuildInputControlContext(volatile ULONG *context, ULONG addFlags,
                                   ULONG dropFlags)
{
    context[0] = dropFlags;
    context[1] = addFlags;
    return 0;
}

ULONG XhciBuildSlotContext(volatile ULONG *context,
                           const XHCI_SLOT_PARAMS *params)
{
    (void)context;
    (void)params;
    return 0;
}

ULONG XhciBuildEndpointContext(volatile ULONG *context,
                               const XHCI_EP_PARAMS *params)
{
    (void)context;
    LastEndpoint = *params;
    return 0;
}

ULONG XhciTrbConfigureEndpoint(XHCI_TRB *trb, ULONG slotId,
                               ULONG inputContextPA, ULONG deconfigure)
{
    trb->Param0 = inputContextPA;
    trb->Param1 = 0;
    trb->Status = 0;
    trb->Control = ((ULONG)XHCI_TRB_TYPE_CONFIGURE_EP << XHCI_TRB_TYPE_SHIFT) |
                   (deconfigure ? XHCI_TRB_DC : 0UL) | (slotId << 24);
    return XHCI_RING_OK;
}

/* The command: its kind and the input context's flags as issued, and the
 * scripted completion code. */
ULONG HcdThreadCommand(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control)
{
    if (hc != &Core)
        WrongHost++;
    Commands++;
    /* The request path's call lands while the thread waits on the
     * command, before the release frees what the command dropped. */
    race_call();
    CommandType = XHCI_TRB_GET_TYPE(trb->Control);
    CommandDc = (trb->Control & XHCI_TRB_DC) != 0;
    LastDrop = Common[COMMON_INPUT / 4UL];
    LastAdd = Common[COMMON_INPUT / 4UL + 1UL];
    *control = 0;
    return CommandCode;
}

/* ---- Descriptors ---------------------------------------------------- */

static UCHAR Cfg[256];
static ULONG CfgLen;

static void cfg_begin(UCHAR value)
{
    memset(Cfg, 0, sizeof(Cfg));
    Cfg[0] = 9;
    Cfg[1] = 2;
    Cfg[5] = value;
    CfgLen = 9;
}

static void cfg_iface(UCHAR number, UCHAR alt, UCHAR endpoints, UCHAR cls)
{
    UCHAR *d = Cfg + CfgLen;

    d[0] = 9;
    d[1] = 4;
    d[2] = number;
    d[3] = alt;
    d[4] = endpoints;
    d[5] = cls;
    d[6] = (UCHAR)(cls + 1);
    d[7] = (UCHAR)(cls + 2);
    CfgLen += 9;
}

/* An endpoint: type 2 bulk, 3 interrupt; maxPacket 0 refused by the rules. */
static void cfg_ep(UCHAR address, UCHAR type, USHORT maxPacket, UCHAR interval)
{
    UCHAR *d = Cfg + CfgLen;

    d[0] = 7;
    d[1] = 5;
    d[2] = address;
    d[3] = type;
    d[4] = (UCHAR)(maxPacket & 0xFF);
    d[5] = (UCHAR)(maxPacket >> 8);
    d[6] = interval;
    CfgLen += 7;
}

static void cfg_end(void)
{
    Cfg[2] = (UCHAR)(CfgLen & 0xFF);
    Cfg[3] = (UCHAR)(CfgLen >> 8);
    Cfg[4] = 0;
}

/* The device's selected configuration: a copy, as a select leaves it. */
static void dev_selected(UCHAR value)
{
    Dev.Selected = (PUCHAR)RdcuSvcMemAlloc(CfgLen);
    memcpy(Dev.Selected, Cfg, CfgLen);
    Dev.SelectedLength = CfgLen;
    Dev.ConfigValue = value;
}

/* ---- The carrier ---------------------------------------------------- */

static XHCI_CFG_SELECT Sel;
static XHCI_CFG_ENTRY En[8];
static XHCI_CFG_PIPE Pa[8 * XHCI_PIPE_MAX_ENDPOINTS];

static void sel_begin(const UCHAR *config)
{
    memset(&Sel, 0, sizeof(Sel));
    memset(En, 0, sizeof(En));
    memset(Pa, 0, sizeof(Pa));
    Sel.Config = config;
    Sel.Entries = En;
    Sel.Pipes = Pa;
}

static void sel_entry(ULONG number, ULONG alt, ULONG capacity, ULONG malformed)
{
    PXHCI_CFG_ENTRY e = &En[Sel.Count];

    e->Length = 16 + capacity * 20;
    e->Number = number;
    e->Alternate = alt;
    e->Capacity = capacity;
    e->Malformed = malformed;
    e->PipeFirst = Sel.Count * XHCI_PIPE_MAX_ENDPOINTS;
    Sel.Count++;
}

static ULONG cleared_total(void)
{
    ULONG i, n = 0;

    for (i = 0; i < Sel.Count; i++)
        n += En[i].Cleared;
    return n;
}

/* ---- SELECT_CONFIGURATION ---------------------------------------- */

static void case_once(void)
{
    LONG usbd;

    Case = "once: unconfigure";
    reset_fake();
    sel_begin(NULL);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_DONE, "outcome done (record 0071, section 3.0)");
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS, "unconfigure answered success");
    CHECK(Reqs == 1 && Req[0].Request == 9 && Req[0].Value == 0, "SET_CONFIGURATION(0) sent");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_NULL, "the handle written NULL");

    Case = "once: unconfigure refused";
    reset_fake();
    sel_begin(NULL);
    ControlFailAt = 1;
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INTERNAL_HC_ERROR, "a refused SET_CONFIGURATION(0) fails");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_NONE, "no handle written");

    Case = "once: descriptor refused";
    reset_fake();
    cfg_begin(1);
    cfg_iface(0, 0, 0, 3);
    cfg_end();
    Cfg[0] = 8;
    sel_begin(Cfg);
    sel_entry(0, 0, 0, 0);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER, "a bLength short of 9 refused");
    CHECK(Reqs == 0 && !En[0].Answered && Sel.Handle == XHCI_CFG_HANDLE_NONE, "nothing sent or marked");

    Case = "once: success";
    reset_fake();
    cfg_begin(2);
    cfg_iface(0, 0, 0, 3);
    cfg_iface(1, 0, 0, 7);
    cfg_iface(1, 1, 0, 8);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 0, 0);
    sel_entry(1, 1, 0, 0);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_DONE, "outcome done (record 0071, section 3.0)");
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS, "selected");
    CHECK(En[0].Answered && En[0].Class == 3 && En[0].SubClass == 4 && En[0].Protocol == 5 &&
          En[0].NumberOfPipes == 0, "entry 0's outputs answered");
    CHECK(En[1].Answered && En[1].Class == 8, "entry 1's outputs, its alternate's");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_SET, "the handle marked");
    CHECK(Sel.Stopped == 2 && cleared_total() == 0, "walked whole, nothing cleared");
    CHECK(Reqs == 2 && Req[0].Request == 9 && Req[0].Value == 2, "SET_CONFIGURATION with the value");
    CHECK(Req[1].Request == 11 && Req[1].Value == 1 && Req[1].Index == 1,
          "SET_INTERFACE for the interface at alternate 1");
    CHECK(Dev.ConfigValue == 2 && Dev.Alternate[1] == 1, "the device's state");
    CHECK(Dev.Selected != NULL && Dev.SelectedLength == CfgLen, "the descriptor copied");

    Case = "once: a later entry malformed";
    reset_fake();
    sel_begin(Cfg);
    sel_entry(0, 0, 0, 0);
    sel_entry(1, 0, 0, 1);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(En[0].Answered && !En[1].Answered, "the earlier entry's outputs kept");
    CHECK(Sel.Stopped == 1 && Sel.Handle == XHCI_CFG_HANDLE_NONE, "stopped at it, no handle");
    CHECK(Reqs == 0 && Dev.Selected == NULL && Dev.ConfigValue == 0,
          "after the deconfigure, nothing sent, the old configuration gone");

    Case = "once: an interface past 31";
    reset_fake();
    sel_begin(Cfg);
    sel_entry(0, 0, 0, 0);
    sel_entry(32, 0, 0, 0);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER && En[0].Answered && !En[1].Answered &&
          Sel.Stopped == 1, "refused at it, the earlier answered");

    Case = "once: an interface the descriptor lacks";
    reset_fake();
    sel_begin(Cfg);
    sel_entry(0, 0, 0, 0);
    sel_entry(2, 0, 0, 0);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER && En[0].Answered && !En[1].Answered,
          "refused at it");

    Case = "once: a short capacity";
    reset_fake();
    cfg_begin(1);
    cfg_iface(0, 0, 0, 3);
    cfg_iface(1, 0, 2, 3);
    cfg_ep(0x81, 2, 512, 0);
    cfg_ep(0x02, 2, 512, 0);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 0, 0);
    sel_entry(1, 0, 1, 0);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_BUFFER_TOO_SMALL, "BUFFER_TOO_SMALL");
    CHECK(En[1].Needed == 2 && En[0].Needed == 0, "the short entry's needed count");
    CHECK(En[0].Answered && !En[1].Answered && En[1].PipesAnswered == 0,
          "the earlier answered, the short one not");

    Case = "once: SET_CONFIGURATION refused";
    reset_fake();
    cfg_begin(1);
    cfg_iface(0, 0, 0, 3);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 0, 0);
    ControlFailAt = 1;
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INTERNAL_HC_ERROR, "fails");
    CHECK(En[0].Answered && Sel.Handle == XHCI_CFG_HANDLE_NONE, "the answers stay, no handle");
    CHECK(Dev.Selected == NULL && Dev.ConfigValue == 0, "the copy freed");
}

/* ---- SELECT_INTERFACE --------------------------------------------- */

static void iface_config(void)
{
    cfg_begin(1);
    cfg_iface(0, 0, 0, 3);
    cfg_iface(0, 1, 0, 9);
    cfg_iface(1, 0, 1, 3);
    cfg_ep(0x81, 2, 512, 0);
    cfg_iface(2, 0, 1, 3);
    cfg_ep(0x82, 2, 0, 0);
    cfg_end();
}

static void case_iface(void)
{
    LONG usbd;

    Case = "iface: past 31";
    reset_fake();
    iface_config();
    dev_selected(1);
    sel_begin(NULL);
    sel_entry(32, 0, 0, 0);
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_REFUSED, "outcome refused (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER && !Sel.Validated && En[0].Cleared == 0,
          "refused, nothing cleared");

    Case = "iface: outside the function";
    sel_begin(NULL);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x2;
    sel_entry(0, 1, 0, 0);
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_REFUSED, "outcome refused (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER && Reqs == 0, "refused, nothing sent");

    Case = "iface: absent";
    sel_begin(NULL);
    sel_entry(0, 2, 0, 0);
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_REFUSED, "outcome refused (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER && En[0].Cleared == 0, "refused");

    Case = "iface: short capacity";
    sel_begin(NULL);
    sel_entry(1, 0, 0, 0);
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_REFUSED, "outcome refused (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_BUFFER_TOO_SMALL && En[0].Needed == 1, "the needed count");
    CHECK(En[0].Cleared == 0 && !Sel.Validated, "nothing cleared");

    Case = "iface: an endpoint refused after the clearing";
    sel_begin(NULL);
    sel_entry(2, 0, 1, 0);
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_ROLLEDBACK, "outcome rolledback (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(Sel.Validated && En[0].Cleared == 1, "the descriptor's endpoint's handle cleared");
    CHECK(!En[0].Answered && En[0].PipesAnswered == 0, "no interface output, no pipe");

    Case = "iface: success";
    Reqs = 0;
    sel_begin(NULL);
    sel_entry(0, 1, 0, 0);
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_DONE, "outcome done (record 0071, section 3.0)");
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS, "selected");
    CHECK(Reqs == 1 && Req[0].Request == 11 && Req[0].Value == 1 && Req[0].Index == 0,
          "SET_INTERFACE(0, 1)");
    CHECK(En[0].Answered && En[0].Class == 9 && En[0].NumberOfPipes == 0, "the outputs answered");
    CHECK(Dev.Alternate[0] == 1, "the alternate kept");

    Case = "iface: SET_INTERFACE refused";
    Reqs = 0;
    ControlFailAt = 1;
    sel_begin(NULL);
    sel_entry(0, 0, 0, 0);
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_UNSETTLED, "outcome unsettled (record 0071, section 3.0)");
    CHECK(usbd != XHCI_USBD_STATUS_SUCCESS, "fails");
    CHECK(!En[0].Answered && Sel.Validated, "no interface output");
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
}

/* ---- A function's selection ---------------------------------------- */

static void case_function(void)
{
    LONG usbd;
    ULONG held;

    Case = "function: unsplit";
    reset_fake();
    iface_config();
    dev_selected(1);
    sel_begin(Cfg);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x7;
    sel_entry(0, 0, 0, 0);
    held = 0;
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == HCD_USBD_INTERNAL_HC_ERROR && !En[0].Answered, "refused, nothing marked");

    Dev.Split = 1;
    Case = "function: another configuration";
    Cfg[5] = 2;
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER && !En[0].Answered, "refused");
    Cfg[5] = 1;

    Case = "function: first entry short";
    sel_begin(Cfg);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x7;
    sel_entry(0, 0, 0, 1);
    En[0].Length = 4;
    Sel.FirstShort = 1;
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER && !Sel.Validated && En[0].Cleared == 0,
          "refused before anything");

    Case = "function: a later entry not the function's";
    sel_begin(Cfg);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x3;
    sel_entry(1, 0, 1, 0);
    sel_entry(2, 0, 1, 0);
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(cleared_total() == 0 && !En[0].Answered && !Sel.Validated,
          "no handle cleared, the earlier valid entry's included");

    Case = "function: named twice";
    sel_begin(Cfg);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x7;
    sel_entry(1, 0, 1, 0);
    sel_entry(1, 0, 1, 0);
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER && cleared_total() == 0, "refused, nothing cleared");

    Case = "function: a later entry short";
    sel_begin(Cfg);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x7;
    sel_entry(0, 0, 0, 0);
    sel_entry(1, 0, 0, 0);
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == HCD_USBD_BUFFER_TOO_SMALL, "BUFFER_TOO_SMALL");
    CHECK(En[1].Needed == 1 && En[0].Needed == 0 && cleared_total() == 0 && !En[0].Answered,
          "only the short entry's count");

    Case = "function: an endpoint refused after the clearing";
    sel_begin(Cfg);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x7;
    sel_entry(0, 0, 0, 0);
    sel_entry(2, 0, 1, 0);
    sel_entry(1, 0, 1, 0);
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(Sel.Validated && En[1].Cleared == 1 && En[2].Cleared == 1 && En[0].Cleared == 0,
          "every validated entry's handles cleared");
    CHECK(En[0].Answered && En[1].Answered && !En[2].Answered,
          "the entries reached answered, the failing one's included, not the later");
    CHECK(En[1].PipesAnswered == 0 && En[2].PipesAnswered == 0, "no pipe answered");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_NONE, "no handle");

    Case = "function: unconfigure";
    Reqs = 0;
    Dev.Alternate[0] = 1;
    sel_begin(NULL);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x1;
    held = 0x1;
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS && Sel.Handle == XHCI_CFG_HANDLE_NULL,
          "unconfigured, the handle NULL");
    CHECK(Reqs == 1 && Req[0].Request == 11 && Req[0].Value == 0 && Req[0].Index == 0,
          "SET_INTERFACE(0, 0) for the interface left at 1");
    CHECK(held == 0 && Dev.Alternate[0] == 0, "nothing owed");

    Case = "function: success";
    Reqs = 0;
    sel_begin(Cfg);
    Sel.Function = 1;
    Sel.InterfaceMask = 0x1;
    Sel.FirstInterface = 0;
    sel_entry(0, 1, 0, 0);
    held = 0x1;
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS && Sel.Handle == XHCI_CFG_HANDLE_SET, "selected");
    CHECK(En[0].Answered && En[0].Class == 9, "answered");
    CHECK(Reqs == 1 && Req[0].Request == 11 && Req[0].Value == 1, "SET_INTERFACE for the change");
    CHECK(held == 0, "the interface it named no longer held");
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
}

/* ---- Selections that open pipes ------------------------------------- */

/* Interface 0: bulk IN 0x81 (DCI 3) and bulk OUT 0x02 (DCI 4); interface
 * 1 at alternate 0 with no endpoint, at alternate 1 interrupt IN 0x83
 * (DCI 7), 64 bytes, bInterval 4. */
static void open_config(void)
{
    cfg_begin(1);
    cfg_iface(0, 0, 2, 8);
    cfg_ep(0x81, 2, 512, 0);
    cfg_ep(0x02, 2, 512, 0);
    cfg_iface(1, 0, 0, 3);
    cfg_iface(1, 1, 1, 3);
    cfg_ep(0x83, 3, 64, 4);
    cfg_end();
}

/* A carrier's pipe answers as a reused URB would hold them: every field
 * set, so that a field the core does not answer is seen unchanged. */
#define OLD_HANDLE ((PVOID)&HostToken)
static void pa_old(void)
{
    ULONG i;

    for (i = 0; i < sizeof(Pa) / sizeof(Pa[0]); i++) {
        Pa[i].MaxPacketSize = 7;
        Pa[i].Address = 0x7F;
        Pa[i].Interval = 9;
        Pa[i].Type = 1;
        Pa[i].Handle = OLD_HANDLE;
    }
}

static ULONG pa_is_old(ULONG i)
{
    return Pa[i].MaxPacketSize == 7 && Pa[i].Address == 0x7F &&
           Pa[i].Interval == 9 && Pa[i].Type == 1 && Pa[i].Handle == OLD_HANDLE;
}

static ULONG pa_is(ULONG i, ULONG address, ULONG maxPacket, ULONG interval,
                   ULONG type, PVOID handle)
{
    return Pa[i].Address == address && Pa[i].MaxPacketSize == maxPacket &&
           Pa[i].Interval == interval && Pa[i].Type == type &&
           Pa[i].Handle == handle;
}

static ULONG dev_pipes_open(void)
{
    ULONG dci, n = 0;

    for (dci = 0; dci < 32; dci++)
        if (Dev.Pipes[dci] != NULL)
            n++;
    return n;
}

#define E1 XHCI_PIPE_MAX_ENDPOINTS      /* the second entry's first pipe */

static void case_once_open(void)
{
    LONG usbd;

    Case = "once open: success";
    reset_fake();
    open_reset();
    open_config();
    sel_begin(Cfg);
    pa_old();
    sel_entry(0, 0, 2, 0);
    sel_entry(1, 1, 1, 0);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_DONE, "outcome done (record 0071, section 3.0)");
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS, "selected");
    CHECK(Commands == 1 && CommandType == XHCI_TRB_TYPE_CONFIGURE_EP && !CommandDc,
          "one Configure Endpoint, no deconfigure");
    CHECK(LastAdd == ((1UL << 0) | (1UL << 3) | (1UL << 4) | (1UL << 7)) && LastDrop == 0,
          "its Add flags the slot and DCIs 3, 4 and 7");
    CHECK(Dev.Pipes[3] != NULL && Dev.Pipes[4] != NULL && Dev.Pipes[7] != NULL &&
          dev_pipes_open() == 3, "three pipes published");
    CHECK(En[0].Answered && En[0].NumberOfPipes == 2 && En[0].PipesAnswered == 2,
          "entry 0's outputs and both pipes answered");
    CHECK(pa_is(0, 0x81, 512, 0, XHCI_PIPE_XFER_BULK, Dev.Pipes[3]), "0x81's answer and handle");
    CHECK(pa_is(1, 0x02, 512, 0, XHCI_PIPE_XFER_BULK, Dev.Pipes[4]), "0x02's answer and handle");
    CHECK(En[1].Answered && En[1].PipesAnswered == 1 &&
          pa_is(E1, 0x83, 64, 4, XHCI_PIPE_XFER_INTERRUPT, Dev.Pipes[7]),
          "entry 1's pipe at its alternate");
    CHECK(pa_is_old(2) && pa_is_old(E1 + 1), "the pipe entries past the endpoints left");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_SET && cleared_total() == 0, "the handle marked, nothing cleared");
    CHECK(Reqs == 2 && Req[0].Request == 9 && Req[1].Request == 11 && Req[1].Value == 1 &&
          Req[1].Index == 1, "SET_CONFIGURATION, then SET_INTERFACE(1, 1)");
    CHECK(PoolTakes == 3 && PoolHeld != 0 && StageOpens == 3 && HostInits == 3,
          "each pipe's ring, staging and host part");

    Case = "once open: the unconfigure closes them";
    sel_begin(NULL);
    Reqs = 0;
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_DONE, "outcome done (record 0071, section 3.0)");
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS && dev_pipes_open() == 0, "unconfigured, no pipe");
    CHECK(Commands == 1, "the contexts read Disabled: no drop command");
    CHECK(Drains == 3 && PipeWaits == 3 && StageCloses == 3, "each drained, waited out, unstaged");
    CHECK(PoolHeld == 0 && PoolGives == 3 && PoolBadGives == 0, "every ring given back");

    Case = "once open: an endpoint refused inside an entry";
    reset_fake();
    open_reset();
    cfg_begin(1);
    cfg_iface(0, 0, 2, 8);
    cfg_ep(0x81, 2, 512, 0);
    cfg_ep(0x02, 2, 0, 0);
    cfg_iface(1, 0, 0, 3);
    cfg_iface(1, 1, 1, 3);
    cfg_ep(0x83, 3, 64, 4);
    cfg_end();
    sel_begin(Cfg);
    pa_old();
    sel_entry(1, 1, 1, 0);
    sel_entry(0, 0, 2, 0);
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(En[0].Answered && En[0].PipesAnswered == 1 && Pa[0].Address == 0x83 &&
          Pa[0].Handle != NULL && Pa[0].Handle != OLD_HANDLE, "the earlier entry's pipe answered");
    CHECK(En[1].Answered && En[1].PipesAnswered == 1 && Pa[E1].Address == 0x81 &&
          Pa[E1].Handle != NULL && Pa[E1].Handle != OLD_HANDLE,
          "this entry's outputs and its pipe opened before the refusal");
    CHECK(pa_is_old(E1 + 1), "the refused endpoint's entry not written");
    CHECK(Sel.Stopped == 1 && Sel.Handle == XHCI_CFG_HANDLE_NONE, "stopped at it, no handle");
    CHECK(Commands == 0 && Reqs == 0, "no Configure Endpoint, nothing sent");
    CHECK(PoolTakes == 2 && PoolHeld == 0 && PoolBadGives == 0 && dev_pipes_open() == 0,
          "both pipes freed, never published");

    Case = "once open: a pipe's ring refused";
    reset_fake();
    open_reset();
    open_config();
    sel_begin(Cfg);
    pa_old();
    sel_entry(0, 0, 2, 0);
    PoolFailAt = 2;
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_NO_MEMORY, "NO_MEMORY");
    CHECK(En[0].Answered && En[0].PipesAnswered == 1 &&
          pa_is(0, 0x81, 512, 0, XHCI_PIPE_XFER_BULK, Pa[0].Handle) && Pa[0].Handle != OLD_HANDLE,
          "the outputs and the pipe opened before it answered");
    CHECK(pa_is_old(1), "the failed pipe's entry not written");
    CHECK(Sel.Stopped == 0 && Sel.Handle == XHCI_CFG_HANDLE_NONE && Commands == 0 && Reqs == 0,
          "stopped, nothing issued or sent");
    CHECK(PoolHeld == 0 && PoolBadGives == 0 && dev_pipes_open() == 0, "the opened pipe freed");

    Case = "once open: Configure Endpoint refused";
    reset_fake();
    open_reset();
    open_config();
    sel_begin(Cfg);
    pa_old();
    sel_entry(0, 0, 2, 0);
    CommandCode = XHCI_CC_RESOURCE_ERROR;
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_CLEARED, "outcome cleared (record 0071, section 3.0)");
    CHECK(usbd == (LONG)XhciPipeConfigureUsbdStatus(XHCI_CC_RESOURCE_ERROR) &&
          usbd != XHCI_USBD_STATUS_SUCCESS, "the command's status");
    CHECK(Commands == 1 && Reqs == 0, "the command issued, SET_CONFIGURATION not sent");
    CHECK(En[0].Answered && En[0].PipesAnswered == 2 && Pa[0].Handle != NULL &&
          Pa[0].Handle != OLD_HANDLE && Pa[1].Handle != NULL && Pa[1].Handle != OLD_HANDLE,
          "the answers stay, the rolled-back pipes' handles included");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_NONE && cleared_total() == 0, "no handle, nothing cleared");
    CHECK(PoolHeld == 0 && PoolBadGives == 0 && dev_pipes_open() == 0 && Dev.Selected == NULL,
          "the pipes freed, the copy freed");

    /* A command issued and never answered (completion code 0): its rings
     * kept for the reset the timeout asked, the outcome unsettled (record
     * 0071, section 3.0). */
    Case = "once open: Configure Endpoint never answered";
    reset_fake();
    open_reset();
    open_config();
    sel_begin(Cfg);
    sel_entry(0, 0, 2, 0);
    CommandCode = 0;
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_UNSETTLED, "outcome unsettled (record 0071, section 3.0)");
    CHECK(usbd != XHCI_USBD_STATUS_SUCCESS && Commands == 1 && Reqs == 0,
          "fails after the command, nothing sent");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_NONE, "no handle");

    Case = "once open: SET_CONFIGURATION refused after the command";
    reset_fake();
    open_reset();
    open_config();
    sel_begin(Cfg);
    pa_old();
    sel_entry(0, 0, 2, 0);
    ControlFailAt = 1;
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_UNSETTLED, "outcome unsettled (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INTERNAL_HC_ERROR, "fails");
    CHECK(Commands == 1 && Reqs == 1 && Req[0].Request == 9, "the command, then SET_CONFIGURATION");
    CHECK(En[0].PipesAnswered == 2 && Pa[0].Handle != NULL && Pa[0].Handle != OLD_HANDLE &&
          Pa[1].Handle != NULL && Pa[1].Handle != OLD_HANDLE, "the answers stay");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_NONE, "no handle");
    CHECK(Drains == 2 && PipeWaits == 2 && PoolHeld == 0 && dev_pipes_open() == 0,
          "taken back down by the deconfigure: drained, waited out, freed");

    Case = "once open: SET_INTERFACE refused after SET_CONFIGURATION";
    reset_fake();
    open_reset();
    open_config();
    sel_begin(Cfg);
    pa_old();
    sel_entry(0, 0, 2, 0);
    sel_entry(1, 1, 1, 0);
    ControlFailAt = 2;
    usbd = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_UNSETTLED, "outcome unsettled (record 0071, section 3.0)");
    CHECK(usbd == HCD_USBD_INTERNAL_HC_ERROR, "fails");
    CHECK(Reqs == 2 && Req[1].Request == 11, "SET_CONFIGURATION, then SET_INTERFACE");
    CHECK(En[0].PipesAnswered == 2 && En[1].PipesAnswered == 1 && Pa[E1].Handle != NULL &&
          Pa[E1].Handle != OLD_HANDLE, "the answers stay");
    CHECK(Sel.Handle == XHCI_CFG_HANDLE_NONE && Dev.ConfigValue == 0, "no handle, not configured");
    CHECK(Drains == 3 && PoolHeld == 0 && dev_pipes_open() == 0, "every pipe taken back down");
}

static void case_iface_open(void)
{
    LONG usbd;
    PHCD_PIPE first;

    Case = "iface open: success";
    reset_fake();
    open_reset();
    open_config();
    dev_selected(1);
    sel_begin(NULL);
    pa_old();
    sel_entry(1, 1, 2, 0);
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_DONE, "outcome done (record 0071, section 3.0)");
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS, "selected");
    CHECK(En[0].Cleared == 1, "the descriptor's one endpoint's handle cleared");
    CHECK(En[0].Answered && En[0].Class == 3 && En[0].NumberOfPipes == 1 && En[0].PipesAnswered == 1,
          "the interface's outputs and its pipe answered");
    CHECK(Dev.Pipes[7] != NULL && pa_is(0, 0x83, 64, 4, XHCI_PIPE_XFER_INTERRUPT, Dev.Pipes[7]),
          "the pipe's answer and handle");
    CHECK(pa_is_old(1), "the entry past the endpoint count left");
    CHECK(Commands == 1 && (LastAdd & (1UL << 7)) != 0 && LastDrop == 0, "one Configure Endpoint adding DCI 7");
    CHECK(Reqs == 1 && Req[0].Request == 11 && Req[0].Value == 1 && Req[0].Index == 1,
          "SET_INTERFACE(1, 1)");
    CHECK(Dev.Alternate[1] == 1, "the alternate kept");
    first = Dev.Pipes[7];

    Case = "iface open: Configure Endpoint refused, the old pipe put back";
    sel_begin(NULL);
    pa_old();
    sel_entry(1, 1, 1, 0);
    Reqs = 0;
    CommandCode = XHCI_CC_RESOURCE_ERROR;
    usbd = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    CHECK(Sel.Outcome == XHCI_CFG_OUT_ROLLEDBACK, "outcome rolledback (record 0071, section 3.0)");
    CHECK(usbd != XHCI_USBD_STATUS_SUCCESS, "fails");
    CHECK(Sel.Validated && En[0].Cleared == 1, "the handle cleared");
    CHECK(!En[0].Answered && En[0].PipesAnswered == 0, "no interface output, no pipe answered");
    CHECK(Dev.Pipes[7] == first && Dev.Alternate[1] == 1 && Resumes == 1,
          "the old pipe and alternate put back, its pause given back");
    CHECK(Reqs == 0, "no SET_INTERFACE");
    CHECK(PoolTakes == 2 && PoolGives == 1 && PoolBadGives == 0, "the new pipe's ring given back");
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
}

static void case_function_open(void)
{
    LONG usbd;
    ULONG held;

    Case = "function open: success";
    reset_fake();
    open_reset();
    open_config();
    dev_selected(1);
    Dev.Split = 1;
    sel_begin(Cfg);
    pa_old();
    Sel.Function = 1;
    Sel.InterfaceMask = 0x3;
    sel_entry(0, 0, 2, 0);
    sel_entry(1, 1, 1, 0);
    held = 0x3;
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS && Sel.Handle == XHCI_CFG_HANDLE_SET, "selected");
    CHECK(En[0].Cleared == 2 && En[1].Cleared == 1, "every validated entry's handles cleared");
    CHECK(En[0].PipesAnswered == 2 && En[1].PipesAnswered == 1 && En[0].Answered && En[1].Answered,
          "every entry's outputs and pipes answered");
    CHECK(pa_is(0, 0x81, 512, 0, XHCI_PIPE_XFER_BULK, Dev.Pipes[3]) &&
          pa_is(1, 0x02, 512, 0, XHCI_PIPE_XFER_BULK, Dev.Pipes[4]) &&
          pa_is(E1, 0x83, 64, 4, XHCI_PIPE_XFER_INTERRUPT, Dev.Pipes[7]),
          "each pipe's answer and handle");
    CHECK(Commands == 1 && dev_pipes_open() == 3 && held == 0, "one command, published, nothing held");

    Case = "function open: Configure Endpoint refused";
    reset_fake();
    open_reset();
    open_config();
    dev_selected(1);
    Dev.Split = 1;
    sel_begin(Cfg);
    pa_old();
    Sel.Function = 1;
    Sel.InterfaceMask = 0x3;
    sel_entry(0, 0, 2, 0);
    sel_entry(1, 1, 1, 0);
    held = 0;
    CommandCode = XHCI_CC_RESOURCE_ERROR;
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == HCD_USBD_INTERNAL_HC_ERROR && Sel.Handle == XHCI_CFG_HANDLE_NONE, "fails, no handle");
    CHECK(En[0].Cleared == 2 && En[1].Cleared == 1, "the clearing stays");
    CHECK(En[0].Answered && En[1].Answered, "every entry's interface outputs answered");
    CHECK(En[0].PipesAnswered == 0 && En[1].PipesAnswered == 0, "no pipe answered");
    CHECK(Commands == 1 && Reqs == 0 && dev_pipes_open() == 0, "nothing published or sent");
    CHECK(PoolTakes == 3 && PoolHeld == 0 && PoolBadGives == 0, "the new pipes' rings given back");
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
}

/* ---- The composite record's descriptor ------------------------------ */

static void case_comp(void)
{
    UCHAR rec[64];
    ULONG recLen;
    XHCI_PIPE_EP ep;
    ULONG from;
    ULONG answer;

    Case = "composite descriptor";
    reset_fake();
    cfg_begin(1);
    cfg_iface(0, 0, 1, 3);
    cfg_ep(0x81, 3, 8, 10);
    cfg_end();
    dev_selected(1);
    memcpy(rec, Cfg, CfgLen);
    recLen = CfgLen;
    rec[9 + 9 + 6] = 4;
    answer = hcdCfgFunctionEndpoint(&Core, &Dev, NULL, rec, recLen, 18, 0, 0, &ep, &from);
    CHECK(answer == XHCI_PIPE_OK && from == 1 && ep.BInterval == 4, "the record's interval");
    answer = hcdCfgFunctionEndpoint(&Core, &Dev, NULL, NULL, 0, 18, 0, 0, &ep, &from);
    CHECK(answer == XHCI_PIPE_OK && from == 0 && ep.BInterval == 10, "the device's, no record");
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
}

/* ---- The service, the stop's wait, the pipe's waiting, the streams --- */

static void case_service(void)
{
    HCD_CFG_STOP stop;

    Case = "service";
    reset_fake();
    Core.SlotDevice[1] = &Dev;
    XhciCfgService(&Core);
    CHECK(LinkAsks == 1 && SlowRuns == 1, "the releases walked, the slow queue asked once");
    CHECK(LinkAskSeq < SlowRunSeq, "the releases first");
    CHECK(WrongHost == 0, "the host's handle");
    Core.SlotDevice[1] = NULL;

    Case = "stop wait";
    reset_fake();
    stop.Hc = &Core;
    stop.Dev = &Dev;
    stop.Dci = 3;
    hcdCfgStopWait(&stop);
    CHECK(Sleeps == 1 && SleepMs == 1 && WrongHost == 0, "RdcuSvcSleep(host, 1)");
}

/* A split device whose function (interfaces 0 and 1, interface 1 at its
 * alternate 1) has its three pipes open, the release of both interfaces
 * owed, as a REMOVE of its PDO leaves it (HcdCfgReleaseFunction). */
static void release_setup(void)
{
    LONG usbd;
    ULONG held;

    reset_fake();
    race_reset();
    open_reset();
    open_config();
    dev_selected(1);
    Dev.Split = 1;
    sel_begin(Cfg);
    pa_old();
    Sel.Function = 1;
    Sel.InterfaceMask = 0x3;
    sel_entry(0, 0, 2, 0);
    sel_entry(1, 1, 1, 0);
    held = 0x3;
    usbd = hcdCfgSelectFunction(&Core, &Dev, &Sel, &held);
    CHECK(usbd == XHCI_USBD_STATUS_SUCCESS && dev_pipes_open() == 3 && Dev.Alternate[1] == 1,
          "the function's three pipes open, interface 1 at alternate 1");
    RacePipe[3] = Dev.Pipes[3];
    RacePipe[4] = Dev.Pipes[4];
    RacePipe[7] = Dev.Pipes[7];
    RaceDci = 3;
    Commands = 0;
    Reqs = 0;
    Core.SlotDevice[1] = &Dev;
    Dev.FuncRelease = 0x3;
}

/*
 * The core's own release of a function (hcdCfgReleases, from the service)
 * against the host's request path (record 0065, section 14): a submit
 * landing while the thread waits on the release's Configure Endpoint and a
 * cancel landing while it sends the SET_INTERFACE, both naming a pipe of
 * the function the release frees. Inside the host's hold of the device
 * each is held, no pipe is freed while one could be admitted, and the held
 * call made at the Leave finds its pipe gone; the hold is entered and left
 * once, before the slow queue, with no lock held. A refused release is
 * held the same way and stays owed; a pass with nothing owed holds nothing.
 */
static void case_release_gate(void)
{
    Case = "release gate: the release inside the host's hold";
    release_setup();
    RaceArmed = 1;
    XhciCfgService(&Core);
    RaceArmed = 0;
    CHECK(Commands == 1 && Reqs == 1 && Req[0].Request == 11 && Req[0].Value == 0 &&
          Req[0].Index == 1, "one Configure Endpoint, SET_INTERFACE(1, 0)");
    CHECK(dev_pipes_open() == 0 && RaceFreed == 3 && Dev.FuncRelease == 0,
          "the three pipes freed, nothing owed");
    CHECK(GateEnters == 1 && GateLeaves == 1 && GateFaults == 0 && !GateClosed,
          "one hold of the device, entered and left with no lock held");
    CHECK(GateEnterSeq != 0 && GateEnterSeq < GateLeaveSeq && GateLeaveSeq < SlowRunSeq,
          "held around the release, let go before the slow queue");
    CHECK(RaceCalls == 2 && RaceAdmitted == 0 && RaceHeld == 2,
          "the overlapping submit and cancel held, neither admitted");
    CHECK(RaceFreedOpen == 0, "no pipe freed while a request path's call could name it");
    CHECK(RaceHeldRefused == 1, "the held calls, made at the Leave, find their pipe gone");

    Case = "release gate: nothing owed holds nothing";
    GateEnters = GateLeaves = 0;
    XhciCfgService(&Core);
    CHECK(GateEnters == 0 && GateLeaves == 0 && SlowRuns == 2, "no hold, the slow queue asked");
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
    Core.SlotDevice[1] = NULL;

    Case = "release gate: a refused release held and owed again";
    release_setup();
    CommandCode = XHCI_CC_RESOURCE_ERROR;
    RaceArmed = 1;
    XhciCfgService(&Core);
    RaceArmed = 0;
    CHECK(Commands == 1 && GateEnters == 1 && GateLeaves == 1 && GateFaults == 0 && !GateClosed,
          "the refused command inside one hold");
    CHECK(RaceAdmitted == 0 && RaceHeld == RaceCalls && RaceCalls >= 1, "the overlapping call held");
    CHECK(Dev.FuncRelease == 0x3, "both interfaces owed to the next pass");
    CHECK(RaceFreedOpen == 0, "nothing freed while the gate was open");
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
    Core.SlotDevice[1] = NULL;
}

static void case_pipe(void)
{
    static HCD_PIPE pipe;
    RDCU_STREAMS_REQUEST rq;
    ULONG answer;

    Case = "pipe waiting";
    reset_fake();
    memset(&pipe, 0, sizeof(pipe));
    pipe.Queue = &pipe.OwnQueue;
    InitializeListHead(&pipe.Held);
    Waiting = 0;
    CHECK(hcdCfgPipeBusyOne(&pipe) == 0 && WaitingAsks == 1, "idle when none waits");
    Waiting = 1;
    CHECK(hcdCfgPipeBusyOne(&pipe) != 0, "busy when the host's requests wait");

    Case = "streams speed class";
    reset_fake();
    cfg_begin(1);
    cfg_iface(0, 0, 1, 8);
    cfg_ep(0x81, 2, 1024, 0);
    cfg_end();
    dev_selected(1);
    memset(&pipe, 0, sizeof(pipe));
    pipe.TransferType = XHCI_PIPE_XFER_BULK;
    pipe.EndpointAddress = 0x81;
    pipe.Interface = 0;
    memset(&rq, 0, sizeof(rq));
    rq.StreamsRequested = 4;
    answer = hcdCfgStreamsOpen(&Core, &Dev, &pipe, XHCI_SPEED_HIGH, &rq, 0);
    CHECK(answer == RDCU_STREAMS_NO_ENDPOINT && Exponents == 0,
          "below SuperSpeed refused, the companion not read");
    answer = hcdCfgStreamsOpen(&Core, &Dev, &pipe, XHCI_SPEED_SUPER, &rq, 0);
    CHECK(Exponents == 1, "at SuperSpeed the companion read");
    GrantProbe = 1;
    GrantCalls = 0;
    answer = hcdCfgStreamsOpen(&Core, &Dev, &pipe, XHCI_SPEED_SUPER, &rq, 1);
    CHECK(answer == RDCU_STREAMS_INVALID_REQUEST && GrantCalls == 1,
          "short exact grant refused before allocation or pause");
    CHECK(RestStrayCalls == 0 && pipe.Streams == NULL && !pipe.Paused,
          "grant refusal makes no allocation, pause or hardware call");
    GrantProbe = 0;
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
}

/* The replay's end with a kept storage device's serial (hcdCfgReplayResume;
 * record 0050's pair 6, as record 0061, section 12 amends it): the
 * contract's serial hold taken with no lock held, by the host's handle and
 * the device's host part; with no twin the pipes unpaused under the
 * controller lock inside the hold, the unhold after the lock is let go,
 * then the release; with a twin the unhold at once, 0, nothing unpaused. */
static void case_replay(void)
{
    static UCHAR part[16];
    PHCD_PIPE add[32];
    ULONG i;
    ULONG r;

    for (i = 0; i < 32; i++)
        add[i] = NULL;

    Case = "replay, no twin";
    reset_fake();
    Dev.Host = (struct _HCD_DEVICE_HOST *)(PVOID)part;
    LockDepth = LockFaults = 0;
    RsCount = RsHeld = RsFaults = 0;
    RsUnique = RDCU_TRUE;
    r = hcdCfgReplayResume(&Core, &Dev, add, 1);
    CHECK(r == 1, "resumed");
    CHECK(RsCount == 4 && RsOrder[0] == RS_HOLD && RsOrder[1] == RS_UNPAUSE &&
              RsOrder[2] == RS_UNHOLD && RsOrder[3] == RS_RELEASE,
          "hold, unpause inside it, unhold, release");
    CHECK(RsFaults == 0 && RsHeld == 0 && LockFaults == 0 && LockDepth == 0,
          "the hold outside the controller lock, the lock inside the hold");
    CHECK(WrongHost == 0, "the host's handle");

    Case = "replay, a twin present";
    reset_fake();
    Dev.Host = (struct _HCD_DEVICE_HOST *)(PVOID)part;
    LockDepth = LockFaults = 0;
    RsCount = RsHeld = RsFaults = 0;
    RsUnique = RDCU_FALSE;
    r = hcdCfgReplayResume(&Core, &Dev, add, 1);
    CHECK(r == 0, "kept paused");
    CHECK(RsCount == 2 && RsOrder[0] == RS_HOLD && RsOrder[1] == RS_UNHOLD,
          "held and given back, nothing unpaused or released");
    CHECK(RsFaults == 0 && RsHeld == 0 && LockDepth == 0, "balanced, unlocked");
    Dev.Host = NULL;
}

int main(void)
{
    case_once();
    case_iface();
    case_function();
    case_once_open();
    case_iface_open();
    case_function_open();
    Case = "open";
    CHECK(CommonBad == 0, "no context or ring outside the common buffer");
    case_comp();
    case_service();
    case_release_gate();
    case_pipe();
    case_replay();
    Case = "stray";
    CHECK(RestStrayCalls == 0, "no call the suite does not drive");
    if (RestStrayCalls != 0)
        printf("  stray calls %lu, last %s\n", RestStrayCalls, RestStrayLast);
    CHECK(WrongHost == 0, "no wrong handle");
    if (Fails == 0)
        printf("test_xhci_cfgctl: all passed\n");
    return Fails == 0 ? 0 : 1;
}
