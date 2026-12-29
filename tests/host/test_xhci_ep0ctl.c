/*
 * test_xhci_ep0ctl.c - host test of the xHCI core's command and endpoint 0
 * layer (design record 0050, section 5, pair 2: src/xhci/xhci_enumctl.c,
 * moved from rdc-usb-windows's rdcu_hcd_enum.c), on a fake host with a
 * scripted clock, scripted completions and counting stubs:
 *
 * - a command's completion; its timeout's wait as slices of
 *   XHCI_ENUM_BUSY_SLICE_MS on the contract's event wait, due at, not
 *   before, the latched command timeout (XhciCommandTimeoutMs, not the
 *   constant 5,000 ms), then one zero-time look, a completion signalled at
 *   that look taken and not a timeout; the same on a clock that moves in
 *   16 ms steps and across the clock's wrap; a cancelled wait read as not
 *   signalled;
 * - the busy engine waited out: the drain asked of the host by its handle,
 *   a slice waited, the command submitted again;
 * - the wait where the new handling applies: its first phase the latched
 *   timeout, the verdict's phase HCD_COMMAND_VERDICT_MS after it, given up
 *   at their sum; the absolute bound from the clock read before the
 *   doorbell;
 * - admission: a left command's debt (HCD_CMD_LEFT, nothing submitted, the
 *   device marked), an Enable Slot refused under it and under the hold
 *   (HCD_CMD_NOT_ADMITTED), a command admitted when the debt is clear;
 * - the control transfer's five outcomes (done, stalled, failed, not sent,
 *   abandoned) from scripted completions, the request as built, the
 *   scratch's device address in its list, each wait a slice of
 *   HCD_WAIT_SLICE_MS; the door's withdrawal at its deadline (no reset)
 *   against the others' recovery (the reset asked, the scratch tainted);
 *   an OUT request with data refused before anything is sent, an OUT
 *   request with none sent; endpoint 0's quiet wait in 1 ms sleeps, due at
 *   HCD_TRANSFER_WAIT_MS;
 * - the presence word: each of its four readers (hcdEp0Removed,
 *   hcdEp0Late, HcdEnumFailAlone, hcdCreateLate) with Presented 0 and 1, a
 *   PDO group set in both, and the host's part of the record (dev->Host)
 *   null, so a read of the host's PDO would fault;
 * - a device cycle asked by the device's mark (CycleMark), read by the
 *   moved file's own hcdCycleResolve since record 0050's pair 4: a mark
 *   standing at the transfer's start, one made as endpoint 0 is paused and
 *   one made during the transfer's wait, each abandoning the transfer;
 * - the record's host part: HcdDeviceHostBytes asked once, the record and
 *   its host part allocated and zeroed together, Host after the record,
 *   Controller the host's handle; Address Device followed by one sleep of
 *   HCD_SETADDRESS_MS;
 * - the resume keep restore's link and reset bounds, identity checks,
 *   final port observation and slot quarantine after failed teardown.
 *
 * xhci_enumctl.c is built in this unit (XHCI_ENUMCTL_C_PATH names it, so
 * that an altered copy can be built in its place), with the real deadlines
 * (xhci_core.c), TRB builders and ring (xhci_ring.c), busy step
 * (xhci_enum.c), tolerance rules (xhci_tol.c) and waiter's bound
 * (xhci_timers.c), link rules (xhci_link.c) and PORTSC encodings
 * (xhci_port.c) linked; every other call it makes is a stub here, or,
 * for the rest of the enumeration (pair 4) that this suite does not drive,
 * in tests/host/ep0ctl_rest.c, each counting a stray call.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_ENUMCTL_C_PATH
#define XHCI_ENUMCTL_C_PATH "../../src/xhci/xhci_enumctl.c"
#endif
#include XHCI_ENUMCTL_C_PATH
#include "../../src/xhci/xhci_func.h"

static int Fails;
static int Checks;
/* ep0ctl_rest.c's counts of the calls this suite does not drive */
extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host ------------------------------------------------- */

static XHCI_CORE Core;
static int HostToken;
#define HOST ((struct _HCD_CONTROLLER *)&HostToken)
#define RHOST ((RDCU_HOST *)&HostToken)

static HCD_USB_DEVICE Dev;
static volatile ULONG Common[0x4000 / 4];
static XHCI_TRB Ep0Trbs[64];
static int WrongHost;
static ULONG LockDepth;

/* The port model raises reset completion and change bits independently of
 * the driver's acknowledgements. */
static ULONG RestoreTest, Portsc, ResetAt, ResetDelay, ResetBit;
static ULONG Acked, ReplayCalls, FinalPortsc, RankAfterAddress;
static ULONG ConnectAt, DisconnectAt, PortAfterReset, RestoreSpeed;
static ULONG WithdrawPending, WithdrawReads, ReleasedRef;
static ULONG SuspGone, SuspSamples;
static ULONG LocalResume, LocalQuiet, LocalSettle, RetainedOwner, LoggedWhy;
static HCD_USB_DEVICE Sibling;
static HCD_PIPE KeptPool, KeptDeep;
static ULONG ResetKeep;
static UCHAR RestoreDescriptor[18];
static UCHAR SavedConfig[] = { 9, HCD_DESC_CONFIGURATION, 9, 0, 0, 1, 0, 128, 50 };
static UCHAR RestoreConfig[sizeof(SavedConfig)];

/* The clock: real milliseconds, read in steps of Tick from Base. */
static ULONG Real, Base, Tick;
static ULONG Frozen, ClockReadsLeft, RemarkOnClock;
static ULONG ClockReadsPerTick, ClockLooks, StallUs;
static ULONG MarkOnPause;       /* endpoint 0's pause marks a cycle */
static ULONG MarkAtClockAfterClear; /* the clock's next read after the queue
                                     * empties marks a cycle */
static ULONG MarkArmed;

RDCU_U32 RdcuSvcClockMs(void)
{
    if (MarkArmed) {
        MarkArmed = 0;
        Dev.CycleMark.Refused = 1;
    }
    if (RemarkOnClock) {
        Dev.CycleMark.HaltDcis = 2;
    }
    if (Frozen) {
        if (ClockReadsLeft-- == 0) {
            fprintf(stderr, "%s: frozen clock retry limit exceeded\n", Case);
            exit(1);
        }
        return Base;
    }
    if (ClockReadsPerTick != 0)
        return Base + ClockLooks++ / ClockReadsPerTick;
    if (Tick <= 1)
        return Real;
    return Base + ((Real - Base) / Tick) * Tick;
}

/* Context: any, including under the fake controller lock. */
void RdcuSvcStall(RDCU_U32 us)
{
    StallUs += us;
    Real += StallUs / 1000UL;
    StallUs %= 1000UL;
}

/* The command engine's script. */
static ULONG CmdPending, CmdPa, CmdNext, CmdCode, CmdControl;
static ULONG ArmCmdRung;
static ULONG WaiterAborts;  /* aborts the work's own wait began */
static ULONG JoinAt;        /* the command wait in which the watchdog aborts */
static ULONG JoinLate;      /* that abort's rung not yet published */
static ULONG HeldEnd;       /* the clock as the standstill ends */
static ULONG RungMs;        /* the rung's interval, 0: the age bound's */
static ULONG CmdHeldAt;     /* the command wait that holds a standstill */
static ULONG HeldMs;        /* and its length */
static ULONG CmdNever;          /* no completion at any slice */
static ULONG CmdAtZero;         /* the completion seen first at a zero look */
static ULONG CmdAfter;          /* slices before the completion */
static ULONG CmdSlices;         /* slices waited for the current command */
static ULONG SubmitBusy;        /* submits answered busy, first */
static ULONG SubmitDelay;       /* ms after the clock read before the doorbell */
static ULONG Submits, LastType, SubmitAt;
static ULONG CmdTypes[32];
static ULONG CmdAnswerFor[64];  /* completion code by TRB type, 0: success */

/* The waits. */
static ULONG StepPerWait;       /* ms a timed-out wait advances; 0: its ms */
static ULONG WaitAnswer;        /* a timed-out wait's answer */
static ULONG SliceWaits, ZeroLooks, BadSlice, LastSlice;
static ULONG XferWaits, XferBadSlice;
static ULONG XferAfter;         /* xfer waits before the completion */
static ULONG XferNever, XferRemark;
static LONG XferStatus;
static ULONG XferBytes;
static ULONG XferMarkAt;        /* an xfer wait (1-based) that marks a cycle */
static ULONG Sleeps, SleepMs, SleepBad, SleepTotal;
static ULONG CancelWord, DelayCalls, DelayMs;

/* Counting stubs. */
static ULONG Drains, DrainPendings, IoDeferreds, IoGone, CfgGone, PipeInits,
    SuspInits, HostBytesAsked, HostBytes, Pauses, Resumes, Doorbells;
static ULONG Resets, LastWhy, CycleAlone, Cycles, ClearTts, AdoptSpeeds;
static ULONG PathPresent;
static ULONG Allocs, AllocBytes;
static ULONG QuietClearsAfter;  /* HcdIoDeferred calls before the queue empties */
static XHCI_CONTROL_REQUEST LastReq;
static ULONG LastSgPa;
static ULONG Submits0;
static UCHAR Pool[65536];
static UCHAR ConfigWindow[65536];
static ULONG ConfigDmaCalls, ConfigDmaRefused;
static UCHAR ConfigReply[8192], ConfigScratch[4096];
static ULONG ConfigReplyBytes, ConfigNote, ConfigAllocRefused;
static UCHAR OldConfig[9];
static ULONG OldConfigFrees, CandidateFrees;

static void reset_fake(void)
{
    memset((void *)&Core, 0, sizeof(Core));
    memset((void *)&Dev, 0, sizeof(Dev));
    memset((void *)Common, 0, sizeof(Common));
    memset(CmdAnswerFor, 0, sizeof(CmdAnswerFor));
    Core.Host = (PVOID)&HostToken;
    Core.Hc.StartEpoch = 1;
    Real = 1000;
    Base = 0;
    Tick = 1;
    Frozen = 0;
    ClockReadsPerTick = ClockLooks = StallUs = XferRemark = 0;
    RemarkOnClock = 0;
    CmdPending = CmdPa = CmdCode = CmdControl = 0;
    CmdNext = 0x10000;
    CmdNever = ArmCmdRung = CmdAtZero = CmdAfter = CmdSlices = 0;
    SubmitBusy = SubmitDelay = Submits = LastType = SubmitAt = 0;
    StepPerWait = 0;
    WaitAnswer = RDCU_WAIT_TIMED_OUT;
    SliceWaits = ZeroLooks = BadSlice = LastSlice = 0;
    XferWaits = XferBadSlice = XferAfter = XferNever = XferBytes = XferMarkAt = 0;
    XferStatus = XHCI_USBD_STATUS_SUCCESS;
    Sleeps = SleepMs = SleepBad = SleepTotal = 0;
    CancelWord = DelayCalls = DelayMs = 0;
    Drains = DrainPendings = IoDeferreds = IoGone = CfgGone = PipeInits = 0;
    SuspInits = HostBytesAsked = Pauses = Resumes = Doorbells = 0;
    HostBytes = 64;
    Resets = LastWhy = CycleAlone = Cycles = ClearTts = AdoptSpeeds = 0;
    PathPresent = 1;
    Allocs = AllocBytes = 0;
    ConfigDmaCalls = ConfigDmaRefused = 0;
    ConfigReplyBytes = ConfigNote = ConfigAllocRefused = 0;
    OldConfigFrees = CandidateFrees = 0;
    QuietClearsAfter = 0;
    MarkOnPause = MarkAtClockAfterClear = MarkArmed = 0;
    Submits0 = 0;
    memset(&LastReq, 0, sizeof(LastReq));
    LastSgPa = 0;
    WrongHost = 0;
    LockDepth = 0;
    RestoreTest = Portsc = ResetAt = ResetDelay = ResetBit = 0;
    Acked = ReplayCalls = FinalPortsc = RankAfterAddress = 0;
    ConnectAt = DisconnectAt = PortAfterReset = RestoreSpeed = 0;
    WithdrawPending = WithdrawReads = ReleasedRef = 0;
    SuspGone = SuspSamples = 0;
    LocalResume = LocalQuiet = LocalSettle = RetainedOwner = LoggedWhy = 0;
    ResetKeep = 0;
    memset(&Sibling, 0, sizeof(Sibling));
    Core.ScratchPa = 0x00123000UL;
    Core.Hc.CommandState = XHCI_CMD_STATE_IDLE;
    Core.Hc.Layout.Ep0RingTrbs = 16;
    Core.Hc.Layout.DeviceContextBytes = 0x400;
    Core.Hc.Layout.InputContextOffset = 0x1000;
    Core.Hc.Layout.InputContextBytes = 0x400;
    Core.Hc.Layout.DcbaaOffset = 0;

    /* One device on root port 1, slot 1, its default control ring. */
    Dev.SlotId = 1;
    Dev.Location = 1;
    Dev.Port = 1;
    Dev.Mps0 = 64;
    Dev.Host = NULL;    /* the host's part: never read by the core */
    Dev.Controller = HOST;
    (VOID)XhciRingInit(&Dev.Ep0, (volatile XHCI_TRB *)Ep0Trbs, 0x00200000UL, 64,
                       XHCI_RING_KIND_ENDPOINT);
    Core.Ports[0].Device = &Dev;
    Core.SlotDevice[1] = &Dev;
    /* endpoint 0's context reads Stopped */
    Common[0x100 / 4] = XHCI_EP_STATE_STOPPED;
}

/* ---- The contract's services --------------------------------------- */

static void host_is(RDCU_HOST *h)
{
    if (h != RHOST)
        WrongHost++;
}

void RdcuSvcEventReset(RDCU_HOST *host, RDCU_EVENT *ev)
{
    host_is(host);
    (void)ev;
}

void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    host_is(host);
    (void)ev;
}

static void cmd_complete(void)
{
    Core.CmdDonePA = CmdPa;
    Core.CmdDoneCode = CmdCode;
    Core.CmdDoneControl = CmdControl;
    CmdPending = 0;
    Core.Hc.CommandState = XHCI_CMD_STATE_IDLE;
}

static ULONG HeldAt;        /* the EP0 wait that holds a standstill of 10 s */
static ULONG HeldEach;      /* and each wait after it */

static ULONG timed_out(ULONG ms)
{
    Real += StepPerWait != 0 ? StepPerWait : ms;
    return WaitAnswer;
}

RDCU_U32 RdcuSvcEventWait(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 ms)
{
    host_is(host);
    if (RestoreTest)
        CHECK(LockDepth == 0, "restore waits outside the controller lock");
    if (ev == &Core.CmdDoneEvent) {
        if (ms == 0) {
            ZeroLooks++;
            if (CmdPending && CmdAtZero) {
                cmd_complete();
                return RDCU_WAIT_SIGNALLED;
            }
            return RDCU_WAIT_TIMED_OUT;
        }
        SliceWaits++;
        LastSlice = ms;
        if (CmdHeldAt != 0 && SliceWaits == CmdHeldAt)
            HeldEnd = Real += HeldMs;
        if (JoinAt != 0 && SliceWaits == JoinAt) {
            /* JoinLate: the standstill lies before the abort's own arm */
            Core.Hc.CommandState = XHCI_CMD_STATE_ABORTING;
            Core.Hc.CommandAbortOrigin = XHCI_ABORT_WATCHDOG;
            Core.Hc.CommandAbortAt = Real;
            if (!JoinLate) {
                Core.CmdRung.Phase = XHCI_CMD_PHASE_ABORT;
                Core.CmdRung.Deadline = Real + XHCI_COMMAND_ABORT_MS;
            }
        }
        if (ms > XHCI_ENUM_BUSY_SLICE_MS)
            BadSlice++;
        if (CmdPending && !CmdNever && !CmdAtZero && CmdSlices++ >= CmdAfter) {
            cmd_complete();
            return RDCU_WAIT_SIGNALLED;
        }
        return timed_out(ms);
    }
    if (ev == &Core.XferDoneEvent) {
        XferWaits++;
        if (HeldAt != 0 && (XferWaits == HeldAt || (HeldEach && XferWaits > HeldAt)))
            Real += 10000UL;
        if (XferRemark)
            RemarkOnClock = 1;
        if (ms != HCD_WAIT_SLICE_MS)
            XferBadSlice++;
        if (XferMarkAt != 0 && XferWaits == XferMarkAt) {
            Dev.CycleMark.Refused = 1;
            return RDCU_WAIT_SIGNALLED;
        }
        if (!XferNever && XferWaits > XferAfter) {
            Dev.Ep0Done = 1;
            Dev.Ep0Xfer.UsbdStatus = XferStatus;
            Dev.Ep0Xfer.BytesTransferred = XferBytes;
            if (RestoreTest || ConfigReplyBytes)
                XhciXferQueueInit(&Dev.Ep0Queue);
            return RDCU_WAIT_SIGNALLED;
        }
        if (ClockReadsPerTick != 0)
            return RDCU_WAIT_SIGNALLED;
        return timed_out(ms);
    }
    CHECK(0, "a wait on an event the layer does not own");
    return RDCU_WAIT_TIMED_OUT;
}

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    host_is(host);
    if (RestoreTest)
        CHECK(LockDepth == 0, "restore sleeps outside the controller lock");
    Sleeps++;
    SleepMs = ms;
    SleepTotal += ms;
    if (CancelWord != RDCU_CANCEL_NONE)
        return RDCU_WAIT_CANCELLED;
    Real += ms;
    return RDCU_WAIT_ELAPSED;
}

void HcdSuspDelay(RDCU_HOST *host, RDCU_U32 ms)
{
    host_is(host);
    CHECK(LockDepth == 0 && ms == 1, "the unlocked 1 ms delay seam");
    DelayCalls++;
    DelayMs += ms;
    Real += ms;
}

/* The deadlines' and the waiter's units' own calls. */
void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    ULONG i;

    Allocs++;
    AllocBytes = bytes;
    if (ConfigAllocRefused || bytes > sizeof(Pool))
        return NULL;
    for (i = 0; i < sizeof(Pool); i++)
        Pool[i] = 0xCC;
    return Pool;
}

void RdcuSvcMemFree(void *p)
{
    if (p == OldConfig) {
        OldConfigFrees++;
    }
    if (p == Pool) {
        CandidateFrees++;
    }
}

/* Work context, outside the controller lock. */
void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align,
                      RDCU_SIZE boundary, RDCU_DEVADDR *devaddr)
{
    CHECK((PVOID)host == Core.Host && LockDepth == 0, "DMA allocation in work context");
    CHECK(size == sizeof(ConfigWindow) && align == size && boundary == size,
          "entire 16-bit control stage fits one 64 KiB window");
    ConfigDmaCalls++;
    *devaddr = ConfigDmaRefused ? 0 : 0x00200000UL;
    return ConfigDmaRefused ? NULL : ConfigWindow;
}

RDCU_TOKEN HcdTimerLock(PVOID host)
{
    (void)host;
    return 0;
}

VOID HcdTimerUnlock(PVOID host, RDCU_TOKEN token)
{
    (void)host;
    (void)token;
}

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
}

/* ---- The core's other calls ----------------------------------------- */

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    LockDepth++;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    LockDepth--;
}

ULONG XhciCommandSubmit(PXHCI_EXTENSION ext, const XHCI_TRB *command,
                        ULONG *trbPA, ULONG armMode)
{
    ULONG type;

    (void)armMode;
    type = XHCI_TRB_GET_TYPE(command->Control);
    SubmitAt = RdcuSvcClockMs();
    Real += SubmitDelay;
    if (SubmitBusy != 0) {
        SubmitBusy--;
        return XHCI_CMD_BUSY;
    }
    if (Submits < 32)
        CmdTypes[Submits] = type;
    Submits++;
    LastType = type;
    CmdPa = CmdNext;
    CmdNext += 0x10;
    *trbPA = CmdPa;
    ext->CommandGeneration++;
    ext->CommandKey.Epoch = ext->StartEpoch;
    ext->CommandKey.Generation = ext->CommandGeneration;
    ext->CommandKey.PA = CmdPa;
    ext->CommandState = XHCI_CMD_STATE_PENDING;
    ext->CommandAbortOrigin = 0;
    if (ArmCmdRung) {
        Core.CmdRung.Valid = 1;
        Core.CmdRung.Epoch = ext->CommandKey.Epoch;
        Core.CmdRung.Generation = ext->CommandKey.Generation;
        Core.CmdRung.Phase = XHCI_CMD_PHASE_COMMAND;
        Core.CmdRung.Deadline = SubmitAt + (RungMs != 0 ? RungMs : XhciCommandAgeMs(ext));
    }
    CmdCode = CmdAnswerFor[type & 63] != 0 ? CmdAnswerFor[type & 63] : XHCI_CC_SUCCESS;
    CmdControl = 0x55;
    if (RestoreTest && type == XHCI_TRB_TYPE_ENABLE_SLOT) {
        CHECK(Acked == 1 && (Portsc & XHCI_PORTSC_CHANGE_MASK) == 0,
              "acknowledge old changes before enabling the slot");
        CmdControl = XHCI_TRB_SLOT_ID(1);
    }
    CmdPending = 1;
    CmdSlices = 0;
    return XHCI_CMD_OK;
}

/* Context: work; controller lock held. */
ULONG XhciCommandRecoveryOpenLocked(PXHCI_EXTENSION ext)
{
    return !ext->ControllerFailed;
}

ULONG XhciCommandKeyMatchesLocked(PXHCI_EXTENSION ext,
                                  const XHCI_COMMAND_KEY *key)
{
    return key->Epoch == ext->StartEpoch &&
           key->Generation == ext->CommandGeneration &&
           key->PA == ext->CommandKey.PA;
}

ULONG xhciCommandAbortRungLocked(PXHCI_EXTENSION ext,
                                const XHCI_COMMAND_KEY *key, ULONG origin)
{
    CHECK(LockDepth == 1 && XhciCommandKeyMatchesLocked(ext, key),
          "fallback abort keeps the submitted identity");
    if (ext->CommandState != XHCI_CMD_STATE_PENDING) {
        return 0;
    }
    WaiterAborts++;
    ext->CommandState = XHCI_CMD_STATE_ABORTING;
    ext->CommandAbortOrigin = origin;
    ext->CommandAbortAt = RdcuSvcClockMs();
    return 1;
}

static ULONG TimeoutMs = 3000;

ULONG XhciCommandTimeoutMs(PXHCI_EXTENSION ext)
{
    (void)ext;
    return TimeoutMs;
}

static ULONG AgeMs;

ULONG XhciCommandAgeMs(PXHCI_EXTENSION ext)
{
    (void)ext;
    return AgeMs != 0 ? AgeMs
                      : TimeoutMs + (XHCI_COMMAND_ABORT_WAITS + 1UL) * XHCI_COMMAND_ABORT_MS +
                            XHCI_COMMAND_AGE_MARGIN_MS;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    if (strcmp(label, "enum.config.short") == 0) {
        ConfigNote = value;
    }
    if (LocalResume && strcmp(label, "resume.keep.port") == 0) {
        LoggedWhy = value & 0xFFUL;
    }
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
}

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext;
    (void)slot;
    (void)port;
    (void)extra;
    Resets++;
    LastWhy = reason;
}

VOID HcdStrictBefore(PXHCI_STRICT_RUN hc, const XHCI_TRB *trb, PHCD_STRICT_SNAP snap)
{
    (void)hc;
    (void)trb;
    (void)snap;
}

VOID HcdStrictAfter(PXHCI_STRICT_RUN hc, const HCD_STRICT_SNAP *snap, ULONG code,
                    ULONG control)
{
    (void)hc;
    (void)snap;
    (void)code;
    (void)control;
}

LONG HcdStagePipeOpen(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)pipe;
    CHECK(hc == &Core, "staging's open takes the core's state");
    return XHCI_USBD_STATUS_SUCCESS;
}

VOID HcdStagePipeClose(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)hc;
    (void)pipe;
}

VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)pipe;
    CHECK(hc == &Core, "the pause takes the core's state");
    Pauses++;
    if (MarkOnPause) {
        MarkOnPause = 0;
        Dev.CycleMark.Refused = 1;
    }
}

VOID HcdIoPipeResume(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)hc;
    (void)pipe;
    Resumes++;
}

ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
    return 0;
}

VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded)
{
    (void)ext;
    (void)padded;
}

volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    (void)ext;
    return &Common[(offset % sizeof(Common)) / 4];
}

ULONG XhciCommonPA(PXHCI_EXTENSION ext, ULONG offset)
{
    (void)ext;
    return 0x00400000UL + offset;
}

ULONG XhciEndpointContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                                ULONG dci, ULONG *offset)
{
    (void)layout;
    (void)slotId;
    (void)dci;
    *offset = 0x100;
    return XHCI_LAYOUT_OK;
}

ULONG XhciInputControlContextOffset(const XHCI_HC_LAYOUT *layout, ULONG *offset)
{
    (void)layout;
    *offset = 0x1000;
    return XHCI_LAYOUT_OK;
}

ULONG XhciInputSlotContextOffset(const XHCI_HC_LAYOUT *layout, ULONG *offset)
{
    (void)layout;
    *offset = 0x1020;
    return XHCI_LAYOUT_OK;
}

ULONG XhciInputEndpointContextOffset(const XHCI_HC_LAYOUT *layout, ULONG dci,
                                     ULONG *offset)
{
    (void)layout;
    (void)dci;
    *offset = 0x1040;
    return XHCI_LAYOUT_OK;
}

ULONG XhciEp0RingOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId, ULONG *offset)
{
    (void)layout;
    (void)slotId;
    *offset = 0x2000;
    return XHCI_LAYOUT_OK;
}

ULONG XhciDeviceContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                              ULONG *offset)
{
    (void)layout;
    (void)slotId;
    *offset = 0x3000;
    return XHCI_LAYOUT_OK;
}

ULONG XhciBuildInputControlContext(volatile ULONG *context, ULONG addFlags,
                                   ULONG dropFlags)
{
    (void)context;
    (void)addFlags;
    (void)dropFlags;
    return 0;
}

ULONG XhciBuildSlotContext(volatile ULONG *context, const XHCI_SLOT_PARAMS *params)
{
    (void)context;
    (void)params;
    return 0;
}

ULONG XhciBuildEp0Params(ULONG maxPacketSize, ULONG dequeuePA, ULONG dcs,
                         PXHCI_EP_PARAMS params)
{
    (void)maxPacketSize;
    (void)dequeuePA;
    (void)dcs;
    (void)params;
    return 0;
}

ULONG XhciBuildEndpointContext(volatile ULONG *context, const XHCI_EP_PARAMS *params)
{
    (void)context;
    (void)params;
    return 0;
}

ULONG XhciPortRateFor(const XHCI_PORT_MAP *map, ULONG port, ULONG psiv,
                      ULONG hubFallback, ULONG *kbps, ULONG *plus)
{
    (void)map;
    (void)port;
    (void)psiv;
    (void)hubFallback;
    *kbps = 480000;
    *plus = 0;
    return 1;
}

ULONG XhciPortIsUsb3(const XHCI_PORT_MAP *map, ULONG port)
{
    (void)map;
    (void)port;
    return RestoreSpeed == XHCI_SPEED_SUPER;
}

/* Context: powered work, no controller lock. */
ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    CHECK(RestoreTest && ext == &Core.Hc && port == 1 && !LockDepth,
          "restore reads its port unlocked");
    if (ConnectAt && Real >= ConnectAt) {
        Portsc |= XHCI_PORTSC_CCS | XHCI_PORTSC_CSC;
        ConnectAt = 0;
    }
    if (DisconnectAt && Real >= DisconnectAt) {
        Portsc &= ~(XHCI_PORTSC_CCS | XHCI_PORTSC_PED);
        Portsc |= XHCI_PORTSC_CSC;
        DisconnectAt = 0;
    }
    if (ResetAt && Real - ResetAt >= ResetDelay) {
        Portsc = PortAfterReset;
        ResetAt = 0;
    }
    return Portsc;
}

/* Context: powered work, no controller lock. */
VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    CHECK(RestoreTest && ext == &Core.Hc && port == 1 && !LockDepth,
          "restore writes its port unlocked");
    Portsc &= ~(value & XHCI_PORTSC_CHANGE_MASK);
    if (value & (XHCI_PORTSC_PR | XHCI_PORTSC_WPR)) {
        CHECK(!ResetAt && !ResetBit, "start one reset");
        ResetAt = Real;
        ResetBit = value & (XHCI_PORTSC_PR | XHCI_PORTSC_WPR);
        Portsc |= XHCI_PORTSC_PR;
    }
    if (value & XHCI_PORTSC_CSC)
        Acked++;
}

/* Context: powered work, no lock held. */
RDCU_U32 RdcuSvcDevClientState(RDCU_HOST *h, RDCU_DEV *d)
{
    host_is(h);
    (void)d;
    CHECK((LocalResume || ResetKeep) && !LockDepth, "observe the client outside locks");
    return RDCU_DEV_CLIENT_STARTED;
}

/* Context: powered work, no lock held. */
ULONG XhciBotFlags(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK((LocalResume || ResetKeep) && hc == &Core && dev == &Dev,
          "resume eligibility asks only the changed device");
    return 0;
}

/* Context: powered work, no lock held. */
VOID HcdCfgResumeQuiet(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    if (ResetKeep) {
        CHECK(hc == &Core && dev == &Dev && !LockDepth &&
              !dev->SlotId && !Core.SlotDevice[3] && !Core.Hc.RingPool.InUse,
              "HCRST already freed the slot and pool before quiet");
        LocalQuiet++;
        return;
    }
    CHECK(LocalResume && hc == &Core && dev == &Dev &&
          CmdTypes[0] == XHCI_TRB_TYPE_DISABLE_SLOT && Submits == 1 &&
          Common[6] == 0 && !LockDepth, "disable proof precedes quiet and DCBAA release");
    dev->Ep0Pipe.Paused++;
    LocalQuiet++;
}

/* Context: powered work, no lock held. */
VOID HcdCfgResumeSettle(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    if (ResetKeep) {
        CHECK(hc == &Core && dev == &Dev && !LockDepth &&
              LocalQuiet == 1 && !Core.Hc.RingPool.InUse,
              "settle before reserving any pool ring");
        LocalSettle++;
        return;
    }
    CHECK(LocalResume && hc == &Core && dev == &Dev &&
          LocalQuiet == 1 && RetainedOwner == 3 && !LockDepth,
          "settle while the old slot still owns its pool index");
    LocalSettle++;
}

/* Context: powered work, controller lock held. Non-storage fixture. */
VOID XhciBotReplayPauseLocked(PHCD_USB_DEVICE dev)
{
    CHECK((LocalResume || ResetKeep) && dev == &Dev && LockDepth == 1, "no capture pause");
}

/* Context: powered work, controller lock held. */
VOID HcdIoPipeUnpauseLocked(PHCD_PIPE pipe)
{
    CHECK(LocalResume && LockDepth == 1 && pipe == &Dev.Ep0Pipe && pipe->Paused == 2,
          "replay retains its own reference");
    pipe->Paused--;
}

VOID HcdStrictForgetSlots(PXHCI_STRICT_RUN strict)
{
    CHECK(ResetKeep && strict == &Core.Strict && !LockDepth,
          "forget slot state after reset");
}

ULONG XhciPoolClaim(PXHCI_RING_POOL pool, ULONG ref, ULONG index)
{
    CHECK(ResetKeep && pool == &Core.Hc.RingPool && LockDepth == 1 &&
          LocalSettle == 1 && ref == HCD_RKEEP_REF_BASE,
          "claim after settle under the temporary owner");
    if (index >= XHCI_MAX_POOL_RINGS || pool->Owner[index] != 0) {
        return XHCI_POOL_BAD_PARAM;
    }
    pool->Owner[index] = ref;
    pool->PeakInUse = ++pool->InUse;
    return XHCI_POOL_OK;
}

/* Context: work under the controller lock. */
ULONG XhciPoolRehome(PXHCI_RING_POOL pool, ULONG from, ULONG to)
{
    if (LocalResume) {
        CHECK(pool == &Core.Hc.RingPool && LockDepth == 1 &&
              RetainedOwner == from && LocalSettle == 1, "transfer uninterrupted ring ownership");
        RetainedOwner = to;
        return 1;
    }
    CHECK(RestoreTest && pool == &Core.Hc.RingPool && LockDepth == 1 &&
              from == HCD_RKEEP_REF_BASE && to == 1 &&
              Dev.SlotId == to && Core.SlotDevice[to] == &Dev,
          "rehome the reservation after installing the new slot");
    if (ResetKeep && pool->Owner[KeptPool.PoolIndex] == from) {
        CHECK(pool->InUse == 1, "rehome exactly one ring");
        pool->Owner[KeptPool.PoolIndex] = to;
        return 1;
    }
    return 0;
}

/* Context: work under the controller lock. */
ULONG XhciPoolDeviceCount(const XHCI_RING_POOL *pool, ULONG ref)
{
    if (LocalResume) {
        CHECK(pool == &Core.Hc.RingPool && LockDepth == 1, "read ring ownership");
        return RetainedOwner == ref;
    }
    CHECK(RestoreTest && pool == &Core.Hc.RingPool && LockDepth == 1 &&
              ref == HCD_RKEEP_REF_BASE, "inspect the reservation under lock");
    return ResetKeep && pool->Owner[KeptPool.PoolIndex] == ref;
}

/* Context: work, no lock held. */
ULONG XhciSsRootRank(ULONG aggregateKbps, ULONG portli)
{
    (void)aggregateKbps;
    (void)portli;
    CHECK(RestoreTest && !LockDepth && RestoreSpeed == XHCI_SPEED_SUPER,
          "only a SuperSpeed root port has a rank");
    return RankAfterAddress;
}

ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    (void)ext;
    (void)opOffset;
    return 0;
}

ULONG XhciTdSizeFormOf(ULONG hciVersion)
{
    (void)hciVersion;
    return 0;
}

VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (void)ext;
    (void)slot;
    (void)value;
    Doorbells++;
}

VOID XhciXferQueueInit(PXHCI_TRANSFER_QUEUE queue)
{
    memset(queue, 0, sizeof(*queue));
}

ULONG XhciXferQueueRemove(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER transfer)
{
    if (queue->Head != transfer)
        return 0;
    queue->Head = transfer->Next;
    if (queue->Head == NULL)
        queue->Tail = NULL;
    queue->Count--;
    transfer->Next = NULL;
    return 1;
}

ULONG XhciXferSubmitControlEx(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                              const XHCI_CONTROL_REQUEST *request,
                              PXHCI_TRANSFER transfer, PVOID transferParameters,
                              XHCI_TRB *scratch, ULONG scratchCount,
                              ULONG linkNoOp, PULONG padded)
{
    (void)ring;
    (void)transferParameters;
    (void)scratch;
    (void)scratchCount;
    (void)linkNoOp;
    *padded = 0;
    Submits0++;
    LastReq = *request;
    LastSgPa = request->SgList != NULL ? request->SgList->SgElement[0].SgPhysicalAddressLo
                                       : 0;
    if (ConfigReplyBytes && request->Setup.wValue == 0x0200) {
        UCHAR *buffer = LastSgPa == Core.ConfigDmaPa ? ConfigWindow : Core.ScratchVa;
        XferBytes = request->TransferLength;
        if (XferBytes > ConfigReplyBytes) {
            XferBytes = ConfigReplyBytes;
        }
        CHECK(LastSgPa == (request->TransferLength > 4096 ? Core.ConfigDmaPa : Core.ScratchPa),
              "GET_CONFIG's DMA address matches its requested length");
        memcpy(buffer, ConfigReply, XferBytes);
    } else if (RestoreTest) {
        if (request->Setup.wValue == 0x0200) {
            CHECK(request->Setup.wLength == sizeof(RestoreConfig),
                  "request the whole saved configuration");
            memcpy(Core.ScratchVa, RestoreConfig, sizeof(RestoreConfig));
            XferBytes = sizeof(RestoreConfig);
        } else {
            CHECK(request->Setup.wValue == 0x0100 &&
                      request->Setup.wLength == sizeof(RestoreDescriptor),
                  "request the whole device descriptor");
            memcpy(Core.ScratchVa, RestoreDescriptor, sizeof(RestoreDescriptor));
            XferBytes = sizeof(RestoreDescriptor);
        }
    }
    /* the record on the engine's queue, alone */
    transfer->Next = NULL;
    queue->Head = transfer;
    queue->Tail = transfer;
    queue->Count = 1;
    return XHCI_XFER_OK;
}

/* ---- The host's calls (xhci_enumctl.h's host section) --------------- */

static void host_h(struct _HCD_CONTROLLER *hc)
{
    if (hc != HOST)
        WrongHost++;
}

ULONG HcdDeviceHostBytes(VOID)
{
    HostBytesAsked++;
    return HostBytes;
}

ULONG HcdCommandDrain(struct _HCD_CONTROLLER *hc)
{
    host_h(hc);
    Drains++;
    return 1;
}

ULONG HcdDrainPending(struct _HCD_CONTROLLER *hc)
{
    host_h(hc);
    DrainPendings++;
    return 0;
}

VOID HcdIoPipeInitEp0(PHCD_USB_DEVICE dev)
{
    (void)dev;
    PipeInits++;
}

ULONG HcdIoDeviceGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    host_h(hc);
    (void)dev;
    IoGone++;
    return 1;
}

VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    host_h(hc);
    IoDeferreds++;
    if (QuietClearsAfter != 0 && IoDeferreds >= QuietClearsAfter &&
        Dev.Ep0Queue.Count != 0) {
        Dev.Ep0Queue.Count = 0;
        if (MarkAtClockAfterClear)
            MarkArmed = 1;
    }
}

VOID XhciSuspDeviceInit(PHCD_USB_DEVICE dev, PHCD_PORT port)
{
    (void)dev;
    (void)port;
    SuspInits++;
}

ULONG HcdTolNow(struct _HCD_CONTROLLER *hc)
{
    host_h(hc);
    return Real / XHCI_TOL_TICK_MS;
}

/* ---- The hub classes (xhci_hubctl.h, xhci_sshubctl.h) --------------
 * The core's since record 0050's pair 3, called core to core: each stub
 * checks it is given the core's state, not the host's handle. */

static void core_h(PXHCI_CORE hc)
{
    if (hc != &Core)
        WrongHost++;
}

VOID HcdDeviceSlotParams(PHCD_USB_DEVICE dev, ULONG withHub, PXHCI_SLOT_PARAMS sp)
{
    (void)dev;
    (void)withHub;
    memset(sp, 0, sizeof(*sp));
}

/* Context: work here, no lock held. */
ULONG HcdDeviceSpeedClass(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    core_h(hc);
    return RestoreTest ? dev->Speed : XHCI_SPEED_HIGH;
}

ULONG HcdDeviceSpeedClassOf(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                            ULONG psiv)
{
    core_h(hc);
    (void)dev;
    (void)psiv;
    return XHCI_SPEED_HIGH;
}

VOID HcdHubClearTt(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                   ULONG endpointAddress, ULONG type, ULONG addressZero)
{
    core_h(hc);
    (void)dev;
    (void)endpointAddress;
    (void)type;
    (void)addressZero;
    ClearTts++;
}

ULONG HcdHubPathPresent(PXHCI_CORE hc, PHCD_PORT q)
{
    core_h(hc);
    (void)q;
    return PathPresent;
}

VOID HcdSsHubAdoptSpeed(PXHCI_CORE hc, PHCD_PORT p,
                        PHCD_USB_DEVICE dev)
{
    core_h(hc);
    (void)p;
    (void)dev;
    AdoptSpeeds++;
}

/* Context: work outside controller and serial holds. */
ULONG HcdCfgResumeReplay(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG storage)
{
    CHECK(RestoreTest && hc == &Core && dev == &Dev && !LockDepth &&
              !storage && Submits0 == (Dev.Config ? 2UL : 1UL) && Acked == 1,
          "replay follows identity with no hold");
    if (ResetKeep) {
        CHECK(dev->Pipes[2] == &KeptPool && dev->Pipes[3] == &KeptDeep &&
              !dev->ResumeRef && hc->Hc.RingPool.InUse == 1 &&
              hc->Hc.RingPool.Owner[KeptPool.PoolIndex] == dev->SlotId,
              "both open pipes reach replay with one ring rehomed");
    }
    ReplayCalls++;
    Portsc = FinalPortsc;
    return 1;
}

/* Context: work under the controller lock. */
VOID XhciSuspDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    core_h(hc);
    CHECK(RestoreTest && dev == &Dev && LockDepth == 1 && dev->Gone,
          "drop freezes the record before withdrawal");
    SuspGone++;
}

/* Context: work with the controller lock released. */
ULONG HcdDevicePdoGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    host_h(hc);
    CHECK(RestoreTest && dev == &Dev && !LockDepth && dev->Gone,
          "withdraw the frozen presentation outside the controller hold");
    return WithdrawPending ? 19UL : 0UL;
}

/* Context: work outside the controller hold. */
ULONG HcdDevicePdoExists(struct _HCD_CONTROLLER *hc, ULONG ticket)
{
    host_h(hc);
    CHECK(RestoreTest && ticket == 19 && !LockDepth,
          "check the old presentation's withdrawal ticket unlocked");
    WithdrawReads++;
    return WithdrawPending;
}

/* Context: powered work, no controller lock. */
VOID XhciSuspRootSample(PXHCI_CORE hc, PHCD_PORT port,
                        ULONG portsc, ULONG changes)
{
    core_h(hc);
    CHECK(RestoreTest && port == &Core.Ports[0] && !port->Device &&
              !LockDepth && (portsc & XHCI_PORTSC_CCS) && changes == XHCI_PORTSC_CSC,
          "ordinary inspection samples the new connection on an empty port");
    SuspSamples++;
}

/* Context: work under the controller hold. */
ULONG XhciPoolReleaseDevice(PXHCI_RING_POOL pool, ULONG ref)
{
    CHECK(RestoreTest && pool == &Core.Hc.RingPool && LockDepth == 1 &&
              ref == HCD_RKEEP_REF_BASE,
          "release the leftover claim under the controller lock");
    ReleasedRef = ref;
    if (ResetKeep && pool->Owner[KeptPool.PoolIndex] == ref) {
        pool->Owner[KeptPool.PoolIndex] = 0;
        pool->InUse--;
    }
    return 1;
}

/* Context: work outside the controller hold. */
ULONG HcdIoDeviceDrain(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(RestoreTest && hc == &Core && dev == &Dev && !LockDepth &&
              dev->Gone, "teardown drains unlocked after freezing the device");
    return 1;
}

/* ---- The configuration's calls (xhci_cfgctl.c, the core's) ---------- */

VOID HcdCfgCycle(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    core_h(hc);
    (void)dev;
    Cycles++;
}

VOID HcdCfgCycleAlone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    core_h(hc);
    (void)dev;
    CycleAlone++;
}

VOID HcdCfgDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    core_h(hc);
    (void)dev;
    CfgGone++;
}

ULONG HcdCfgQemuStreamResync(PXHCI_CORE hc, ULONG slotId, ULONG dci)
{
    core_h(hc);
    (void)slotId;
    (void)dci;
    return HCD_RESYNC_CLEAN;
}

/* ---- Helpers --------------------------------------------------------- */

static ULONG stop_ep(XHCI_TRB *trb)
{
    memset(trb, 0, sizeof(*trb));
    return XhciTrbStopEndpoint(trb, 1, 1, 0);
}

static ULONG run_command(void)
{
    XHCI_TRB trb;
    ULONG control;

    (void)stop_ep(&trb);
    return hcdCommand(&Core, &trb, &control);
}

/* ---- Cases ------------------------------------------------------------ */

static void case_command_done(void)
{
    XHCI_TRB trb;
    ULONG control;
    ULONG code;

    Case = "a command's completion";
    reset_fake();
    (void)stop_ep(&trb);
    code = HcdThreadCommand(&Core, &trb, &control);
    CHECK(code == XHCI_CC_SUCCESS, "the completion's code");
    CHECK(control == 0x55, "the completion's control word");
    CHECK(Submits == 1 && LastType == XHCI_TRB_TYPE_STOP_EP, "one Stop Endpoint submitted");
    CHECK(SliceWaits == 1 && BadSlice == 0, "one wait of the busy slice");
    CHECK(Resets == 0, "no reset");
    CHECK(WrongHost == 0, "every call with the host's handle");
}

static void case_command_timeout(ULONG start, ULONG tick, const char *name)
{
    ULONG code;

    Case = name;
    reset_fake();
    Real = start;
    Base = start;
    Tick = tick;
    StepPerWait = 1;
    CmdNever = 1;
    code = run_command();
    CHECK(code == 0, "a command that never completes answers 0");
    /* One millisecond per slice, with each deadline rounded by the
     * clock independently. */
    CHECK(SliceWaits == ((TimeoutMs + tick - 1) / tick) * tick +
                        ((HCD_COMMAND_ABORT_WINDOW_MS + tick - 1) / tick) * tick,
          "slices through the timeout and the fixed abort window");
    CHECK(BadSlice == 0, "slices stay within XHCI_ENUM_BUSY_SLICE_MS");
    CHECK(ZeroLooks == 1, "one zero-time look after the deadline");
    CHECK(Resets == 1 && LastWhy == XHCI_WHY_CMD_NO_VERDICT, "the reset asked, no verdict");
    CHECK(Core.EnumCommandsTimedOut == 1, "counted timed out");
    CHECK(WrongHost == 0, "every call with the host's handle");
}

static void case_command_zero_look(void)
{
    ULONG code;

    Case = "a completion signalled at the zero look";
    reset_fake();
    StepPerWait = 1;
    CmdAtZero = 1;
    code = run_command();
    CHECK(code == XHCI_CC_SUCCESS, "the completion taken, not a timeout");
    CHECK(ZeroLooks == 1 && SliceWaits == TimeoutMs, "found at the look after the deadline");
    CHECK(Resets == 0, "no reset");
}

static void case_wait_cancelled(void)
{
    Case = "a cancelled wait";
    reset_fake();
    WaitAnswer = RDCU_WAIT_CANCELLED;
    CHECK(hcdWaitEvent(&Core, &Core.CmdDoneEvent, 10) == 0, "cancelled reads as not signalled");
    WaitAnswer = RDCU_WAIT_TIMED_OUT;
    CHECK(hcdWaitEvent(&Core, &Core.CmdDoneEvent, 10) == 0, "timed out reads as not signalled");
    CmdPending = 1;
    CmdAfter = 0;
    CHECK(hcdWaitEvent(&Core, &Core.CmdDoneEvent, 10) == 1, "signalled reads as signalled");
    CHECK(WrongHost == 0, "the wait asked with the host's handle");
}

static void case_busy(void)
{
    ULONG code;

    Case = "a busy engine waited out";
    reset_fake();
    SubmitBusy = 2;
    code = run_command();
    CHECK(code == XHCI_CC_SUCCESS, "submitted again, then completed");
    CHECK(Drains == 1, "the drain asked once between the busy submits");
    CHECK(Core.EnumCommandsBusy == 1 && Core.EnumCommandsBusyCleared == 1, "one busy episode, cleared");
    CHECK(SliceWaits == 2 && BadSlice == 0, "a busy slice, then the completion's slice");
    CHECK(WrongHost == 0, "the drain asked with the host's handle");
}

static void case_isolated(void)
{
    ULONG code;
    ULONG t0;
    volatile ULONG verdict;

    Case = "the wait where the new handling applies";
    reset_fake();
    Core.IsolationApplies = 1;
    StepPerWait = 1;
    CmdNever = 1;
    t0 = Real;
    code = run_command();
    CHECK(code == 0, "no verdict answers 0");
    CHECK(Core.CmdVerdictWaits == 1, "the verdict's phase entered once");
    CHECK(Real - t0 == TimeoutMs + HCD_COMMAND_VERDICT_MS +
                          HCD_COMMAND_ABORT_WINDOW_MS,
          "nominal give-up followed by the full abort window");
    CHECK(Resets == 1 && LastWhy == XHCI_WHY_CMD_NO_VERDICT, "the reset asked, no verdict");
    verdict = HCD_COMMAND_VERDICT_MS;
    CHECK(verdict == XHCI_COMMAND_ABORT_MS * (XHCI_COMMAND_ABORT_WAITS + 1UL) + 1000UL,
          "the verdict's bound");

    Case = "the waiter's absolute bound";
    reset_fake();
    Core.IsolationApplies = 1;
    StepPerWait = 1;
    CmdNever = 1;
    AgeMs = TimeoutMs + 200;
    SubmitDelay = 50;
    code = run_command();
    CHECK(code == 0, "given up at the bound");
    CHECK(Real - SubmitAt == AgeMs + HCD_COMMAND_ABORT_WINDOW_MS,
          "the pre-doorbell bound starts a separate abort window");
    CHECK(Core.CmdVerdictWaits == 1, "the verdict's phase had begun");
    AgeMs = 0;
}

static void case_admission(void)
{
    XHCI_TRB trb;
    ULONG control;
    ULONG code;

    Case = "a left command's debt";
    reset_fake();
    Core.Left.Owed = XHCI_LEFT_OWED;
    code = run_command();
    CHECK(code == HCD_CMD_LEFT, "an ordinary command refused, HCD_CMD_LEFT");
    CHECK(Submits == 0, "nothing submitted");
    CHECK(Core.CmdLeftRefused == 1, "counted refused");
    CHECK(Dev.AdmitRefused == XHCI_TRB_TYPE_STOP_EP, "the device marked by the refused type");
    (void)XhciTrbEnableSlot(&trb, 0);
    code = hcdCommand(&Core, &trb, &control);
    CHECK(code == HCD_CMD_NOT_ADMITTED, "an Enable Slot under the debt, HCD_CMD_NOT_ADMITTED");
    CHECK(Submits == 0, "still nothing submitted");

    Case = "the Enable Slot hold";
    reset_fake();
    Core.Left.EnableHeld = 1;
    (void)XhciTrbEnableSlot(&trb, 0);
    code = hcdCommand(&Core, &trb, &control);
    CHECK(code == HCD_CMD_NOT_ADMITTED, "an Enable Slot held, HCD_CMD_NOT_ADMITTED");
    CHECK(Core.CmdEnableRefused == 1 && Submits == 0, "counted, nothing submitted");
    (void)XhciTrbDisableSlot(&trb, 1);
    code = hcdCommand(&Core, &trb, &control);
    CHECK(code == XHCI_CC_SUCCESS && Submits == 1, "another command admitted");
}

static ULONG control_in(ULONG length, PULONG bytes)
{
    return HcdThreadControlOutcome(&Core, &Dev, 0x80, 6, 0x0100, 0, length, bytes);
}

static void case_outcomes(void)
{
    ULONG bytes;
    ULONG stalled;
    ULONG r;

    Case = "the control transfer done";
    reset_fake();
    XferBytes = 18;
    r = control_in(18, &bytes);
    CHECK(r == HCD_CTL_DONE && bytes == 18, "done, with the bytes received");
    CHECK(LastReq.Setup.bmRequestType == 0x80 && LastReq.Setup.bRequest == 6 &&
              LastReq.Setup.wValue == 0x0100 && LastReq.Setup.wLength == 18 &&
              LastReq.TransferFlagsIn == 1 && LastReq.MaxPacketSize == 64,
          "the request as built");
    CHECK(LastSgPa == 0x00123000UL, "the scratch's device address in the list");
    CHECK(XferWaits == 1 && XferBadSlice == 0, "a wait of HCD_WAIT_SLICE_MS");
    CHECK(Pauses == 1 && Resumes == 1, "endpoint 0 paused and resumed");
    CHECK(WrongHost == 0 && Dev.CycleAbandon == 0, "the host's handle; no cycle");

    Case = "the control transfer stalled";
    reset_fake();
    XferStatus = XHCI_USBD_STATUS_STALL_PID;
    CHECK(control_in(18, &bytes) == HCD_CTL_STALLED, "stalled");
    reset_fake();
    XferStatus = XHCI_USBD_STATUS_STALL_PID;
    CHECK(HcdThreadControlEx(&Core, &Dev, 0x80, 6, 0x0100, 0, 18, &bytes, &stalled) == 0 &&
              stalled == 1,
          "HcdThreadControlEx: not done, stalled");

    Case = "the control transfer failed";
    reset_fake();
    XferStatus = (LONG)0xC0000011L;
    CHECK(control_in(18, &bytes) == HCD_CTL_FAILED, "failed with another status");
    reset_fake();
    XferStatus = (LONG)0xC0000011L;
    CHECK(HcdThreadControlEx(&Core, &Dev, 0x80, 6, 0x0100, 0, 18, &bytes, &stalled) == 0 &&
              stalled == 0,
          "HcdThreadControlEx: not done, not stalled");

    Case = "the control transfer timed out";
    reset_fake();
    XferNever = 1;
    StepPerWait = 1;
    r = control_in(18, &bytes);
    CHECK(r == HCD_CTL_NOT_SENT, "not sent");
    CHECK(Resets == 1 && LastWhy == XHCI_WHY_EP0_LATE, "the controller's recovery asked");
    CHECK(Core.ScratchTainted == 1 && Dev.Ep0Stuck == 1, "the scratch tainted, endpoint 0 stuck");
    CHECK(Core.EnumTransfersTimedOut == 1, "counted timed out");
    CHECK(XferWaits == HCD_TRANSFER_WAIT_MS && XferBadSlice == 0,
          "slices until HCD_TRANSFER_WAIT_MS is due");

    Case = "the control transfer abandoned";
    reset_fake();
    Dev.CycleMark.Refused = 1;
    r = control_in(18, &bytes);
    CHECK(r == HCD_CTL_ABANDONED, "abandoned for the cycle");
    CHECK(Dev.CycleAbandon == 1 && Submits0 == 0, "marked, nothing sent");
    CHECK(control_in(18, &bytes) == HCD_CTL_ABANDONED, "nothing more sent to it");
}

/* An EP0 transfer over a standstill of the machine: the answer comes 20
 * waits later, or never. */
static void case_held(void)
{
    ULONG actual;
    ULONG never;
    ULONG r;

    for (never = 0; never < 2; never++) {
        Case = never ? "EP0 dead after a standstill" : "EP0 over a standstill";
        reset_fake();
        HeldAt = 10;
        XferAfter = 30;
        XferNever = never;
        XferBytes = 18;
        StepPerWait = 1;
        r = control_in(18, &actual);
        CHECK(r == (never ? HCD_CTL_NOT_SENT : HCD_CTL_DONE),
              "the answer after a standstill is taken");
        CHECK(Resets == never, "no reset of the controller for a standstill");
        if (never)
            CHECK(XferWaits == 10 + XHCI_WAIT_MORE_MS, "one further wait, bounded");
    }
    Case = "EP0 with every wait late";
    reset_fake();
    HeldAt = 1;
    HeldEach = 1;
    XferAfter = 30;
    XferBytes = 18;
    StepPerWait = 1;
    r = control_in(18, &actual);
    CHECK(r == HCD_CTL_NOT_SENT && XferWaits == 2, "one further wait, bounded");
    HeldAt = HeldEach = 0;
}

/* A command over a standstill of 40 s, past every bound: the answer comes
 * 5 waits after it. The watchdog's rung is 5 s after the submit. */
static void case_command_held(void)
{
    ULONG isolated;
    ULONG join;

    HeldMs = 40000UL;
    for (isolated = 0; isolated < 2; isolated++) {
        Case = isolated ? "a standstill in the isolated wait" : "a standstill in the ordinary wait";
        reset_fake();
        Core.IsolationApplies = isolated;
        Core.Hc.CommandKey.Epoch = Core.Hc.StartEpoch;
        ArmCmdRung = 1;
        RungMs = TimeoutMs;
        StepPerWait = 1;
        CmdHeldAt = 3;
        CmdAfter = 8;
        WaiterAborts = 0;
        CHECK(run_command() == XHCI_CC_SUCCESS && Resets == 0 && WaiterAborts == 0 &&
                  BadSlice == 0,
              "the waiter leaves a command its time after a standstill");
        reset_fake();
        Core.IsolationApplies = isolated;
        ArmCmdRung = 1;
        RungMs = TimeoutMs;
        StepPerWait = 1;
        CmdHeldAt = 3;
        CmdNever = 1;
        CHECK(run_command() == 0 && Resets == 1 && WaiterAborts == 1, "a dead command is still given up");
        CHECK(Real - HeldEnd >= XHCI_COMMAND_HELD_MS + HCD_COMMAND_ABORT_WINDOW_MS &&
                  Real - HeldEnd <= XHCI_COMMAND_HELD_MS + HCD_COMMAND_ABORT_WINDOW_MS + 10UL,
              "one further wait before the abort window");

        /* The watchdog's abort joined, its rung published or not yet, then
         * the standstill. */
        for (join = 0; join < 4; join++) {
            if (join == (isolated ? 3UL : 2UL))
                continue;
            reset_fake();
            Core.IsolationApplies = isolated;
            ArmCmdRung = 1;
            RungMs = TimeoutMs;
            StepPerWait = 1;
            JoinAt = 3;
            JoinLate = join == 1 || join == 3;
            CmdHeldAt = 5;
            if (join == 2) {        /* in the isolated wait's last phase */
                RungMs = 26000UL;
                JoinAt = 27000UL;
                CmdHeldAt = 33000UL;
            }
            if (join == 3)          /* the work's own deadline barely over */
                HeldMs = HCD_COMMAND_ABORT_WINDOW_MS + 400UL;
            CmdNever = 1;
            WaiterAborts = 0;
            CHECK(run_command() == 0 && Resets == 1 && WaiterAborts == 0, "a joined abort still ends");
            CHECK(Real - HeldEnd >= XHCI_COMMAND_HELD_MS && Real - HeldEnd <= XHCI_COMMAND_HELD_MS + 10UL,
                  join == 3 ? "an abort joined before its rung has its time after a standstill" :
                              "a joined abort has its time after a standstill");
            HeldMs = 40000UL;
        }
        JoinLate = 0;
        JoinAt = 0;
        RungMs = 0;

        /* The isolated wait stands still as its verdict's time ends. */
        /* No watchdog at all: the work's own deadline tells. */
        reset_fake();
        Core.IsolationApplies = isolated;
        StepPerWait = 1;
        CmdHeldAt = isolated ? TimeoutMs + HCD_COMMAND_VERDICT_MS - 10UL : 3UL;
        CmdAfter = CmdHeldAt + 5UL;
        HeldMs = isolated ? 2000UL : 6500UL;
        WaiterAborts = 0;
        CHECK(run_command() == XHCI_CC_SUCCESS && Resets == 0 && WaiterAborts == 0,
              "a command with no watchdog has its time after a standstill");
        HeldMs = 40000UL;
        CmdHeldAt = 0;
    }
}

static void case_door(void)
{
    ULONG bytes;
    ULONG r;

    Case = "oversized public configuration read";
    reset_fake();
    XferBytes = HCD_SCRATCH_CONTROL_BYTES + 1;
    bytes = 1;
    r = HcdThreadControlDoor(&Core, &Dev, 0x0200, 0, XferBytes, &bytes);
    CHECK(r == HCD_CTL_NOT_SENT && bytes == 0, "door refuses an oversized read");
    bytes = 1;
    r = HcdThreadControlSoft(&Core, &Dev, 0x80, 6, 0x0200, 0, XferBytes, &bytes);
    CHECK(r == HCD_CTL_NOT_SENT && bytes == 0, "soft path refuses an oversized read");
    bytes = 1;
    r = HcdThreadControlOutcome(&Core, &Dev, 0x80, 6, 0x0200, 0, XferBytes, &bytes);
    CHECK(r == HCD_CTL_NOT_SENT && bytes == 0, "ordinary path refuses an oversized read");
    CHECK(Submits0 == 0 && ConfigDmaCalls == 0, "no transfer or window allocation");

    Case = "the door's withdrawal";
    reset_fake();
    XferNever = 1;
    StepPerWait = 1;
    r = HcdThreadControlDoor(&Core, &Dev, 0x0100, 0, 18, &bytes);
    CHECK(r == HCD_CTL_NOT_SENT, "not sent");
    CHECK(Resets == 0, "withdrawn: no reset");
    CHECK(Core.DoorWithdrawn == 1, "counted withdrawn");
    CHECK(Core.ScratchTainted == 0 && Dev.Ep0Stuck == 0, "the scratch free, endpoint 0 usable");
    CHECK(Submits == 1 && CmdTypes[0] == XHCI_TRB_TYPE_SET_TR_DEQUEUE,
          "the dequeue moved by Set TR Dequeue");
    CHECK(LastReq.Setup.bmRequestType == 0x80 && LastReq.Setup.bRequest == 6,
          "the door's GET_DESCRIPTOR");
}

static void case_out_refused(void)
{
    ULONG bytes;

    Case = "an OUT request with data";
    reset_fake();
    CHECK(HcdThreadControlOutcome(&Core, &Dev, 0x00, 9, 1, 0, 8, &bytes) == HCD_CTL_NOT_SENT,
          "refused, not sent");
    CHECK(Submits0 == 0 && Pauses == 0, "refused before anything else");

    Case = "an OUT request with none";
    reset_fake();
    CHECK(HcdThreadControlOutcome(&Core, &Dev, 0x00, 9, 1, 0, 0, &bytes) == HCD_CTL_DONE,
          "SET_CONFIGURATION sent");
    CHECK(LastReq.TransferFlagsIn == 0 && LastReq.TransferLength == 0, "no data stage");

    Case = "an IN request past the scratch";
    reset_fake();
    CHECK(control_in(HCD_SCRATCH_CONTROL_BYTES + 1, &bytes) == HCD_CTL_NOT_SENT, "refused");
    CHECK(control_in(HCD_SCRATCH_CONTROL_BYTES, &bytes) == HCD_CTL_DONE, "the scratch's length sent");
}

static void case_quiet(void)
{
    ULONG bytes;

    Case = "endpoint 0's quiet wait";
    reset_fake();
    Dev.Ep0Queue.Count = 1;
    CHECK(control_in(18, &bytes) == HCD_CTL_NOT_SENT, "a client transfer that never ends");
    CHECK(Sleeps == HCD_TRANSFER_WAIT_MS && SleepMs == 1, "1 ms sleeps until the wait is due");
    CHECK(Core.EnumTransfersTimedOut == 1 && Submits0 == 0, "counted, nothing sent");
    CHECK(Resumes == 1 && WrongHost == 0, "endpoint 0 resumed; the host's handle");

    Case = "endpoint 0 quiet after its last client transfer";
    reset_fake();
    Dev.Ep0Queue.Count = 1;
    QuietClearsAfter = 3;
    CHECK(control_in(18, &bytes) == HCD_CTL_DONE, "sent once quiet");
    CHECK(Sleeps == 3 && IoDeferreds == 3, "a sleep and a completion pass per look");

    Case = "endpoint 0 quiet wait with cancellation set";
    reset_fake();
    CancelWord = RDCU_CANCEL_STOPPING;
    Dev.Ep0Queue.Count = 1;
    QuietClearsAfter = 3;
    CHECK(hcdEp0Quiet(&Core, &Dev) != 0, "quiet after its last client transfer");
    CHECK(Sleeps == 3 && IoDeferreds == 3, "three cancelled tries and completion passes");
    CHECK(DelayCalls == 3 && DelayMs == 3, "one real 1 ms delay per cancelled try");
}

static void case_presence(void)
{
    ULONG why;
    int on;

    for (on = 0; on <= 1; on++) {
        Case = on ? "hcdEp0Removed, presented" : "hcdEp0Removed, not presented";
        reset_fake();
        Dev.Presented = (ULONG)on;
        Dev.PdoGroup = 7;
        hcdEp0Removed(&Core, &Dev, XHCI_TRB_TYPE_RESET_EP, 2);
        CHECK(CycleAlone == (ULONG)on, "cycled alone only when presented");
        CHECK(Dev.FailedAlone == 1, "failed alone either way");

        Case = on ? "HcdEnumFailAlone, presented" : "HcdEnumFailAlone, not presented";
        reset_fake();
        Dev.Presented = (ULONG)on;
        Dev.PdoGroup = 7;
        CHECK(HcdEnumFailAlone(&Core, &Dev, HCD_ALONE_CONTROL, 0) == 1, "the first time");
        CHECK(Core.Ports[0].TolUnanswered == (ULONG)!on, "the port unanswered only when not presented");

        Case = on ? "hcdCreateLate, presented" : "hcdCreateLate, not presented";
        reset_fake();
        Dev.Presented = (ULONG)on;
        Dev.PdoGroup = 7;
        Dev.Ep0Stuck = 1;
        hcdCreateLate(&Core, &Dev, 1);
        CHECK(Cycles == (ULONG)on, "cycled only when presented");
        CHECK(Resets == (ULONG)!on && (on || LastWhy == XHCI_WHY_CREATE_LATE),
              "the reset otherwise");

        Case = on ? "hcdEp0Late, presented" : "hcdEp0Late, not presented";
        reset_fake();
        Dev.Presented = (ULONG)on;
        Dev.PdoGroup = 7;
        PathPresent = 0;
        why = 0;
        CHECK(hcdEp0Late(&Core, &Dev, &why) ==
                  (on ? XHCI_TOL_LATE_CYCLE : XHCI_TOL_LATE_LEFT),
              "a departed device cycled only when presented");
        CHECK(Cycles == (ULONG)on, "its location cycled only when presented");
        CHECK(WrongHost == 0, "the core's state to the hub class, the host's handle to the host");
    }
}

static void case_cycle_marks(void)
{
    ULONG bytes;

    Case = "a cycle mark made as endpoint 0 is paused";
    reset_fake();
    Dev.Ep0Queue.Count = 1;
    MarkOnPause = 1;
    QuietClearsAfter = 1;
    CHECK(control_in(18, &bytes) == HCD_CTL_ABANDONED, "abandoned for the cycle");
    CHECK(Dev.CycleAbandon == 1 && Submits0 == 0, "marked, nothing sent");
    CHECK(Resumes == 1 && WrongHost == 0, "endpoint 0 resumed; the host's handle");

    Case = "a cycle mark made during the transfer's wait";
    reset_fake();
    XferMarkAt = 1;
    XferAfter = 2;
    CHECK(control_in(18, &bytes) == HCD_CTL_ABANDONED, "abandoned for the cycle");
    CHECK(Dev.CycleAbandon == 1 && Submits0 == 1, "the one transfer sent, then abandoned");
    CHECK(control_in(18, &bytes) == HCD_CTL_ABANDONED && Submits0 == 1,
          "nothing more sent to it");
}

static void case_device_new(void)
{
    PHCD_USB_DEVICE dev;
    ULONG i;
    ULONG zero;
    PUCHAR p;

    Case = "a device record and its host part";
    reset_fake();
    Core.SlotDevice[2] = NULL;
    dev = hcdDeviceNew(&Core, &Core.Ports[1], 2, 3);
    CHECK(dev != NULL, "made");
    CHECK(HostBytesAsked == 1, "the host part's size asked once");
    CHECK(AllocBytes == sizeof(HCD_USB_DEVICE) + HostBytes, "the record and its host part together");
    if (dev == NULL)
        return;
    CHECK((PVOID)dev->Host == (PVOID)(dev + 1), "Host after the record");
    CHECK(dev->Controller == HOST, "Controller the host's handle");
    CHECK(dev->SlotId == 2 && dev->Speed == 3 && Core.SlotDevice[2] == dev, "published in its slot");
    CHECK(PipeInits == 1 && SuspInits == 1, "the host's default pipe and suspend records set up");
    p = (PUCHAR)(dev + 1);
    zero = 1;
    for (i = 0; i < HostBytes; i++)
        if (p[i] != 0)
            zero = 0;
    CHECK(zero, "the host part zeroed");
    CHECK(dev->Presented == 0, "not presented");
}

static void case_address(void)
{
    ULONG ok;

    Case = "Address Device and its wait";
    reset_fake();
    Core.Ports[0].Device = &Dev;
    ok = hcdAddress(&Core, &Core.Ports[0], 64);
    CHECK(ok == 1, "addressed");
    CHECK(Submits == 1 && LastType == XHCI_TRB_TYPE_ADDRESS_DEVICE, "Address Device submitted");
    CHECK(Sleeps == 1 && SleepMs == HCD_SETADDRESS_MS, "one sleep of HCD_SETADDRESS_MS after it");
    CHECK(AdoptSpeeds == 1 && WrongHost == 0, "the core's state to the hub classes, the host's handle to the host");
    CHECK(Dev.Mps0 == 64, "its packet size kept");
}

/* Context: test setup, no lock held. */
static void setup_restore(ULONG speed, ULONG pls, ULONG delay)
{
    static UCHAR scratch[64];
    PHCD_PORT port;

    reset_fake();
    RestoreTest = 1;
    RestoreSpeed = speed;
    ResetDelay = delay;
    Dev.SsLinkRank = speed == XHCI_SPEED_SUPER ?
                         XHCI_SS_RANK_GEN1X1 : XHCI_SS_RANK_UNKNOWN;
    RankAfterAddress = Dev.SsLinkRank;
    Dev.Speed = speed;
    Dev.DeviceDesc[0] = sizeof(RestoreDescriptor);
    Dev.DeviceDesc[1] = HCD_DESC_DEVICE;
    memcpy(RestoreDescriptor, Dev.DeviceDesc, sizeof(RestoreDescriptor));
    Core.ScratchVa = scratch;
    Dev.Ep0Pipe.Queue = &Dev.Ep0Queue;
    Dev.SlotId = 0;
    Core.SlotDevice[1] = NULL;
    Dev.ResumeRef = HCD_RKEEP_REF_BASE;
    port = &Core.Ports[0];
    port->PortId = 1;
    port->Enum.State = XHCI_ENUM_PRESENT;
    FinalPortsc = XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_PED |
                  (speed << XHCI_PORTSC_SPEED_SHIFT);
    Portsc = FinalPortsc | (pls << XHCI_PORTSC_PLS_SHIFT);
    PortAfterReset = FinalPortsc | XHCI_PORTSC_PRC | XHCI_PORTSC_CSC;
    if (pls == XHCI_PLS_U3)
        PortAfterReset |= XHCI_PORTSC_WRC;
    XferBytes = sizeof(RestoreDescriptor);
}

/* Context: serialized work, starting unlocked. */
static void case_restore_reset(ULONG speed, ULONG pls, ULONG limit, ULONG bit)
{
    PHCD_PORT port;

    Case = "reset completes on its last poll";
    setup_restore(speed, pls, limit);
    port = &Core.Ports[0];
    CHECK(hcdRkeepRestore(&Core, port), "last-poll reset can restore");
    CHECK(ResetBit == bit && SleepTotal == limit + 10 + HCD_SETADDRESS_MS &&
              ReplayCalls == 1 && Dev.ResumeRef == 0,
          "reset kind, recovery sleep and replay");
    CHECK(Submits == 2 && CmdTypes[0] == XHCI_TRB_TYPE_ENABLE_SLOT &&
              CmdTypes[1] == XHCI_TRB_TYPE_ADDRESS_DEVICE && !LockDepth,
          "enable precedes address and holds are balanced");

    Case = "reset completes one poll too late";
    setup_restore(speed, pls, limit + 10);
    CHECK(!hcdRkeepRestore(&Core, port), "a missing reset completion refuses keep");
    CHECK(ResetBit == bit && SleepTotal == limit && !Submits && !ReplayCalls,
          "stop at the reset bound before enabling a slot");
}

/* Context: serialized work, starting unlocked. */
static void case_restore_link(void)
{
    PHCD_PORT port = &Core.Ports[0];

    Case = "a device reconnects on the last link poll";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    Portsc &= ~XHCI_PORTSC_CCS;
    ConnectAt = Real + 1000;
    CHECK(hcdRkeepRestore(&Core, port) && ReplayCalls == 1 &&
              SleepTotal == 1000 + 20 + HCD_SETADDRESS_MS,
          "the last link poll allows reset and replay");

    Case = "the link stays absent across the deadline";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    Portsc &= ~XHCI_PORTSC_CCS;
    ConnectAt = Real + 1010;
    CHECK(!hcdRkeepRestore(&Core, port) && SleepTotal == 1000 &&
              !ResetBit && !Submits,
          "after the last poll the link is refused without enabling a slot");
}

/* Context: serialized work, starting unlocked. */
static void case_restore_identity_and_change(void)
{
    static const ULONG latePorts[] = {
        XHCI_PORTSC_CSC, XHCI_PORTSC_PEC, 0, 0xFFFFFFFFUL
    };
    PHCD_PORT port;
    unsigned i;

    port = &Core.Ports[0];
    Case = "replacement before acknowledgement at another speed";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    PortAfterReset ^= 1UL << XHCI_PORTSC_SPEED_SHIFT;
    CHECK(!hcdRkeepRestore(&Core, port) && !Submits,
          "speed must match before enabling a slot");

    Case = "changed link rank";
    setup_restore(XHCI_SPEED_SUPER, XHCI_PLS_U0, 10);
    RankAfterAddress = XHCI_SS_RANK_GEN1X2;
    CHECK(!hcdRkeepRestore(&Core, port) && Submits == 2 && !Submits0 &&
              !ReplayCalls, "rank must match before descriptor and replay");

    Case = "replacement before acknowledgement at the same speed";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    RestoreDescriptor[17] ^= 1;
    CHECK(!hcdRkeepRestore(&Core, port) && Submits0 == 1 && !ReplayCalls,
          "all 18 device descriptor bytes must match before replay");

    Case = "matching configuration permits replay";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    Dev.Config = SavedConfig;
    Dev.ConfigLength = sizeof(SavedConfig);
    memcpy(RestoreConfig, SavedConfig, sizeof(RestoreConfig));
    CHECK(hcdRkeepRestore(&Core, port) && Submits0 == 2 && ReplayCalls == 1,
          "replay follows both descriptors");

    Case = "same device descriptor with changed configuration";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    Dev.Config = SavedConfig;
    Dev.ConfigLength = sizeof(SavedConfig);
    RestoreConfig[sizeof(RestoreConfig) - 1] ^= 1;
    CHECK(!hcdRkeepRestore(&Core, port) && Submits0 == 2 && !ReplayCalls,
          "the final configuration byte is checked before replay");

    Case = "port changes after acknowledgement and matching descriptors";
    for (i = 0; i < sizeof(latePorts) / sizeof(latePorts[0]); i++) {
        setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
        if (i < 2)
            FinalPortsc |= latePorts[i];
        else if (i == 2)
            FinalPortsc &= ~XHCI_PORTSC_PED;
        else
            FinalPortsc = latePorts[i];
        CHECK(!hcdRkeepRestore(&Core, port) && ReplayCalls == 1,
              "final CSC, PEC, loss of enable or unreadable port fails keep");
        CHECK(Portsc == FinalPortsc && Acked == 1,
              "leave late change bits for ordinary inspection");
    }
}

/* Context: serialized work, starting unlocked. */
static void case_restore_quarantine(void)
{
    PHCD_PORT port;

    Case = "failed restore with an unconfirmed Disable Slot";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    port = &Core.Ports[0];
    FinalPortsc &= ~(XHCI_PORTSC_CCS | XHCI_PORTSC_PED);
    CmdAnswerFor[XHCI_TRB_TYPE_DISABLE_SLOT] = XHCI_CC_TRB_ERROR;
    CHECK(!hcdRkeepRestore(&Core, port) && ReplayCalls == 1,
          "departure after replay fails the restore");
    hcdRkeepDrop(&Core, port);
    CHECK(Submits == 3 && CmdTypes[2] == XHCI_TRB_TYPE_DISABLE_SLOT &&
              Resets == 1 && LastWhy == XHCI_WHY_DISABLE_SLOT,
          "disable the new slot, requesting recovery on failure");
    CHECK(SuspGone == 1, "quarantining the slot retires selective suspend");
    CHECK(port->Device == NULL && Core.SlotDevice[1] == &Dev && Dev.Gone &&
              Common[2] != 0 && !IoGone && !LockDepth,
          "quarantine the slot and its context while retiring the port");

    Case = "terminal controller before any slot is enabled";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    Core.Hc.ControllerFailed = 1;
    port->Enum.PdoExists = 1;
    WithdrawPending = 1;
    CHECK(!hcdRkeepRestore(&Core, port) && !ResetBit && !Submits,
          "a terminal controller cannot start restoring");
    hcdRkeepDrop(&Core, port);
    CHECK(!Submits && !port->Device && IoGone == 1 && Dev.Gone &&
              ReleasedRef == HCD_RKEEP_REF_BASE && !Dev.ResumeRef && !LockDepth,
          "a slotless drop gives back its claim and withdraws without commands");
    CHECK(SuspGone == 1, "slotless departure retires selective suspend");
    CHECK(port->Enum.State == XHCI_ENUM_GONE && port->AwaitSerial == 19 &&
              WithdrawReads == 1 && !hcdSettleGone(&Core, port),
          "a port with an outstanding withdrawal cannot leave Gone");
    WithdrawPending = 0;
    CHECK(hcdSettleGone(&Core, port) && port->Enum.State == XHCI_ENUM_EMPTY &&
              !port->AwaitSerial,
          "a completed withdrawal leaves the port ready for ordinary inspection");

    Case = "ordinary inspection after recovery and withdrawal";
    Core.Hc.ControllerFailed = 0;
    Portsc = FinalPortsc | XHCI_PORTSC_CSC;
    DisconnectAt = Real + HCD_DEBOUNCE_MS;
    hcdPortChanged(&Core, port);
    CHECK(SuspSamples == 1, "ordinary inspection delivers the sample once");
    CHECK(Acked == 1 && SleepTotal == HCD_DEBOUNCE_MS && !DisconnectAt &&
              !Submits && !ReplayCalls && !port->Device && !LockDepth,
          "watch the new connection through ordinary debounce before enabling a slot");
}

static void case_large_config(void)
{
    ULONG bytes;

    Case = "large configuration on xHCI EP0";
    reset_fake();
    XferBytes = 2453;
    CHECK(hcdGetConfig(&Core, &Dev, 2453, &bytes) &&
          bytes == 2453 && ConfigDmaCalls == 0 && LastSgPa == Core.ScratchPa,
          "small configuration uses ordinary scratch");
    XhciXferQueueInit(&Dev.Ep0Queue);
    XferBytes = 65535;
    CHECK(hcdGetConfig(&Core, &Dev, 65535, &bytes) &&
          bytes == 65535 && LastReq.Setup.wLength == 65535 &&
          LastReq.TransferLength == 65535 && LastSgPa == Core.ConfigDmaPa &&
          Core.ConfigDmaVa == ConfigWindow && ConfigDmaCalls == 1,
          "the full data stage uses a separate DMA window");
    XhciXferQueueInit(&Dev.Ep0Queue);
    XferBytes = 2453;
    CHECK(hcdGetConfig(&Core, &Dev, 8192, &bytes) &&
          bytes == 2453 && ConfigDmaCalls == 1 && LastSgPa == Core.ConfigDmaPa,
          "a short completion reports its actual bytes");
    reset_fake();
    ConfigDmaRefused = 1;
    CHECK(!hcdGetConfig(&Core, &Dev, 65535, &bytes) &&
          bytes == 0 && Submits0 == 0 && Core.ConfigDmaVa == NULL,
          "refusal never publishes a TD");
}

static void case_get_config(void)
{
    XHCI_ENUM_ACTION act;
    XHCI_ENUM_EVENT next;
    PHCD_PORT port;

    Case = "xHCI enumeration reads configuration header and body";
    reset_fake();
    port = &Core.Ports[0];
    Core.ScratchVa = ConfigScratch;
    Dev.Config = OldConfig;
    Dev.ConfigLength = sizeof(OldConfig);
    Dev.DeviceDesc[0] = 18;
    Dev.DeviceDesc[1] = 1;
    Dev.DeviceDesc[17] = 1;
    memset(ConfigReply, 0xA5, sizeof(ConfigReply));
    memcpy(ConfigReply, SavedConfig, sizeof(SavedConfig));
    ConfigReply[2] = 0;
    ConfigReply[3] = 32;
    ConfigReplyBytes = sizeof(ConfigReply);
    memset(&act, 0, sizeof(act));
    act.Kind = XHCI_ENUM_ACT_GET_CONFIG;
    act.Length = 9;
    port->Enum.State = XHCI_ENUM_CONFIG9;
    CHECK(hcdPerform(&Core, port, &act, &next) && next.Ok &&
          next.Value == sizeof(ConfigReply) && next.Bytes == 9 &&
          Submits0 == 1 && Allocs == 0 && OldConfigFrees == 0 && Dev.Config == OldConfig,
          "header advertises full size and leaves the old cache alone");

    act.Length = next.Value;
    port->Enum.State = XHCI_ENUM_CONFIG_FULL;
    ConfigAllocRefused = 1;
    CHECK(hcdPerform(&Core, port, &act, &next) && !next.Ok &&
          Submits0 == 1 && Dev.Config == OldConfig && OldConfigFrees == 0,
          "cache allocation refusal leaves the old cache and sends no request");
    ConfigAllocRefused = 0;
    ConfigDmaRefused = 1;
    CHECK(hcdPerform(&Core, port, &act, &next) && !next.Ok &&
          Submits0 == 1 && Dev.Config == OldConfig && OldConfigFrees == 0 && CandidateFrees == 1,
          "DMA allocation refusal frees the candidate cache");
    ConfigDmaRefused = 0;
    ConfigReplyBytes -= 1;
    CHECK(hcdPerform(&Core, port, &act, &next) && next.Ok &&
          Submits0 == 2 && next.Bytes == ConfigReplyBytes &&
          Dev.Config != OldConfig && OldConfigFrees == 1 &&
          Dev.ConfigLength == ConfigReplyBytes &&
          memcmp(Dev.Config, ConfigReply, ConfigReplyBytes) == 0,
          "copies from the large window and frees the previous cache");
    CHECK(ConfigNote == ((act.Length << 16) | ConfigReplyBytes), "short reply logs both lengths");
    CHECK(HcdThreadSameIdentity(&Core, &Dev), "the large saved configuration matches");
    ConfigReply[ConfigReplyBytes - 1] ^= 1;
    CHECK(!HcdThreadSameIdentity(&Core, &Dev), "a changed byte past 4096 breaks identity");
    CHECK(Dev.Config == Pool && CandidateFrees == 1, "identity comparison keeps the cache");
}

static void case_empty_config(void)
{
    XHCI_ENUM_ACTION act;
    XHCI_ENUM_EVENT next;
    XHCI_FUNC_SET split;

    Case = "xHCI header-only configuration with zero interfaces";
    reset_fake();
    Core.ScratchVa = ConfigScratch;
    Dev.DeviceDesc[0] = 18;
    Dev.DeviceDesc[1] = 1;
    Dev.DeviceDesc[17] = 1;
    memset(&act, 0, sizeof(act));
    act.Kind = XHCI_ENUM_ACT_GET_CONFIG;
    memcpy(ConfigReply, SavedConfig, sizeof(SavedConfig));
    ConfigReplyBytes = sizeof(SavedConfig);
    act.Length = sizeof(SavedConfig);
    Core.Ports[0].Enum.State = XHCI_ENUM_CONFIG9;
    CHECK(hcdPerform(&Core, &Core.Ports[0], &act, &next) && next.Ok &&
          next.Value == 9 && next.Bytes == 9 && Submits0 == 1 && Dev.ConfigLength == 9,
          "one request is enough for a header-only configuration");
    CHECK(XhciFuncSplit(Dev.DeviceDesc, Dev.Config, Dev.ConfigLength, &split) ==
          XHCI_FUNC_NO_SPLIT && split.Count == 0, "empty configuration stays whole");
}

/* Context: powered work under the power gate. */
static void case_reset_keep_mixed(void)
{
    PHCD_PORT port;
    PXHCI_RING_POOL pool;

    Case = "HCRST resume keep with a private deep ring";
    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    ResetKeep = 1;
    port = &Core.Ports[0];
    pool = &Core.Hc.RingPool;
    memset(&KeptPool, 0, sizeof(KeptPool));
    memset(&KeptDeep, 0, sizeof(KeptDeep));
    KeptPool.PoolIndex = 7;
    KeptPool.TransferType = XHCI_PIPE_XFER_BULK;
    KeptDeep.PoolIndex = 0xFFFFFFFFUL;
    KeptDeep.TransferType = XHCI_PIPE_XFER_ISOCH;
    KeptDeep.XferCount = HCD_ISO_DEEP_XFERS;
    Dev.Pipes[2] = &KeptPool;
    Dev.Pipes[3] = &KeptDeep;
    Dev.PoolRings = 1;
    Dev.ResumeRef = 0;
    Dev.SlotId = 3;
    Dev.Presented = 1;
    port->Enum.PdoExists = 1;
    Core.SlotDevice[3] = &Dev;
    Core.ResumeKeepOn = 1;
    CHECK(hcdRkeepDecide(&Core, port) == XHCI_RKEEP_WHY_ISOCH,
          "setting zero keeps the previous eligibility");
    Core.IsoQueueMs = 320;
    KeptDeep.XferCount = HCD_ISO_PIPE_XFERS;
    CHECK(hcdRkeepDecide(&Core, port) == XHCI_RKEEP_WHY_ISOCH,
          "the legacy grant still refuses resume keep");
    KeptDeep.XferCount = HCD_ISO_DEEP_XFERS;
    CHECK((hcdRkeepFlags(&Core, port, &Dev, 0) & XHCI_RKEEP_F_ISOCH) != 0,
          "link recovery still sees an isochronous pipe");

    hcdResumeInvalidate(&Core);
    CHECK(port->Device == &Dev && Dev.Presented && !Dev.Gone &&
          Core.ResumeKept == 1 && !Core.ResumeKeepFailed &&
          !Core.ResumeKeepRefused && Dev.ResumeEpoch == 1 && ReplayCalls == 1,
          "the mixed device survives the invalidation walk and reaches replay");
    CHECK(Dev.SlotId == 1 && Dev.ResumeRef == 0 && !ReleasedRef &&
          Dev.PoolRings == 1 && pool->InUse == 1 && pool->PeakInUse == 1 &&
          pool->Owner[KeptPool.PoolIndex] == Dev.SlotId,
          "the sole pool ring belongs to the new slot and the temporary owner is clear");
}

/* Context: powered work, no lock held. */
static PHCD_PORT setup_live_restore(void)
{
    PHCD_PORT port;

    setup_restore(XHCI_SPEED_HIGH, XHCI_PLS_U0, 10);
    LocalResume = 1;
    port = &Core.Ports[0];
    port->ResumeDevice = &Dev;
    port->ResumeCsc = 1;
    Portsc |= XHCI_PORTSC_CSC;
    Dev.ResumeRef = 0;
    Dev.SlotId = 3;
    Dev.Presented = Dev.ResumePortFence = Dev.Ep0Pipe.Paused = 1;
    Dev.Susp.State = XHCI_SUSP_ACTIVE;
    port->Enum.PdoExists = 1;
    RetainedOwner = 3;
    Core.SlotDevice[3] = &Dev;
    Common[6] = 0x3000;
    Sibling.SlotId = 2;
    Sibling.ResumeEpoch = 4;
    Sibling.Ep0Queue.Count = 1;
    Core.Ports[1].PortId = 2;
    Core.Ports[1].Device = &Sibling;
    Core.SlotDevice[2] = &Sibling;
    Core.ResumeKeepOn = Core.ResumeKeepReady = Core.ResumeKeepPending = 1;
    Core.ResumePhase = XHCI_RETRY_RESUME_PENDING;
    return port;
}

/* Context: powered work, no lock held. Drive the real port-local pass
 * through Disable Slot, shared replay and the departure fallback. */
static void case_live_restore(void)
{
    PHCD_PORT port;

    Case = "successful CSC replay with an unchanged sibling";
    port = setup_live_restore();
    hcdResumePorts(&Core);
    CHECK(Submits == 3 && CmdTypes[0] == XHCI_TRB_TYPE_DISABLE_SLOT &&
          CmdTypes[1] == XHCI_TRB_TYPE_ENABLE_SLOT &&
          CmdTypes[2] == XHCI_TRB_TYPE_ADDRESS_DEVICE, "disable before replay");
    CHECK(port->Device == &Dev && Dev.Presented && Dev.ResumeEpoch == 1 &&
          !Dev.ResumePortFence && !port->ResumeDevice && ReplayCalls == 1 &&
          RetainedOwner == Dev.SlotId && Core.ResumeKept == 1,
          "same presentation, rings rehomed and epoch advanced");
    CHECK(Core.Ports[1].Device == &Sibling && Core.SlotDevice[2] == &Sibling &&
          Sibling.ResumeEpoch == 4 && Sibling.Ep0Queue.Count == 1,
          "sibling stays on its original slot with I/O queued");

    Case = "CSC identity mismatch hands the port back for ordinary enumeration";
    port = setup_live_restore();
    RestoreDescriptor[17] ^= 1;
    hcdResumePorts(&Core);
    CHECK(!port->Device && !ReplayCalls && Core.ResumeKeepFailed == 1 &&
          (Core.PortChange[0] & 1) && Core.SlotDevice[2] == &Sibling,
          "withdraw old presentation and leave only this port for inspection");

    Case = "unproven Disable Slot pins the record and its rings";
    port = setup_live_restore();
    CmdAnswerFor[XHCI_TRB_TYPE_DISABLE_SLOT] = XHCI_CC_TRB_ERROR;
    hcdResumePorts(&Core);
    CHECK(!port->Device && Core.SlotDevice[3] == &Dev && Dev.Gone &&
          Common[6] && RetainedOwner == 3 && !LocalQuiet && !IoGone &&
          Submits == 1 && Resets == 1, "preserve hardware ownership on failed proof");

    Case = "selective suspend still refuses the changed port";
    port = setup_live_restore();
    Dev.Susp.State = XHCI_SUSP_SUSPENDED;
    hcdResumePorts(&Core);
    CHECK(!port->Device && !ReplayCalls && !LocalQuiet &&
          LoggedWhy == XHCI_RKEEP_WHY_SUSPENDED && Core.ResumeKeepRefused == 1,
          "WHY_SUSPENDED and ordinary departure");
}

/* Context: host test work, no lock held. */
static void freezeClock(const char *name, ULONG reads)
{
    Case = name;
    reset_fake();
    Frozen = 1;
    ClockReadsLeft = reads;
}

/* Context: host test work, no lock held. */
static void case_frozen(void)
{
    XHCI_TRB trb;
    ULONG bytes;
    ULONG commandPolls;
    ULONG verdictPolls;
    ULONG abortPolls;

    commandPolls = TimeoutMs / 10UL * 4UL + 383UL;
    verdictPolls = HCD_COMMAND_VERDICT_MS / 10UL * 4UL + 383UL;
    abortPolls = HCD_COMMAND_ABORT_WINDOW_MS / 10UL * 4UL + 383UL;

    freezeClock("frozen: command ring busy", 10000);
    SubmitBusy = 100000;
    CHECK(run_command() == 0 && CmdPending == 0, "busy command never published");
    CHECK(SliceWaits == commandPolls - 1UL, "busy retry stops at its poll cap");

    freezeClock("frozen: command completion", 10000);
    CHECK(hcdCommandWaitDone(&Core) == 0, "no completion");
    CHECK(SliceWaits == commandPolls && ZeroLooks == 1, "cap and final look");

    freezeClock("frozen: ordinary command recovery", 150000);
    CmdNever = 1;
    CHECK(run_command() == 0 && Resets == 1, "recovery requested");
    CHECK(SliceWaits == commandPolls + abortPolls - 1UL,
          "completion and ordinary recovery both capped");

    freezeClock("frozen: ordinary command recovery with matching rung", 150000);
    CmdNever = ArmCmdRung = 1;
    CHECK(run_command() == 0 && Resets == 1 && Core.CmdRung.Valid,
          "a matching command rung reaches abort and reset on a frozen sample");

    freezeClock("frozen: isolated command recovery", 150000);
    Core.IsolationApplies = 1;
    CmdNever = 1;
    CHECK(run_command() == 0 && Resets == 1, "recovery requested");
    CHECK(Core.CmdVerdictWaits == 1 && LastWhy == XHCI_WHY_CMD_NO_VERDICT,
          "verdict and abort phases both reached");
    CHECK(SliceWaits == commandPolls + verdictPolls + abortPolls - 2UL,
          "each isolation phase capped");

    freezeClock("frozen: budgeted probe command", 2000);
    CmdNever = 1;
    (void)stop_ep(&trb);
    CHECK(HcdBotProbeCommand(&Core, &trb, 20) == 0, "probe times out");
    CHECK(Sleeps == 398 && Resets == 0, "five ms slices, no reset handoff");

    freezeClock("frozen: EP0 queue never quiet", 100000);
    Dev.Ep0Queue.Count = 1;
    CHECK(control_in(18, &bytes) == HCD_CTL_NOT_SENT && Submits0 == 0,
          "quiet timeout publishes no transfer");
    CHECK(Sleeps == 20382 && Core.EnumTransfersTimedOut == 1,
          "one ms polls through the cap");

    freezeClock("frozen: repeated stale marks before EP0 submission", 2000);
    RemarkOnClock = 1;
    CHECK(hcdThreadControlQuiet(&Core, &Dev, 0x80, 6, 0x0100, 0, 18, 0,
                                Core.ScratchPa, 20UL, &bytes) == HCD_CTL_NOT_SENT,
          "stale marks cannot postpone EP0 submission forever");
    CHECK(Core.Hc.Tol.Stats.HaltStale == 463 && Submits0 == 0,
          "the last stale mark gets resolved at the cap");
    RemarkOnClock = 0;

    freezeClock("frozen: no EP0 completion", 10000);
    XferNever = 1;
    CHECK(control_in(18, &bytes) == HCD_CTL_NOT_SENT && Resets == 1,
          "EP0 timeout requests recovery");
    CHECK(XferWaits == 582 && Core.ScratchTainted && Dev.Ep0Stuck,
          "100 ms slices bounded and scratch remains unavailable");
    freezeClock("frozen: repeated stale marks after EP0 submission", 3000);
    XferNever = XferRemark = 1;
    CHECK(hcdThreadControlQuiet(&Core, &Dev, 0x80, 6, 0x0100, 0, 18, 0,
                                Core.ScratchPa, 20UL, &bytes) == HCD_CTL_NOT_SENT &&
          XferWaits == 1 && Core.Hc.Tol.Stats.HaltStale > 400,
          "the transfer cap bounds stale marks without event slices");
    Frozen = 0;
}

/* Context: host test work, no lock held. */
static void case_early_ep0_wakes(void)
{
    ULONG bytes;

    Case = "EP0 short probe with many early wakes per clock tick";
    reset_fake();
    ClockReadsPerTick = 300;
    WaitAnswer = RDCU_WAIT_SIGNALLED;
    XferAfter = 400;
    XferBytes = 18;
    CHECK(hcdThreadControlQuiet(&Core, &Dev, 0x80, 6, 0x0100, 0, 18, 0,
                                Core.ScratchPa, 20UL, &bytes) == HCD_CTL_DONE &&
          XferWaits == 401 && Resets == 0,
          "an advancing coarse sample permits completion after early wakes");
}

int main(void)
{
    case_get_config();
    case_empty_config();
    case_large_config();
    case_command_done();
    case_command_timeout(1000, 1, "a command's timeout");
    case_command_timeout(1000, 16, "a command's timeout on a 16 ms clock");
    case_command_timeout(0xFFFFFFFFUL - 1500UL, 1, "a command's timeout across the wrap");
    case_command_timeout(0xFFFFFFFFUL - 1500UL, 16, "a command's timeout across the wrap on a 16 ms clock");
    case_command_zero_look();
    case_wait_cancelled();
    case_busy();
    case_isolated();
    case_admission();
    case_outcomes();
    case_held();
    case_command_held();
    case_door();
    case_out_refused();
    case_quiet();
    case_frozen();
    case_early_ep0_wakes();
    case_presence();
    case_cycle_marks();
    case_device_new();
    case_address();
    case_restore_reset(XHCI_SPEED_HIGH, XHCI_PLS_U0, 500, XHCI_PORTSC_PR);
    case_restore_reset(XHCI_SPEED_SUPER, XHCI_PLS_U0, 500, XHCI_PORTSC_PR);
    case_restore_reset(XHCI_SPEED_SUPER, XHCI_PLS_U3, 1000, XHCI_PORTSC_WPR);
    case_restore_link();
    case_restore_identity_and_change();
    case_restore_quarantine();
    case_live_restore();
    case_reset_keep_mixed();
    Case = "the rest of the enumeration";
    CHECK(RestStrayCalls == 0, "no stray call of the calls this suite does not drive");
    if (RestStrayCalls != 0)
        printf("  first stray: %s\n", RestStrayLast);
    printf("test_xhci_ep0ctl: %d checks, %d failures\n", Checks, Fails);
    return Fails ? 1 : 0;
}

/* Synthetic retry clock; context: any, no lock acquired. */
RDCU_U32 RdcuSvcClockUnits(void) { return 0; }
/* Retry disabled model; context: work/deferred, controller lock held. */
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out)
{
    (void)host;
    out->MessageLost = 0;
    out->MessageBarred = 0;
    out->MessageQueryReleased = 0;
    out->MessageRemoval = 0;
    out->Powered = 0;
    out->SuspendedWhilePowered = 0;
    out->Started = 0;
    out->WindowLive = 0;
    out->LifetimeAdmitted = 0;
}

#include "wait_log_fake.h"
