/*
 * test_xhci_suspctl.c - the common suspend lifecycle (record 0083).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xhci_hw.h"
#include "xhci_suspctl.h"
#include "rdcuxhc.h"

static XHCI_CORE Core;
static HCD_USB_DEVICE Device;
static HCD_PORT Port;
static HCD_PIPE Pipe;
static XHCI_TRANSFER_QUEUE Queue, Ep0Queue;
static HCD_HUB Hub;
static ULONG Speed;
static ULONG Depth;
static ULONG Locks;
static ULONG Checks;
static ULONG Failures;

#define CHECK(p) do { Checks++; if (!(p)) { \
    Failures++; printf("line %d: %s\n", __LINE__, #p); \
} } while (0)

ULONG HcdDeviceSpeedClass(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == &Core && dev == &Device && !Depth);
    return Speed;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *word)
{
    CHECK(ext == &Core.Hc && !Depth);
    Locks++;
    Depth++;
    *word = 41;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD word)
{
    CHECK(ext == &Core.Hc && Depth == 1 && word == 41);
    Depth--;
}

static void checkConfigure(RDCU_U32 found, RDCU_U32 value,
                           RDCU_BOOL ready, ULONG enabled)
{
    ULONG before = Locks;

    XhciSuspConfigure(&Core, found, value, ready);
    CHECK(Locks == before + 1 && !Depth && Core.Counters.SuspSwitchRead == found);
    CHECK(Core.SuspOn == enabled && Core.Counters.SuspSwitch == enabled);
}

static void checkConfigEnter(ULONG clears)
{
    ULONG before;

    before = Locks;
    Device.FwFirsts = 3;
    Device.FwCapable = 1;
    XhciSuspCfgEnter(&Core, &Device);
    CHECK(!Depth && Locks == before + clears);
    CHECK(Device.FwFirsts == (clears ? 0UL : 3UL));
    CHECK(Device.FwCapable == (clears ? 0UL : 1UL));
}

/* The executor's host, EP0, port and completion seams. */
static RDCU_U32 Now;
static ULONG Frozen, ClockReadsLeft, HubStaysSuspended;
static ULONG Delays;
static ULONG Stalls;
static ULONG Deferred;
static ULONG ReadPortCount;
static ULONG PortValue;
static ULONG ChangeAt;
static ULONG ClaimCount;
static ULONG PublishCount;
static ULONG WakeCount;
static ULONG ApplyCount;
static ULONG ArmAck;
static ULONG ArmMask;
static ULONG ControlCalls;
static ULONG FailControlAt;
static ULONG ReadBeforeLatch;
static ULONG Cycles;
static ULONG CycleGeneration;
static ULONG Present;
static RDCU_U32 ClientSpeed = RDCU_SPEED_SUPER;
static RDCU_U32 ClientState;
static RDCU_U32 ClientGeneration = 41;
static ULONG ReplaceOnRead;
static ULONG OpenOnRead;
static UCHAR Scratch[2];
static ULONG EndpointContext[32];
static ULONG StopCalls, StopSleeps, StopRefusals, StopFixture;
static ULONG Doorbells;

#ifndef XHCI_SUSPCTL_C_PATH
#define XHCI_SUSPCTL_C_PATH "../../src/xhci/xhci_suspctl.c"
#endif
#include XHCI_SUSPCTL_C_PATH

RDCU_DEV *RdcuXhciDevHandle(PHCD_USB_DEVICE dev)
{
    return (RDCU_DEV *)dev;
}

RDCU_BOOL RdcuSvcXhciSuspRead(RDCU_HOST *host, RDCU_DEV *dev,
                             RDCU_XHCI_SUSP_FACTS *out)
{
    RDCU_XHCI_SUSP_FUNCTION *f;

    (void)host;
    CHECK(Depth == 1 && dev == (RDCU_DEV *)&Device);
    CHECK(out->Size == sizeof(*out) && out->Version == RDCU_XHCI_SUSP_VERSION);
    if (OpenOnRead && Device.Susp.FwPending != 0) {
        ReadBeforeLatch++;
    }
    out->Present = Present;
    out->ClientHub = 0;
    out->Count = Present ? 1 : 0;
    out->SpeedClass = ClientSpeed;
    out->Group = 71;
    out->Generation = ClientGeneration;
    f = &out->Functions[0];
    f->Size = sizeof(*f);
    f->Version = RDCU_XHCI_SUSP_VERSION;
    f->Id = 46;
    f->Sequence = 3;
    f->State = ClientState;
    f->Wanted = ClientState;
    f->SleepPending = f->ActivePending = f->SleepEpoch = 0;
    f->WakeRequested = f->Closed = f->WokeHold = 0;
    f->InterfaceMask = 3;
    f->ArmedMask = ArmMask;
    f->ArmNow = 1;
    return Present;
}

void RdcuSvcXhciSuspCommit(RDCU_HOST *host, RDCU_DEV *dev,
                          const RDCU_XHCI_SUSP_ACTION *in,
                          RDCU_XHCI_SUSP_RECEIPT *out)
{
    (void)host;
    CHECK(Depth == 1 && dev == (RDCU_DEV *)&Device);
    CHECK(in->Size == sizeof(*in) && in->Version == RDCU_XHCI_SUSP_VERSION);
    CHECK(out->Size == sizeof(*out) && out->Version == RDCU_XHCI_SUSP_VERSION);
    if (in->Kind == RDCU_XHCI_SUSP_ACK_ARMED) {
        CHECK(in->Count == 1 && in->Functions[0].Id == 46);
        ArmMask = (ArmMask | in->Functions[0].ArmedSet) &
                  ~in->Functions[0].ArmedClear;
        ArmAck++;
    } else if (in->Kind == RDCU_XHCI_SUSP_APPLY_DECISION) {
        CHECK(in->Count == 1 && in->Functions[0].Sequence == 3);
        ApplyCount++;
    } else if (in->Kind == RDCU_XHCI_SUSP_CLAIM_WAKE_MARKED) {
        CHECK(in->WakeWatermark == Core.WakeSeq);
        out->ClaimedWake = ClaimCount;
        if (ClaimCount) {
            out->Batch = &ClaimCount;
        }
    } else if (in->Kind == RDCU_XHCI_SUSP_CAPABILITY_CHANGED) {
        CHECK(Device.FwCapable == in->CapabilityMask);
        out->ClaimedWake = ClaimCount;
        if (ClaimCount) {
            out->Batch = &ClaimCount;
        }
    }
}

void RdcuSvcXhciSuspPublish(RDCU_HOST *host, RDCU_DEV *dev,
                           RDCU_XHCI_SUSP_RECEIPT *out)
{
    (void)host;
    CHECK(!Depth && dev == (RDCU_DEV *)&Device);
    CHECK(out->Batch == &ClaimCount);
    out->Batch = RDCU_NULL;
    PublishCount++;
}

void HcdSuspDelay(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    CHECK(!Depth && (ms == 1 || ms == HCD_SUSP_HUB_POLL_MS));
    Delays++;
    /* The first relative delay can end early. */
    if (Delays > 1) {
        Now += ms;
    }
}

RDCU_U32 RdcuSvcClockMs(void)
{
    if (Frozen) {
        if (ClockReadsLeft-- == 0) {
            fprintf(stderr, "frozen suspend clock retry limit exceeded\n");
            exit(1);
        }
        return 0;
    }
    return Now;
}

void RdcuSvcStall(RDCU_U32 us)
{
    CHECK(!Depth && us == 50);
    if (!Frozen) {
        Stalls++;
        CHECK(Core.SuspClockMs == 0);
    }
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += delta;
    return *p;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    (void)host;
    WakeCount++;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
    CHECK(!Depth);
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
    CHECK(Depth == 1);
}

VOID HcdIoDeferred(struct _HCD_CONTROLLER *host)
{
    (void)host;
    CHECK(!Depth);
    Deferred++;
    if (Deferred == ChangeAt) {
        Device.Ep0Halted = 0;
    }
}

ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    (void)port;
    CHECK(!Depth && ext == &Core.Hc);
    ReadPortCount++;
    if (ReplaceOnRead) {
        ClientGeneration++;
        ReplaceOnRead = 0;
    }
    if (ReadPortCount == ChangeAt) {
        return PortValue & ~XHCI_PORTSC_PLS_MASK;
    }
    return PortValue;
}

VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    (void)port;
    CHECK(!Depth && ext == &Core.Hc);
    PortValue = value;
}

VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    CHECK(Depth == 1);
    if (slot != 0 && (value & 0xFFUL) < 32) {
        ext->EndpointDoorbells[slot] |= 1UL << (value & 0xFFUL);
    }
    Doorbells++;
}

/* Work or deferred, may hold the fixture controller lock. */
volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG off)
{
    (void)off;
    CHECK(ext == &Core.Hc);
    return EndpointContext;
}

VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    CHECK(!Depth && hc == &Core && pipe->SuspendPause);
    pipe->Paused++;
}

VOID HcdIoPipeResume(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    CHECK(!Depth && hc == &Core && !pipe->SuspendPause);
    pipe->Paused--;
}

ULONG HcdThreadControlOutcome(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              UCHAR type, UCHAR req, USHORT value,
                              USHORT index, ULONG length, PULONG bytes)
{
    (void)value;
    CHECK(!Depth && hc == &Core && dev == &Device);
    ControlCalls++;
    if (req == HCD_SUSP_REQ_GET_STATUS) {
        CHECK(type == HCD_SUSP_RT_IFACE_IN && length == 2);
        Scratch[0] = index == 0;
        *bytes = 2;
    }
    return ControlCalls == FailControlAt ? HCD_CTL_STALLED : HCD_CTL_DONE;
}

/* Work, controller lock not held. */
ULONG HcdThreadCommand(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control)
{
    (void)control;
    CHECK(!Depth && hc == &Core);
    if (StopFixture) {
        CHECK(XHCI_TRB_GET_TYPE(trb->Control) == XHCI_TRB_TYPE_STOP_EP &&
              (trb->Control & XHCI_TRB_SP) != 0 && Pipe.SuspStopWatch);
        StopCalls++;
        if (StopCalls <= StopRefusals) {
            return XHCI_CC_CONTEXT_STATE_ERROR;
        }
        Core.Hc.EndpointDoorbells[1] = 0;
    }
    return XHCI_CC_SUCCESS;
}

/* Work, controller lock not held. */
RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    CHECK(!Depth && ms == 1);
    StopSleeps++;
    return 0;
}

ULONG HcdCfgRewind(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe)
{
    (void)pipe;
    CHECK(!Depth && hc == &Core && dev == &Device);
    return 1;
}

ULONG HcdCfgFaultMarked(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(!Depth && hc == &Core && dev == &Device);
    return 1;
}

VOID HcdEnumCycle(PXHCI_CORE hc, ULONG location, ULONG generation)
{
    CHECK(!Depth && hc == &Core && location == Device.Location);
    Cycles++;
    CycleGeneration = generation;
}

void RdcuXhciCfgLinkReadyLocked(RDCU_DEV *dev)
{
    CHECK(Depth == 1 && dev == (RDCU_DEV *)&Device);
}

ULONG HcdHubPortStatus(PXHCI_CORE hc, PHCD_HUB hub, ULONG number,
                       PULONG status, PULONG change)
{
    (void)number;
    CHECK(!Depth && hc == &Core && hub == &Hub);
    *status = HubStaysSuspended ?
        XHCI_HUB_PORT_CONNECTION | XHCI_HUB_PORT_ENABLE | XHCI_HUB_PORT_SUSPEND : 0;
    *change = 0;
    return HubStaysSuspended;
}

ULONG HcdHubPortFeature(PXHCI_CORE hc, PHCD_HUB hub, ULONG number,
                        ULONG set, ULONG selector)
{
    (void)number;
    (void)set;
    (void)selector;
    CHECK(!Depth && hc == &Core && hub == &Hub);
    return 1;
}

static void checkSamples(void)
{
    Now = 0xFFFFFFFFUL;
    ChangeAt = 3;
    Device.Ep0Halted = 1;
    CHECK(hcdSuspArmDrain(&Core, &Device, 2) == XHCI_SUSP_RES_OK);
    CHECK(Now == 1 && Delays == 3 && Deferred == 3);
    Device.Ep0Halted = 1;
    CHECK(hcdSuspArmDrain(&Core, &Device, 0) == XHCI_SUSP_RES_NOT_SENT);
    CHECK(Delays == 3 && Deferred == 3);

    Delays = 0;
    Now = 0;
    PortValue = XHCI_PORTSC_CCS | XHCI_PORTSC_PED |
                (XHCI_PLS_U3 << XHCI_PORTSC_PLS_SHIFT);
    ChangeAt = 4;
    CHECK(hcdSuspPoll(&Core, &Device, &Port, 1, 2) == XHCI_SUSP_RES_OK);
    CHECK(Now == 2 && Delays == 3 && ReadPortCount == 4);
    PortValue = 0xFFFFFFFFUL;
    CHECK(hcdSuspPoll(&Core, &Device, &Port, 0, 2) == XHCI_SUSP_RES_TIMEOUT);
    CHECK(Delays == 3);

    hcdSuspHold(&Core, 2);
    CHECK(Core.SuspClockMs == 2 && Stalls == 40);
}

/* Context: host test work, no lock held. */
static void checkFrozenClock(void)
{
    Frozen = 1;
    ClockReadsLeft = 3500;
    Delays = 0;
    ChangeAt = 0;
    Device.Ep0Halted = 1;
    CHECK(hcdSuspArmDrain(&Core, &Device, 2) == XHCI_SUSP_RES_NOT_SENT);
    CHECK(Delays == 390);

    Delays = 0;
    ReadPortCount = 0;
    PortValue = XHCI_PORTSC_CCS | XHCI_PORTSC_PED |
                (XHCI_PLS_U3 << XHCI_PORTSC_PLS_SHIFT);
    CHECK(hcdSuspPoll(&Core, &Device, &Port, 1, 2) == XHCI_SUSP_RES_EXPIRED);
    CHECK(Delays == 390 && ReadPortCount == 391);

    Delays = 0;
    Port.Hub = &Hub;
    HubStaysSuspended = 1;
    CHECK(hcdSuspPoll(&Core, &Device, &Port, 1, 20) == XHCI_SUSP_RES_EXPIRED);
    CHECK(Delays == 390);
    HubStaysSuspended = 0;
    Port.Hub = NULL;
    Frozen = 0;
    Device.Ep0Halted = 0;
}

static void checkClientSpeed(RDCU_U32 speed, ULONG eligible, ULONG super)
{
    ULONG begun;
    ULONG wakes;
    ULONG passes;
    ULONG cycles;

    memset(&Device, 0, sizeof(Device));
    XhciSuspDeviceInit(&Device, &Port);
    Device.Location = 1;
    ClientSpeed = speed;
    ClientState = RDCU_XHCI_SUSP_CLIENT_SLEEP2;
    Present = 1;
    /* Unreadable PORTSC terminates the sequence without waiting. */
    PortValue = 0xFFFFFFFFUL;
    ChangeAt = 0;
    begun = Core.Counters.SuspSuspendsBegun;
    cycles = Cycles;
    if (super) {
        Device.Pipes[2] = &Pipe;
        ReplaceOnRead = 1;
    }
    CHECK(hcdSuspDecideOne(&Core, &Device) == eligible);
    CHECK(Core.Counters.SuspSuspendsBegun == begun + eligible);
    CHECK(Device.Susp.Ss == super);
    if (super) {
        CHECK(Device.Susp.State == XHCI_SUSP_RECOVERING && Pipe.SuspendPause);
        CHECK(Cycles == cycles + 1 && ClientGeneration == 42 &&
              CycleGeneration == 41);
    }

    if (eligible && !super) {
        wakes = Core.Counters.SuspWakesBegun;
        passes = ReadPortCount;
        Device.Susp.State = XHCI_SUSP_SUSPENDED;
        Device.SuspWakeDue = 1;
        Present = 0;
        Core.SuspClockMs = 0;
        CHECK(hcdSuspDecideOne(&Core, &Device) == 1);
        CHECK(Core.Counters.SuspWakesBegun == wakes + 1 &&
              !Device.SuspWakeDue && ReadPortCount > passes);
    }
}

static void checkReceipts(void)
{
    XHCI_LOCK_WORD word;

    XhciSuspDeviceInit(&Device, &Port);
    Present = 1;
    Core.SuspOn = 1;
    Core.RootHubStarted = 1;
    Core.SlotDevice[1] = &Device;
    Device.Location = 1;
    Device.Ep0Halted = 0;
    XhciSuspService(&Core);
    CHECK(ApplyCount == 1 && PublishCount == 0);
    Present = 0;
    XhciSuspService(&Core);
    CHECK(ApplyCount == 1);
    Present = 1;

    Core.Hc.Layout.MaxSlotsEn = 1;
    Device.SlotId = 1;
    Device.Susp.Ss = 1;
    Device.Susp.State = XHCI_SUSP_SUSPENDING;
    XhciControllerLockAcquire(&Core.Hc, &word);
    XhciSuspNotificationLocked(&Core, 1, XHCI_DN_TYPE_FUNCTION_WAKE, 0);
    CHECK(Core.Counters.FuncWakeClosed == 1 && !Device.Susp.FwPending);
    XhciSuspFwOpen(&Device.Susp);
    XhciSuspNotificationLocked(&Core, 1, XHCI_DN_TYPE_FUNCTION_WAKE, 0);
    CHECK(Device.Susp.FwPending == 1 && WakeCount == 1);
    XhciControllerLockRelease(&Core.Hc, word);
    OpenOnRead = 1;
    XhciSuspService(&Core);
    CHECK(ReadBeforeLatch == 0 && !Device.Susp.FwPending);

    Device.FwCapable = Device.FwFirsts = 3;
    FailControlAt = 2;
    CHECK(hcdSuspSsFunctions(&Core, &Device, 1) == XHCI_SUSP_RES_STALL);
    CHECK(ArmAck == 1 && ArmMask == 1 && ControlCalls == 2);
    CHECK(Core.Counters.SsSuspArms == 1 && Core.Counters.SsSuspArmRefused == 1);
    ArmMask = 3;
    FailControlAt = 4;
    CHECK(hcdSuspSsFunctions(&Core, &Device, 0) == XHCI_SUSP_RES_STALL);
    CHECK(ArmAck == 2 && ArmMask == 2 && ControlCalls == 4);

    ClaimCount = 0;
    Device.Susp.State = XHCI_SUSP_SUSPENDED;
    Device.Susp.WakeTaken = 0;
    Core.WakeSeq = 17;
    hcdSuspSample(&Core, &Device, XHCI_SUSP_EV_WAKE);
    CHECK(PublishCount == 0 && Device.SuspWakeDue &&
          Core.Counters.SuspWaitWakesCompleted == 0 &&
          Core.Counters.SuspWakeUnclaimed == 1);
    ClaimCount = 1;
    Device.Susp.State = XHCI_SUSP_SUSPENDED;
    Device.Susp.WakeTaken = 0;
    hcdSuspSample(&Core, &Device, XHCI_SUSP_EV_WAKE);
    CHECK(PublishCount == 1 && Core.Counters.SuspWaitWakesCompleted == 1);
    Core.ScratchVa = Scratch;
    XhciSuspCfgExit(&Core, &Device, NULL, 0, 0);
    CHECK(!Device.FwFirsts && !Device.FwCapable &&
          Core.Counters.SsSuspCapSettled == 1 && PublishCount == 2);

    Device.Susp.State = XHCI_SUSP_SUSPENDED;
    Port.Device = &Device;
    XhciSuspSsHubSample(&Core, &Port, 0, 0, 1);
    CHECK(Device.Susp.State == XHCI_SUSP_RECOVERING &&
          Cycles == 1 && CycleGeneration == 41);
}

/* Single-threaded fixture, no lock held. */
static void checkDoorbellStop(void)
{
    ULONG refusedDci;

    Device.SlotId = 1;
    Device.Pipes[2] = &Pipe;
    Core.Hc.Layout.MaxSlotsEn = 1;
    EndpointContext[0] = XHCI_EP_STATE_STOPPED;
    StopFixture = 1;
    StopRefusals = 0;
    Core.Hc.EndpointDoorbells[1] = 1UL << 2;
    CHECK(hcdSuspStop(&Core, &Device, 2, &refusedDci) == XHCI_SUSP_RES_OK &&
          refusedDci == 0);
    CHECK(StopCalls == 1 && StopSleeps == 0 && !Pipe.SuspStopWatch &&
          !Core.Hc.EndpointDoorbells[1]);

    StopCalls = StopSleeps = 0;
    StopRefusals = 1;
    Core.Hc.EndpointDoorbells[1] = 1UL << 2;
    CHECK(hcdSuspStop(&Core, &Device, 2, &refusedDci) == XHCI_SUSP_RES_FAILED &&
          refusedDci == 2);
    CHECK(StopCalls == 1 && StopSleeps == 0 && !Pipe.SuspStopWatch &&
          Core.Hc.EndpointDoorbells[1] != 0);
}

/* Single-threaded fixture, no lock held. */
static void checkDoorbellStopRollback(ULONG pause, ULONG queued, ULONG rings)
{
    ULONG step;
    ULONG wait;
    ULONG before;
    ULONG cycles;

    memset(&Device, 0, sizeof(Device));
    memset(&Pipe, 0, sizeof(Pipe));
    XhciSuspDeviceInit(&Device, &Port);
    Device.Location = 1;
    Device.SlotId = 1;
    Device.Pipes[2] = &Pipe;
    Device.Ep0Pipe.Queue = &Ep0Queue;
    Pipe.Queue = &Queue;
    Pipe.Paused = pause;
    Queue.Count = queued;
    Port.Device = &Device;
    EndpointContext[0] = XHCI_EP_STATE_STOPPED;
    Core.Hc.EndpointDoorbells[1] = 1UL << 2;
    StopCalls = StopSleeps = 0;
    StopRefusals = 1;
    Core.SuspClockMs = 0;
    before = Doorbells;
    cycles = Cycles;

    step = XhciSuspBegin(&Device.Susp, XHCI_SUSP_RUN_SUSPEND, 0, 1,
                         Core.SuspClockMs, &wait);
    CHECK(step == XHCI_SUSP_STEP_GATE);
    CHECK(hcdSuspRun(&Core, &Device, step, wait, XHCI_SUSP_ACTIVE,
                     41, 41) == XHCI_SUSP_OUT_REFUSED);
    CHECK(Device.Susp.State == XHCI_SUSP_ACTIVE && Cycles == cycles &&
          Device.Susp.Reason == XHCI_SUSP_WHY_FAILED);
    CHECK(StopCalls == 1 && StopSleeps == 0 && !Pipe.SuspStopWatch &&
          !Pipe.SuspendPause && Pipe.Paused == pause);
    CHECK(Doorbells == before + rings && Queue.Count == queued && !Depth);
    CHECK(Core.Hc.EndpointDoorbells[1] == (rings ? 1UL << 2 : 0));
    if (!rings) {
        ULONG refusedDci;

        CHECK(hcdSuspStop(&Core, &Device, 2, &refusedDci) == XHCI_SUSP_RES_OK);
        CHECK(StopCalls == 1 && refusedDci == 0);
    }
}

/* Single-threaded fixture, no lock held. */
int main(void)
{
    XHCI_LOCK_WORD word;
    ULONG before;

    XhciSuspConfigure(NULL, RDCU_XHCI_SUSP_DWORD, 1, RDCU_TRUE);
    CHECK(!Locks && !Core.SuspOn);
    checkConfigure(RDCU_XHCI_SUSP_ABSENT, 1, RDCU_TRUE, 0);
    checkConfigure(RDCU_XHCI_SUSP_OTHER, 1, RDCU_TRUE, 0);
    checkConfigure(RDCU_XHCI_SUSP_DWORD, 0, RDCU_TRUE, 0);
    checkConfigure(RDCU_XHCI_SUSP_DWORD, 2, RDCU_TRUE, 0);
    checkConfigure(RDCU_XHCI_SUSP_DWORD, 1, RDCU_FALSE, 0);
    checkConfigure(RDCU_XHCI_SUSP_DWORD, 1, RDCU_FALSE, 0);

    Speed = XHCI_SPEED_SUPER;
    checkConfigEnter(0);
    checkConfigure(RDCU_XHCI_SUSP_DWORD, 1, RDCU_TRUE, 1);
    Speed = XHCI_SPEED_HIGH;
    checkConfigEnter(0);
    Speed = XHCI_SPEED_SUPER;
    Device.Gone = 1;
    checkConfigEnter(0);
    Device.Gone = 0;
    Device.Hub = &Hub;
    checkConfigEnter(0);
    Device.Hub = NULL;
    checkConfigEnter(1);

    Port.ConnectGen = 7;
    Device.SuspWakeDue = 1;
    Device.FwFirsts = Device.FwCapable = Device.FwArmedAll = 3;
    XhciSuspDeviceInit(&Device, &Port);
    CHECK(XhciSuspLinkActive(&Device) && !XhciSuspDefers(&Device, 0));
    CHECK(!Device.SuspWakeDue && !Device.FwFirsts &&
          !Device.FwCapable && !Device.FwArmedAll);
    Device.Susp.State = XHCI_SUSP_SUSPENDED;
    CHECK(!XhciSuspLinkActive(&Device) && XhciSuspDefers(&Device, 0));
    CHECK(!XhciSuspDefers(&Device, 1) && !XhciSuspDefers(NULL, 0));

    XhciControllerLockAcquire(&Core.Hc, &word);
    Device.Susp.FwDropped = 2;
    hcdSuspFwDrainLocked(&Core, &Device);
    CHECK(Core.Counters.FuncWakeIgnored == 2 && !Device.Susp.FwDropped);
    Device.Susp.FwDropped = 3;
    Device.SuspWakeDue = 1;
    XhciSuspDeviceGone(&Core, &Device);
    CHECK(Core.Counters.FuncWakeIgnored == 5 && !Device.Susp.FwDropped);
    CHECK(Device.Susp.State == XHCI_SUSP_GONE && !Device.SuspWakeDue);
    XhciSuspDeviceGone(&Core, &Device);
    CHECK(Core.Counters.FuncWakeIgnored == 5);
    XhciSuspControllerDownLocked(&Core);
    CHECK(Core.PowerEpoch == 1 && Core.PowerDown && Depth == 1);
    XhciSuspControllerDownLocked(&Core);
    CHECK(Core.PowerEpoch == 2 && Core.PowerDown && Depth == 1);
    XhciControllerLockRelease(&Core.Hc, word);
    before = Locks;
    XhciSuspControllerUp(&Core);
    CHECK(!Core.PowerDown && Core.PowerEpoch == 2 && Locks == before + 1);
    XhciSuspControllerUp(&Core);
    CHECK(!Depth && Locks == before + 1);

    checkSamples();
    checkFrozenClock();
    checkReceipts();
    checkClientSpeed(RDCU_SPEED_LOW, 1, 0);
    checkClientSpeed(RDCU_SPEED_FULL, 1, 0);
    checkClientSpeed(RDCU_SPEED_HIGH, 1, 0);
    checkClientSpeed(RDCU_SPEED_SUPER_PLUS, 1, 1);
    checkClientSpeed(0xFFFFFFFFUL, 0, 0);

    checkDoorbellStop();
    checkDoorbellStopRollback(0, 1, 1);
    checkDoorbellStopRollback(1, 1, 0);
    checkDoorbellStopRollback(0, 0, 0);
    printf("%lu checks, %lu failures\n", Checks, Failures);
    return Failures != 0;
}

#include "wait_log_fake.h"

/* Context: work; this suite uses static controller storage. */
void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    (void)bytes;
    return RDCU_NULL;
}

/* Context: work; this suite uses static controller storage. */
void RdcuSvcMemFree(void *p)
{
    (void)p;
}
