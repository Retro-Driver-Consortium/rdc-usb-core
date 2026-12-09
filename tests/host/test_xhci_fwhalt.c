/*
 * test_xhci_fwhalt.c - host test of the xHCI core's time for the firmware
 * after the start's halt (src/xhci/xhci_init.c, xhciFirmwareWait; design
 * record 0071, section 5, record 0013's figure):
 *
 * - a controller found running, halted by the start, at four phases of the
 *   PC's timer tick: 220 ms in 10 ms sleeps between HCHalted seen and the
 *   reset, the firmware's model given at least three timer interrupts with
 *   the controller halted before the reset;
 * - a controller found halted: the same wait, in every case;
 * - a halt that never comes: refused at the halt, no wait, no reset;
 * - the firmware setting Run/Stop again during the wait (with HCHalted
 *   clearing, and before it clears), HCHalted clearing during it with
 *   Run/Stop clear, and the controller reading all ones
 *   after it (removed during the wait): each refused at the halt's step,
 *   no reset written;
 * - a resume's reinitialization (no resources): no wait before the reset.
 *
 * xhci_init.c is compiled into this program unchanged, by #include, as
 * test_xhci_zero64.c compiles it, with the same files linked and the same
 * model of the BAR; the time is the model's, advanced by XhciDelayMs and by
 * the bounded register waits, a timer interrupt every 55 ms reaching the
 * firmware's model only inside them, as on DOS. Register offsets and values are literals from xHCI
 * 1.2, section 5.4. The firmware's model is this project's reading of what
 * SeaBIOS needs (record 0013, section 1), not SeaBIOS.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "xhci.h"
#include "test_harness.h"

#define UNREFERENCED_PARAMETER(p) ((void)(p))

#include "rdcuhost.h"

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p = *p + (RDCU_U32)delta;
    return *p;
}

void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host)
{
    (void)host;
    return 0;
}

void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)host;
    (void)token;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    return 0;
}

#include "xhci_cmd.c"
#include "xhci_init.c"

/* ------------------------------------------------------------------ */
/* The modelled BAR, the clock and the firmware                        */
/* ------------------------------------------------------------------ */

#define OPS             0x20UL          /* CAPLENGTH of the modelled BAR */
#define RTS             0x600UL         /* RTSOFF                         */
#define R_USBCMD        (OPS + 0x00UL)
#define R_USBSTS        (OPS + 0x04UL)
#define BAR_WORDS       0x400UL
#define TICK_MS         55UL            /* the PC's timer, 54.9 ms        */

static XHCI_CORE gCore;
#define gExt (gCore.Hc)

static ULONG bar[BAR_WORDS];
static ULONG haltNever;         /* Run/Stop cleared, HCHalted never set   */
static ULONG goneAtTick;        /* from this tick on, every read all ones */
static ULONG restartAtTick;     /* the firmware sets Run/Stop again       */
static ULONG unhaltAtTick;      /* HCHalted clears, Run/Stop still clear  */
static ULONG rsAtTick;          /* Run/Stop set, HCHalted not yet clear   */
static ULONG gone;
static ULONG nowMs;
static ULONG tickPhase;         /* the first tick at nowMs == tickPhase   */
static ULONG ticks;
static ULONG ticksHalted;       /* ticks seen with the controller halted  */
static ULONG resets;
static ULONG ticksAtReset;
static ULONG haltedAtMs;        /* the clock when HCHalted was first set  */
static ULONG haltSeen;
static ULONG waitedAtReset;     /* the clock from HCHalted to the reset   */
static ULONG delays10;          /* 10 ms delays before the reset          */
static ULONG haltLateMs;        /* HCHalted this long after Run/Stop clear */
static ULONG haltDueMs;         /* the clock at which it is set, or 0     */
static ULONG goneAtRead;        /* the Nth operational read and on: ones  */
static ULONG opReads;
static ULONG cancelAtAsk;       /* the cancel word set from this ask on   */
static ULONG cancelAsks;
static ULONG fwPending;         /* the firmware's events not yet consumed */
static ULONG fwConsumed;
static ULONG fwPendingAtReset;
static ULONG belowPassive;      /* the in-place recovery's reinitialization */
static ULONG onesCmdAtTick;     /* USBCMD alone reads all ones from it    */
static ULONG onesStsAtTick;     /* USBSTS alone reads all ones from it    */
#define FW_EVENTS_AT_HALT 3UL   /* the reading record 0013 rests on: three
                                   timer interrupts after the halt */

/* The cancel word, as the contract's service reads it. */
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    (void)host;
    cancelAsks++;
    return (cancelAtAsk != 0 && cancelAsks >= cancelAtAsk) ? RDCU_CANCEL_STOPPING
                                                          : RDCU_CANCEL_NONE;
}

/* One millisecond of the model's clock: a halt that comes late, and at a
 * timer interrupt the firmware's poll of its own ring, which takes one
 * event a tick while the controller is halted (it writes none to the
 * firmware's ring then) and while it runs takes one and finds another
 * written meanwhile. */
static void tick1(void)
{
    nowMs++;
    if (haltDueMs != 0 && nowMs >= haltDueMs) {
        haltDueMs = 0;
        bar[0x24 / 4] |= 0x1UL;
        if (!haltSeen) {
            haltSeen = 1;
            haltedAtMs = nowMs;
            fwPending = FW_EVENTS_AT_HALT;
        }
    }
    if (nowMs >= tickPhase && (nowMs - tickPhase) % 55UL == 0) {
        ticks++;
        if (goneAtTick != 0 && ticks >= goneAtTick) {
            gone = 1;
        }
        if (restartAtTick != 0 && ticks == restartAtTick) {
            bar[0x20 / 4] |= 0x1UL;
            bar[0x24 / 4] &= ~0x1UL;
            fwPending = FW_EVENTS_AT_HALT;
        }
        if (rsAtTick != 0 && ticks == rsAtTick) {
            bar[0x20 / 4] |= 0x1UL;
        }
        if (unhaltAtTick != 0 && ticks == unhaltAtTick) {
            bar[0x24 / 4] &= ~0x1UL;
            fwPending = FW_EVENTS_AT_HALT;
        }
        if ((bar[0x24 / 4] & 0x1UL) != 0 && !gone) {
            ticksHalted++;
            if (fwPending != 0) {
                fwPending--;
                fwConsumed++;
            }
        } else if (!gone) {
            fwConsumed++;           /* one taken, one more written */
        }
    }
}

static ULONG grantedBytes;
static ULONG scratchpadsBeforeReset;
static ULONG scratchpadsAfterReset;
static ULONG routeHook;
static ULONG routeLegacy;
static ULONG routeCalls;
static ULONG runWrites;
static RDCU_STATUS routeAnswer;

/* Context: start work after the firmware has handed over the xHC. */
static RDCU_STATUS routeBeforeReset(void *context, RDCU_U32 phase)
{
    CHECK(context == &gCore && phase == XHCI_PSW_APPLY,
          "private route callback receives its binding and Apply");
    routeCalls++;
    CHECK(resets == 0 && runWrites == 0, "routing precedes HCRST and Run");
    CHECK((bar[R_USBSTS / 4] & XHCI_USBSTS_HCH) != 0,
          "routing follows the halt");
    CHECK((bar[0xC20 / 4] & (XHCI_USBLEGSUP_OS_OWNED |
                             XHCI_USBLEGSUP_BIOS_OWNED)) ==
          XHCI_USBLEGSUP_OS_OWNED, "routing follows verified firmware takeover");
    return routeAnswer;
}

static ULONG capRead(ULONG off)
{
    switch (off) {
    case 0x00: return 0x01000020UL;     /* HCIVERSION 1.0, CAPLENGTH 20h */
    case 0x04: return 0x04000120UL;     /* 4 ports, 1 interrupter, 32 slots */
    case 0x08: {
        ULONG count = resets ? scratchpadsAfterReset : scratchpadsBeforeReset;
        return ((count >> 5) << 21) | ((count & 31UL) << 27);
    }
    case 0x10: return 0x03000000UL;     /* HCCPARAMS1: xECP at 0xC00 */
    case 0x14: return 0x00000800UL;     /* DBOFF */
    case 0x18: return RTS;              /* RTSOFF */
    default:   return 0;
    }
}

static void setHalted(void)
{
    bar[R_USBSTS / 4] |= 0x1UL;
    if (!haltSeen) {
        haltSeen = 1;
        haltedAtMs = nowMs;
        fwPending = FW_EVENTS_AT_HALT;
    }
}

ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG barOffset)
{
    (void)ext;
    if (barOffset >= OPS && barOffset < RTS) {
        opReads++;
        if (goneAtRead != 0 && opReads >= goneAtRead) {
            gone = 1;
        }
    }
    if (gone) {
        return 0xFFFFFFFFUL;
    }
    if ((barOffset == R_USBCMD && onesCmdAtTick != 0 && ticks >= onesCmdAtTick) ||
        (barOffset == R_USBSTS && onesStsAtTick != 0 && ticks >= onesStsAtTick)) {
        return 0xFFFFFFFFUL;
    }
    if (barOffset < OPS) {
        return capRead(barOffset);
    }
    if (barOffset / 4UL >= BAR_WORDS) {
        CHECK(0, "a read inside the modelled BAR");
        return 0;
    }
    return bar[barOffset / 4UL];
}

VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG barOffset, ULONG value)
{
    (void)ext;
    if (gone) {
        return;
    }
    if (routeHook && barOffset == R_USBSTS) {
        bar[R_USBSTS / 4] &= ~(value & XHCI_USBSTS_RW1C_MASK);
        return;
    }
    if (barOffset / 4UL < BAR_WORDS) {
        bar[barOffset / 4UL] = value;
    }
    if (routeLegacy == 1 && barOffset == 0xC20UL &&
        (value & XHCI_USBLEGSUP_OS_OWNED) != 0) {
        bar[barOffset / 4UL] &= ~XHCI_USBLEGSUP_BIOS_OWNED;
    }
    if (barOffset == R_USBCMD && (value & XHCI_USBCMD_RS) != 0) {
        runWrites++;
        bar[R_USBSTS / 4] &= ~XHCI_USBSTS_HCH;
    }
    if (barOffset == R_USBCMD && (value & 0x2UL) != 0) {
        /* HCRST, completed at once. */
        bar[R_USBCMD / 4] = value & ~0x2UL;
        if (resets == 0) {
            ticksAtReset = ticksHalted;
            waitedAtReset = haltSeen ? nowMs - haltedAtMs : 0;
            fwPendingAtReset = fwPending;
        }
        resets++;
    } else if (barOffset == R_USBCMD && (value & 0x1UL) == 0 && !haltNever &&
               (bar[R_USBSTS / 4] & 0x1UL) == 0) {
        if (haltLateMs != 0) {
            haltDueMs = nowMs + haltLateMs;
        } else {
            setHalted();
        }
    }
}

VOID XhciDelayMs(PXHCI_EXTENSION ext, ULONG milliseconds)
{
    ULONG end;

    (void)ext;
    if (resets == 0 && milliseconds == 10) {
        delays10++;
    }
    end = nowMs + milliseconds;
    while (nowMs < end) {
        tick1();
    }
}

VOID XhciWrite64(PXHCI_EXTENSION ext, ULONG barOffset, ULONG low)
{
    XhciWrite32(ext, barOffset, low);
    XhciWrite32(ext, barOffset + 4UL, 0);
}

ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    return XhciRead32(ext, OPS + opOffset);
}

VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)
{
    XhciWrite32(ext, OPS + opOffset, value);
}

ULONG XhciReadRt(PXHCI_EXTENSION ext, ULONG rtOffset)
{
    return XhciRead32(ext, RTS + rtOffset);
}

ULONG XhciReadIr0(PXHCI_EXTENSION ext, ULONG irOffset)
{
    return XhciRead32(ext, RTS + 0x20UL + irOffset);
}

VOID XhciWriteIr0(PXHCI_EXTENSION ext, ULONG irOffset, ULONG value)
{
    XhciWrite32(ext, RTS + 0x20UL + irOffset, value);
}

ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    (void)ext;
    (void)port;
    return 0;
}

VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    (void)ext;
    (void)port;
    (void)value;
}

VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (void)ext;
    (void)slot;
    (void)value;
    CHECK(routeHook && runWrites, "no doorbell before Run");
}

ULONG XhciBarReader(PVOID context, ULONG byteOffset)
{
    return XhciRead32((PXHCI_EXTENSION)context, byteOffset);
}

static USHORT pciCommand;

MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                           ULONG length)
{
    (void)ext;
    memset(buffer, 0, length);
    if (offset == 0x04UL && length == 2) {
        memcpy(buffer, &pciCommand, 2);
    }
    return MP_STATUS_SUCCESS;
}

MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                            ULONG length)
{
    (void)ext;
    CHECK(offset == 0x04UL && length == 2, "only Command is written");
    memcpy(&pciCommand, buffer, 2);
    return MP_STATUS_SUCCESS;
}

/* A bounded wait on the model's clock: a reading each millisecond until
 * the bits are as wanted or the bound has passed. */
ULONG XhciWaitForBits(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                      ULONG want, ULONG timeoutMs, ULONG *lastValue)
{
    ULONG v;
    ULONG waited;

    for (waited = 0;; waited++) {
        v = XhciRead32(ext, barOffset);
        if (lastValue != NULL) {
            *lastValue = v;
        }
        if ((v & mask) == want) {
            return 1;
        }
        if (waited >= timeoutMs) {
            return 0;
        }
        tick1();
    }
}


/* ------------------------------------------------------------------ */
/* What xhci_cmd.c and xhci_init.c call that this test does not reach  */
/* ------------------------------------------------------------------ */

ULONG XhciResourcesRequired = 0;

ULONG XhciTimerArm(PXHCI_TIMERS t, ULONG index, ULONG milliseconds,
                   const VOID *context, ULONG contextLength,
                   XHCI_TIMER_FIRE *fire, XHCI_TIMER_OLDER *older,
                   XHCI_TIMER_ARMED *armed)
{
    (void)t;
    (void)index;
    (void)milliseconds;
    (void)context;
    (void)contextLength;
    (void)fire;
    (void)older;
    (void)armed;
    CHECK(routeHook && runWrites, "no timer before Run");
    return XHCI_TIMER_ARM_REFUSED;
}

ULONG XhciTimerRungPublish(XHCI_TIMER_RUNG *rung, const XHCI_TIMER_ARMED *armed,
                           ULONG epoch, ULONG generation, ULONG phase,
                           ULONG attempt)
{
    (void)rung;
    (void)armed;
    (void)epoch;
    (void)generation;
    (void)phase;
    (void)attempt;
    return 0;
}

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext;
    (void)reason;
    (void)slot;
    (void)port;
    (void)extra;
}

VOID HcdSvcRequestResetPlaced(PXHCI_EXTENSION ext, ULONG reason, ULONG extra,
                              const XHCI_RESET_REC *place)
{
    (void)ext;
    (void)reason;
    (void)extra;
    (void)place;
}

VOID HcdSvcWhyStageLocked(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                          ULONG extra)
{
    (void)ext;
    (void)reason;
    (void)slot;
    (void)extra;
}

VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext)
{
    (void)ext;
}

/* The controller block's own page, as a host with no larger ring answers. */
ULONG HcdSvcEventRing(PXHCI_EXTENSION ext, volatile XHCI_TRB **va, PULONG pa)
{
    *va = (volatile XHCI_TRB *)XhciCommonAt(ext, ext->Layout.EventRingOffset);
    *pa = XhciCommonPA(ext, ext->Layout.EventRingOffset);
    return ext->Layout.EventRingTrbs;
}

VOID XhciRootHubRetireOperations(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciRootHubDeferredWork(PXHCI_EXTENSION ext, ULONG armMode)
{
    (void)ext;
    (void)armMode;
}

ULONG XhciRootHubInit(PXHCI_EXTENSION ext, ULONG afterRestore)
{
    (void)ext;
    (void)afterRestore;
    return 0;
}

VOID XhciSlotCommandEvent(PXHCI_EXTENSION ext, ULONG completionCode,
                          ULONG control)
{
    (void)ext;
    (void)completionCode;
    (void)control;
}

VOID XhciSlotCommandAbortEnded(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciSlotCommandLost(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciSlotCommandSlotFatal(PXHCI_EXTENSION ext, ULONG completionCode,
                              ULONG control)
{
    (void)ext;
    (void)completionCode;
    (void)control;
}

VOID XhciSlotDeferredWorkForced(PXHCI_EXTENSION ext, ULONG armMode)
{
    (void)ext;
    (void)armMode;
}

VOID XhciSlotInit(PXHCI_EXTENSION ext)
{
    (void)ext;
}

VOID XhciSlotInvalidateAll(PXHCI_EXTENSION ext, ULONG controllerStopped)
{
    (void)ext;
    (void)controllerStopped;
}

VOID XhciSlotResumeSweep(PXHCI_EXTENSION ext)
{
    (void)ext;
}

ULONG XhciSlotSaveBusy(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 0;
}

ULONG XhciSlotSaveCommit(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 1;
}

ULONG XhciSlotSaveSpoiled(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 0;
}

VOID XhciEnableInterrupts(PXHCI_EXTENSION ext)
{
    (void)ext;
}

ULONG XhciEventDiscardStale(PXHCI_EXTENSION ext, PULONG fatalEvent)
{
    (void)ext;
    *fatalEvent = XHCI_RESTORE_FATAL_NONE;
    return 0;
}


/* ------------------------------------------------------------------ */
/* Scenarios                                                           */
/* ------------------------------------------------------------------ */

static UCHAR commonBuf[XHCI_HC_RESOURCES_SIZE + 0x1000UL];

/* A start on the modelled controller: found running (`running`) or
 * halted, every other knob set by the case before. `start` 1 gives the
 * resources a start has; 0 is a resume's reinitialization. */
static ULONG run(ULONG running, ULONG start)
{
    USBPORT_RESOURCES res;

    memset(&gCore, 0, sizeof(gCore));
    memset(bar, 0, sizeof(bar));
    memset(commonBuf, grantedBytes ? 0xA5 : 0, sizeof(commonBuf));
    memset(&res, 0, sizeof(res));
    gExt.HcInfo.OperationalOffset = OPS;
    gExt.HcInfo.RuntimeOffset = RTS;
    gExt.IoSpaceLength = 0x1000UL;
    gExt.HcInfoStatus = XHCI_HC_OK;
    gExt.StartVA = ((ULONG_PTR)commonBuf + 0xFFFUL) & ~(ULONG_PTR)0xFFFUL;
    gExt.StartPA = 0x10000000UL;
    gExt.Layout.TotalBytes = grantedBytes;
    gExt.ResourceBase = 0x1000UL;
    gExt.EventDelivery = XHCI_POLL_DELIVERY_POLL;
    gExt.InitBelowPassive = belowPassive;
    gExt.Signature = XHCI_EXTENSION_SIGNATURE;  /* the flags' writer's check */
    pciCommand = 0x0006U;
    gone = 0;
    nowMs = 0;
    ticks = 0;
    ticksHalted = 0;
    resets = 0;
    ticksAtReset = 0;
    haltedAtMs = 0;
    haltSeen = 0;
    waitedAtReset = 0;
    delays10 = 0;
    haltDueMs = 0;
    opReads = 0;
    cancelAsks = 0;
    fwPending = 0;
    fwConsumed = 0;
    fwPendingAtReset = 0xFFFFFFFFUL;
    bar[(OPS + 0x08UL) / 4] = 0x00000001UL;     /* PAGESIZE 4 KB */
    if (running) {
        bar[R_USBCMD / 4] = 0x00000001UL;       /* Run/Stop */
        bar[R_USBSTS / 4] = 0;
    } else {
        bar[R_USBCMD / 4] = 0;
        bar[R_USBSTS / 4] = 0x00000001UL;       /* HCHalted */
        setHalted();
    }
    /* Supported Protocol capabilities at 0xC00, as test_xhci_zero64.c. */
    bar[0xC00 / 4] = 0x03000402UL;
    bar[0xC04 / 4] = 0x20425355UL;
    bar[0xC08 / 4] = 0x00000201UL;
    bar[0xC0C / 4] = 0;
    bar[0xC10 / 4] = 0x02000002UL;
    bar[0xC14 / 4] = 0x20425355UL;
    bar[0xC18 / 4] = 0x00000203UL;
    bar[0xC1C / 4] = 0;
    if (routeLegacy) {
        bar[0xC10 / 4] |= 4UL << 8;
        bar[0xC20 / 4] = 1UL | XHCI_USBLEGSUP_BIOS_OWNED;
    }
    if (routeHook) {
        gCore.PswHook = routeBeforeReset;
        gCore.PswContext = &gCore;
    }
    return (ULONG)XhciInitController(&gExt, start ? &res : NULL);
}

static void knobs(void)
{
    haltNever = 0;
    goneAtTick = 0;
    restartAtTick = 0;
    unhaltAtTick = 0;
    rsAtTick = 0;
    haltLateMs = 0;
    goneAtRead = 0;
    cancelAtAsk = 0;
    belowPassive = 0;
    onesCmdAtTick = 0;
    onesStsAtTick = 0;
    tickPhase = 1;
    grantedBytes = 0;
    scratchpadsBeforeReset = 0;
    scratchpadsAfterReset = 0;
    routeHook = 0;
    routeLegacy = 0;
    routeCalls = 0;
    runWrites = 0;
    routeAnswer = RDCU_OK;
}

static void checkWaited(const char *what)
{
    CHECK(resets >= 1, what);
    CHECK(waitedAtReset >= 220, "220 ms from HCHalted to the reset");
    CHECK_EQ(delays10, 22, "in 10 ms sleeps");
    CHECK(ticksAtReset >= 3, "three timer interrupts to the firmware with the controller halted");
    CHECK_EQ(fwPendingAtReset, 0, "the firmware's ring drained before the reset");
    CHECK(gExt.InitStep > XHCI_INIT_STEP_RESET, "the start went past the reset");
}

/* A refusal of the wait's own: at the halt's step, no reset written. */
static void checkRefused(const char *what)
{
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_HALT, what);
    CHECK_EQ(resets, 0, "no reset");
}

static void test_running_phases(void)
{
    static const ULONG phases[4] = { 1, 14, 28, 54 };
    ULONG i;

    for (i = 0; i < 4; i++) {
        knobs();
        tickPhase = phases[i];
        (void)run(1, 1);
        checkWaited("found running: reset");
    }
}

static void test_halted(void)
{
    knobs();
    (void)run(0, 1);
    checkWaited("found halted: reset");
}

static void test_halt_never(void)
{
    knobs();
    haltNever = 1;
    (void)run(1, 1);
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_HALT, "refused at the halt");
    CHECK_EQ(resets, 0, "no reset");
    CHECK_EQ(delays10, 0, "no wait");
}

static void test_refused(ULONG which, const char *what)
{
    knobs();
    if (which == 0) {
        restartAtTick = 2;
    } else if (which == 1) {
        unhaltAtTick = 2;
    } else if (which == 3) {
        rsAtTick = 2;
    } else if (which == 4) {
        onesCmdAtTick = 3;
    } else if (which == 5) {
        onesStsAtTick = 3;
    } else {
        goneAtTick = 3;
    }
    (void)run(1, 1);
    checkRefused(what);
    CHECK_EQ(delays10, 22, "after the whole wait");
    if (which == 0 || which == 1 || which == 3) {
        /* Running again: the halt's proof withdrawn, so the failed start's
         * stop halts and fences it. */
        CHECK((gExt.Flags & XHCI_EXT_FLAG_HW_RUNNING) != 0,
              "the controller published as possibly running");
    }
}

/* A halt that comes 20 ms after Run/Stop is cleared, inside the halt's
 * bound: the wait measured from HCHalted, not from the write. */
static void test_halt_late(void)
{
    knobs();
    haltLateMs = 20;
    (void)run(1, 1);
    checkWaited("a late halt: reset");
}

/* The controller removed before the start's first operational read: no
 * wait, nothing reset. */
static void test_gone_before(void)
{
    knobs();
    goneAtRead = 1;
    (void)run(1, 1);
    CHECK_EQ(resets, 0, "gone at the start: no reset");
    CHECK_EQ(delays10, 0, "gone at the start: no wait");
}

/* The cancel word set before the wait and part way through it: refused
 * there, before the zeroing and the reset. */
static void test_cancelled(ULONG at, ULONG restart, const char *what)
{
    knobs();
    cancelAtAsk = at;
    restartAtTick = restart;
    (void)run(1, 1);
    checkRefused(what);
    CHECK_EQ(delays10, at - 1, "no sleep after the cancel");
    /* The firmware may have started it during the sleeps: published as
     * possibly running, so the failed start's stop halts and fences it. */
    CHECK((gExt.Flags & XHCI_EXT_FLAG_HW_RUNNING) != 0,
          "cancelled: the controller published as possibly running");
}

static void test_resume(void)
{
    knobs();
    (void)run(1, 0);
    CHECK(resets >= 1, "a resume resets");
    CHECK_EQ(delays10, 0, "a resume does not wait");
    CHECK_EQ(waitedAtReset, 0, "nothing between the halt and the reset");
}

/* The in-place recovery's reinitialization (no resources, below PASSIVE
 * level): no wait. */
static void test_recovery(void)
{
    knobs();
    belowPassive = 1;
    (void)run(1, 0);
    CHECK(resets >= 1, "a recovery resets");
    CHECK_EQ(delays10, 0, "a recovery does not wait");
    CHECK_EQ(waitedAtReset, 0, "nothing between the halt and the reset");
}

static void test_scratchpad_recheck(void)
{
    knobs();
    grantedBytes = 37UL * XHCI_PAGE_SIZE;
    (void)run(1, 1);
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_LAYOUT,
             "decoded count must match the grant before the reset");
    CHECK_EQ(resets, 0, "mismatched grant never reaches reset");

    knobs();
    grantedBytes = 36UL * XHCI_PAGE_SIZE;
    scratchpadsAfterReset = 1;
    (void)run(1, 1);
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_RECHECK,
             "scratchpad demand changed across reset");
    CHECK_EQ(gExt.HcInfoStatus, XHCI_HC_CHANGED,
             "changed decode refused before DMA setup");
}

static void test_scratchpad_dcbaa(void)
{
    static const ULONG counts[] = {0, 64};
    ULONG i, dcbaaPa, dcbaaOffset, arrayPa;
    ULONG entry[2];

    for (i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        knobs();
        scratchpadsBeforeReset = counts[i];
        scratchpadsAfterReset = counts[i];
        grantedBytes = (36UL + counts[i]) * XHCI_PAGE_SIZE;
        (void)run(1, 1);
        CHECK_EQ(gExt.Layout.ScratchpadCount, counts[i], "scratchpads carved");
        dcbaaPa = bar[(OPS + XHCI_OP_DCBAAP) / 4];
        CHECK_EQ(dcbaaPa, gExt.StartPA + gExt.Layout.DcbaaOffset,
                 "DCBAAP points to the DCBAA in the granted block");
        CHECK_EQ(bar[(OPS + XHCI_OP_DCBAAP + 4) / 4], 0,
                 "DCBAAP stays below 4 GB");
        dcbaaOffset = dcbaaPa - gExt.StartPA;
        if (dcbaaOffset > grantedBytes - sizeof(entry)) {
            CHECK(0, "DCBAA is inside the granted block");
            continue;
        }
        memcpy(entry, (const void *)(gExt.StartVA + dcbaaOffset), sizeof(entry));
        arrayPa = counts[i] ? gExt.StartPA + gExt.Layout.ScratchpadArrayOffset : 0;
        CHECK_EQ(entry[0], arrayPa, "DCBAA[0] is zero or the scratchpad array PA");
        CHECK_EQ(entry[1], 0, "DCBAA[0] high half is clear");
    }
}

static void test_scratchpad_reinit(void)
{
    knobs();
    grantedBytes = 36UL * XHCI_PAGE_SIZE;
    (void)run(1, 0);
    CHECK_EQ(resets, 1, "reinitialization with a matching grant resets");
    CHECK_EQ(gExt.Layout.TotalBytes, grantedBytes, "reinitialization reuses the grant");
    CHECK_EQ(bar[(OPS + XHCI_OP_DCBAAP) / 4],
             gExt.StartPA + gExt.Layout.DcbaaOffset, "reinitialization programs the DCBAA");

    knobs();
    grantedBytes = 36UL * XHCI_PAGE_SIZE;
    scratchpadsBeforeReset = 1;
    CHECK_EQ(run(1, 0), MP_STATUS_NO_RESOURCES, "existing grant is too small");
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_LAYOUT, "reinitialization checks the grant");
    CHECK_EQ(resets, 0, "mismatched grant never reaches reset");

    knobs();
    grantedBytes = 36UL * XHCI_PAGE_SIZE;
    scratchpadsAfterReset = 1;
    CHECK_EQ(run(1, 0), MP_STATUS_HW_ERROR, "changed scratchpad demand refused");
    CHECK_EQ(resets, 1, "the count changed across reset");
    CHECK_EQ(gExt.InitStep, XHCI_INIT_STEP_RECHECK, "reinitialization refuses before DMA setup");
    CHECK_EQ(gExt.HcInfoStatus, XHCI_HC_CHANGED, "capability change recorded");
    CHECK_EQ(bar[(OPS + XHCI_OP_DCBAAP) / 4], 0, "no DCBAA published on refusal");
}

static void test_route_hook(void)
{
    knobs();
    routeHook = 1;
    routeLegacy = 1;
    grantedBytes = 36UL * XHCI_PAGE_SIZE;
    (void)run(1, 1);
    CHECK(routeCalls == 1 && resets == 1 && runWrites != 0,
          "start invokes routing once before reset and reaches Run");

    knobs();
    routeHook = 1;
    routeLegacy = 1;
    routeAnswer = RDCU_E_IO;
    CHECK_EQ(run(1, 1), MP_STATUS_HW_ERROR, "route refusal fails initialization");
    CHECK(routeCalls == 1 && resets == 0 && runWrites == 0 &&
          gCore.PswStartStatus == RDCU_E_IO, "route refusal preserved before reset");
    CHECK(gCore.Hc.InitStep == XHCI_INIT_STEP_PSW, "routing refusal has its own init step");

    knobs();
    routeHook = 1;
    routeLegacy = 2;
    (void)run(1, 1);
    CHECK(routeCalls == 0 && resets == 1,
          "unanswered firmware ownership skips routing and permits reset");

    knobs();
    routeHook = routeLegacy = 1;
    (void)run(1, 0);
    CHECK(routeCalls == 0 && resets == 1,
          "reinitialization does not invoke the start routing hook");
}

int main(void)
{
    test_route_hook();
    test_running_phases();
    test_halted();
    test_halt_never();
    test_refused(0, "Run/Stop set again: refused at the halt's step");
    test_refused(1, "HCHalted clear again: refused at the halt's step");
    test_refused(2, "gone during the wait: refused at the halt's step");
    test_refused(3, "Run/Stop set, HCHalted still set: refused at the halt's step");
    test_halt_late();
    test_gone_before();
    test_refused(4, "USBCMD alone all ones after the wait: refused at the halt's step");
    test_refused(5, "USBSTS alone all ones after the wait: refused at the halt's step");
    test_cancelled(1, 0, "cancelled before the wait: refused at the halt's step");
    test_cancelled(8, 0, "cancelled part way through it: refused at the halt's step");
    test_cancelled(23, 0, "cancelled in the last sleep: refused at the halt's step");
    test_cancelled(8, 2, "restarted, then cancelled during the wait: refused");
    test_cancelled(23, 2, "restarted, then cancelled after the last sleep: refused");
    test_resume();
    test_recovery();
    test_scratchpad_recheck();
    test_scratchpad_dcbaa();
    test_scratchpad_reinit();

    printf("test_xhci_fwhalt: %d checks, %d failures\n", checks, failures);
    return failures;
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
