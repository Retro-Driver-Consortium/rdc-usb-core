/*
 * xhci_botctl.c - Bulk-Only orchestration (record 0079).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "xhci_cfgqueue.h"
#include "xhci_botctl.h"
#include "xhci_xferio.h"
#include "xhci_enumctl.h"
#include "xhci_cfgctl.h"
#include "hcd_svc.h"
#include "xhci_hw.h"
#include "xhci_xfer.h"
#include "xhci_dbg.h"

/* Resolved sleep class, published before the suspend walk. Context: work;
   no lock held on entry; takes only the controller lock, never waits. */
void XhciBotSleepClass(XHCI_CORE *core, RDCU_U32 keepMask)
{
    RDCU_TOKEN token;

    if (core == RDCU_NULL) {
        return;
    }
    token = RdcuSvcCtlLock((RDCU_HOST *)core->Host);
    core->BotSleepMask = keepMask;
    RdcuSvcCtlUnlock((RDCU_HOST *)core->Host, token);
}

/* Resolved start values, reapplied after reset. Context: work; no lock
   held on entry; takes only the controller lock, never waits. */
void XhciBotValues(XHCI_CORE *core, RDCU_U32 enabled,
                       RDCU_U32 keepMask, RDCU_U32 testDelayMs)
{
    RDCU_TOKEN token;

    if (core == RDCU_NULL) {
        return;
    }
    token = RdcuSvcCtlLock((RDCU_HOST *)core->Host);
    core->ResumeKeepOn = enabled;
    core->ResumeKeepBot = keepMask;
#if defined(XHCI_FLAVOUR_QEMU)
    core->QemuBotDelayMs = testDelayMs;
#else
    (void)testDelayMs;
#endif
    RdcuSvcCtlUnlock((RDCU_HOST *)core->Host, token);
}

/* The medium check's bounds: each transfer, the whole check, and the
 * becoming-ready retry. */
#define HCD_BOT_XFER_MS         5000UL
#define HCD_BOT_CHECK_MS        15000UL
#define HCD_BOT_READY_STEP_MS   500UL
#define HCD_BOT_READY_MS        10000UL
#define HCD_BOT_POLL_MS         5UL
#define HCD_BOT_ATTENTIONS      4UL

/* Keep the wrappers clear of the full data slice and the hub reports. */
#define HCD_BOT_AT_DATA         0UL
#define HCD_BOT_AT_CBW          HCD_SCRATCH_BOT_TAIL
#define HCD_BOT_AT_CSW          (HCD_SCRATCH_BOT_TAIL + 32UL)
#define HCD_BOT_XFER_STALL      2UL

/* The bus's own CBW tags: a range of its own, though the device only echoes
 * them back and the class driver never sees one. */
#define HCD_BOT_TAG_BASE        0x42550000UL



/* A bound in milliseconds, read two ways so that neither a stalled clock
 * nor the time spent outside the polls lets it run long: the sleeps the
 * check itself counted, and the controller's tolerance clock (100 ms a
 * tick); the larger is the time spent. */
typedef struct _HCD_BOT_BUDGET {
    ULONG Start;                /* HcdTolNow at its start */
    ULONG ClockStart;
    ULONG Slept;                /* milliseconds of sleep counted */
    ULONG Limit;
} HCD_BOT_BUDGET, *PHCD_BOT_BUDGET;

/* A budget begun at the controller's tolerance clock. Context: work; takes no
 * lock and needs none held (a read of the clock). */
static VOID hcdBotBudgetStart(PXHCI_CORE hc, PHCD_BOT_BUDGET b,
                              ULONG limit)
{
    b->Start = HcdTolNow(hc->Host);
    b->ClockStart = RdcuSvcClockMs();
    b->Slept = 0;
    b->Limit = limit;
}

/* Context: powered work; no locks held. Use the probe clocks. */
static ULONG hcdBotBudgetLeft(PXHCI_CORE hc, const HCD_BOT_BUDGET *b)
{
    ULONG ticks;
    ULONG elapsed;

    ticks = HcdTolNow(hc->Host) - b->Start;
    if (ticks > b->Limit / 100UL) {
        return 0;
    }
    elapsed = ticks * 100UL;
    ticks = RdcuSvcClockMs() - b->ClockStart;
    if (elapsed < ticks) {
        elapsed = ticks;
    }
    if (elapsed < b->Slept) {
        elapsed = b->Slept;
    }
    return elapsed < b->Limit ? b->Limit - elapsed : 0;
}

/* Context: powered work; no locks held. */
static ULONG hcdBotBudgetSpent(PXHCI_CORE hc, const HCD_BOT_BUDGET *b)
{
    return !hcdBotBudgetLeft(hc, b);
}

/* Context: work; no lock held; may sleep. Count elapsed sleeps even
 * when the host's clocks are stalled. */
static ULONG hcdBotSleep(PXHCI_CORE hc, ULONG ms, PHCD_BOT_BUDGET a,
                         PHCD_BOT_BUDGET b, PHCD_BOT_BUDGET c)
{
    PHCD_BOT_BUDGET budgets[3];
    ULONG i;
    ULONG left;

    budgets[0] = a;
    budgets[1] = b;
    budgets[2] = c;
    for (i = 0; i < 3; i++) {
        if (budgets[i] != NULL) {
            left = hcdBotBudgetLeft(hc, budgets[i]);
            if (ms > left) {
                ms = left;
            }
        }
    }
    if (!ms || RdcuSvcSleep((RDCU_HOST *)hc->Host, ms) != RDCU_WAIT_ELAPSED) {
        return 0;
    }
    for (i = 0; i < 3; i++) {
        if (budgets[i] != NULL) {
            budgets[i]->Slept += ms;
        }
    }
    return 1;
}

/* Context: deferred/work; controller lock held; never waits. */
static ULONG xhciBotPipe(PHCD_USB_DEVICE dev, PHCD_PIPE pipe, PULONG in)
{
    if (pipe == NULL || pipe == &dev->Ep0Pipe) {
        return 0;
    }
    if (pipe->Dci == dev->BotDciIn) {
        *in = 1;
        return 1;
    }
    if (pipe->Dci == dev->BotDciOut) {
        *in = 0;
        return 1;
    }
    return 0;
}

/* Context: work on the controller work sequence; no lock held.
   The selected configuration is stable; takes no lock and never waits. */
static ULONG xhciBotShape(PHCD_USB_DEVICE dev, PULONG dciIn, PULONG dciOut)
{
    PUCHAR c;
    PHCD_PIPE pipe;
    ULONG len;
    ULONG at;
    ULONG inside;
    ULONG addr;
    ULONG dci;
    ULONG ins;
    ULONG outs;

    c = dev->Config;
    len = dev->ConfigLength;
    if (c == NULL || len < 9 || c[4] != 1 || dev->ConfigValue == 0 ||
        dev->ConfigValue != (ULONG)c[5]) {
        return 0;
    }
    inside = 0;
    ins = 0;
    outs = 0;
    for (at = 0; at + 2 <= len;) {
        if (c[at] < 2 || at + c[at] > len) {
            return 0;
        }
        if (c[at + 1] == 4 && c[at] >= 9) {
            if (inside) {
                break;
            }
            if (c[at + 2] == 0 && c[at + 3] == dev->Alternate[0]) {
                if (c[at + 5] != 0x08 || c[at + 6] != 0x06 ||
                    c[at + 7] != 0x50 || c[at + 4] != 2) {
                    return 0;
                }
                inside = 1;
            }
        } else if (inside && c[at + 1] == 5 && c[at] >= 7) {
            if ((c[at + 3] & 0x03) != 0x02) {
                return 0;
            }
            addr = (ULONG)c[at + 2];
            dci = ((addr & 0x0FUL) * 2UL) + ((addr & 0x80UL) != 0 ? 1UL : 0UL);
            if (dci < 2 || dci >= 32) {
                return 0;
            }
            pipe = dev->Pipes[dci];
            if (pipe == NULL || pipe->TransferType != XHCI_PIPE_XFER_BULK ||
                pipe->Streams != NULL) {
                return 0;
            }
            if ((addr & 0x80UL) != 0) {
                ins++;
                *dciIn = dci;
            } else {
                outs++;
                *dciOut = dci;
            }
        }
        at += c[at];
    }
    return (inside && ins == 1 && outs == 1) ? 1UL : 0UL;
}

/* Context: deferred/work; controller lock held; never waits. */
void XhciBotAdmit(PHCD_USB_DEVICE dev, PHCD_PIPE pipe, RDCU_XFER *xfer,
                   RDCU_XHCI_BOT_BYTES *bot)
{
    ULONG in;
    dev->BotLatch = 0;
    bot->Observed = 0;
    if (dev->BotShape && xhciBotPipe(dev, pipe, &in)) {
        XhciBotSubmit(&dev->Bot, in, (ULONG)xfer->Length,
            (!in && xfer->Length == XHCI_BOT_CBW_BYTES &&
             bot->SubmitBytes == XHCI_BOT_CBW_BYTES) ? bot->Submit : NULL);
    }
}

/* Context: deferred/work; no lock held; takes controller lock, never waits. */
void XhciBotEnd(PXHCI_CORE core, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                 RDCU_XHCI_BOT_BYTES *bot, ULONG result, ULONG requested,
                 ULONG moved, const UCHAR *setup, const UCHAR *head,
                 ULONG headBytes)
{
    RDCU_TOKEN token;
    UCHAR copy[32];
    UCHAR s[8];
    const UCHAR *bytes;
    ULONG in, i, type, ep, ok, need;

    if (headBytes > 32 || headBytes > moved || head == NULL) {
        headBytes = 0;
    }
    for (i = 0; i < headBytes; i++) { copy[i] = head[i]; }
    if (setup != NULL) {
        for (i = 0; i < 8; i++) { s[i] = setup[i]; }
    }
    token = RdcuSvcCtlLock((RDCU_HOST *)core->Host);
    if (bot->Observed) {
        RdcuSvcCtlUnlock((RDCU_HOST *)core->Host, token);
        return;
    }
    bot->Observed = 1;
    bot->EndBytes = headBytes;
    for (i = 0; i < headBytes; i++) { bot->End[i] = copy[i]; }
    if (!dev->BotShape) {
        RdcuSvcCtlUnlock((RDCU_HOST *)core->Host, token);
        return;
    }
    ok = result == XHCI_BOT_XFER_OK;
    if (pipe == &dev->Ep0Pipe && setup != NULL) {
        type = s[0];
        if ((type == 0xA1 && s[1] == XHCI_BOT_REQ_MAX_LUN) ||
            (type == 0x21 && s[1] == XHCI_BOT_REQ_RESET)) {
            XhciBotClassRequest(&dev->Bot, s[1],
                ok && (s[1] == XHCI_BOT_REQ_RESET || headBytes >= 1),
                result == XHCI_BOT_XFER_STALL,
                headBytes >= 1 ? copy[0] : 0, headBytes >= 1 ? 1 : 0);
        } else if ((type & 0x60UL) == 0x20UL && (type & 0x1FUL) == 1) {
            XhciBotClassRequest(&dev->Bot, s[1], ok, 0, 0, 0);
        } else if (type == 2 && s[1] == 1 && s[2] == 0 && s[3] == 0) {
            ep = s[4] & 0x8FUL;
            if (dev->Pipes[dev->BotDciIn] != NULL &&
                ep == dev->Pipes[dev->BotDciIn]->EndpointAddress) {
                XhciBotClearHalt(&dev->Bot, 1, ok);
            } else if (dev->Pipes[dev->BotDciOut] != NULL &&
                       ep == dev->Pipes[dev->BotDciOut]->EndpointAddress) {
                XhciBotClearHalt(&dev->Bot, 0, ok);
            }
        } else if ((type == 0 && s[1] == 9) || (type == 1 && s[1] == 11)) {
            XhciBotOther(&dev->Bot);
        }
    } else if (xhciBotPipe(dev, pipe, &in)) {
        need = moved < 32 ? moved : 32;
        bytes = headBytes >= need ? copy : NULL;
        XhciBotComplete(&dev->Bot, in, result, moved, requested, bytes);
    }
    RdcuSvcCtlUnlock((RDCU_HOST *)core->Host, token);
}

/* Context: work; no lock held; takes controller lock, never waits. */
VOID XhciBotSlowEnd(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG event,
                   PHCD_PIPE pipe, ULONG result)
{
    RDCU_TOKEN token;
    ULONG first;
    ULONG dciIn;
    ULONG dciOut;
    ULONG shape;
    ULONG ok;
    ULONG in;

    ok = result == XHCI_BOT_XFER_OK;
    if (event == RDCU_XHCI_BOT_EV_SELECT_CONFIG && ok) {
        first = dev->BotConfigured ? 0UL : 1UL;
        dev->BotConfigured = 1;
        dciIn = 0;
        dciOut = 0;
        shape = (hc->ResumeKeepOn && hc->ResumeKeepBot != 0) && xhciBotShape(dev, &dciIn, &dciOut);
        token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
        if (shape) {
            if (!dev->BotShape) {
                XhciBotInit(&dev->Bot);
            }
            dev->BotShape = 1;
            dev->BotDciIn = dciIn;
            dev->BotDciOut = dciOut;
            XhciBotSelected(&dev->Bot, first, 0);
        } else {
            dev->BotShape = 0;
            XhciBotInit(&dev->Bot);
        }
        RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
        return;
    }
    if (event == RDCU_XHCI_BOT_EV_SELECT_CONFIG) {
        dev->BotConfigured = 1;
    }
    if (!dev->BotShape) {
        return;
    }
    shape = 1;
    if (event == RDCU_XHCI_BOT_EV_SELECT_IFACE && ok) {
        dciIn = 0;
        dciOut = 0;
        shape = xhciBotShape(dev, &dciIn, &dciOut) && dciIn == dev->BotDciIn &&
                dciOut == dev->BotDciOut;
    }
    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    switch (event) {
    case RDCU_XHCI_BOT_EV_SELECT_IFACE:
        if (ok && shape) {
            XhciBotSelected(&dev->Bot, 0, 1);
        } else if (ok) {
            dev->BotShape = 0;
            XhciBotInit(&dev->Bot);
        } else {
            XhciBotOther(&dev->Bot);
        }
        break;
    case RDCU_XHCI_BOT_EV_RESET_CLEAR:
        if (xhciBotPipe(dev, pipe, &in)) {
            XhciBotClearHalt(&dev->Bot, in, ok);
        } else {
            XhciBotOther(&dev->Bot);
        }
        break;
    case RDCU_XHCI_BOT_EV_RESET_PORT:
        if (ok) {
            XhciBotPortReset(&dev->Bot);
        } else {
            XhciBotOther(&dev->Bot);
        }
        break;
    default:
        /* An abort, a host-only reset, a failed select. */
        XhciBotOther(&dev->Bot);
        break;
    }
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
}

/* Context: deferred/work; controller lock held; takes no lock, never waits. */
VOID XhciBotXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    dev->BotXferArmed = 0;
    dev->BotXferDone = 1;
    RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->XferDoneEvent);
}

/* Context: deferred/work; controller lock held; takes no lock, never waits. */
static ULONG xhciBotPortCycleLocked(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    ULONG port;
    ULONG bit;

    port = dev->Location;
    if (port == 0 || port > HCD_PORT_COUNT) {
        return 1;
    }
    bit = 1UL << ((port - 1) % 32UL);
    return ((hc->PortCycle[(port - 1) / 32UL] & bit) != 0 ||
            (hc->PortRepresent[(port - 1) / 32UL] & bit) != 0) ? 1UL : 0UL;
}

/* Context: deferred/work; no lock held; takes controller lock, never waits. */
ULONG XhciBotFlags(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_TOKEN token;
    ULONG flags;

    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    flags = 0;
    if (hc->ResumeKeepOn && (hc->ResumeKeepBot & hc->BotSleepMask) != 0) {
        flags = XHCI_RKEEP_F_BOT_ON;
        if (dev->BotShape) {
            flags |= XHCI_RKEEP_F_BOT;
            if (XhciBotKeepable(&dev->Bot)) {
                flags |= XHCI_RKEEP_F_BOT_SYNC;
            }
        }
    }
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    return flags;
}

/* Context: work or deferred; controller lock held; never waits. */
static ULONG hcdBotIdleLocked(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    return dev->BotShape && XhciBotKeepable(&dev->Bot) &&
           !dev->Gone && !HCD_DEV_FROZEN(dev) && !dev->BotXferArmed &&
           HcdIoDeviceIdleLocked(dev) && XhciCfgQueueIdleLocked(dev) &&
           RdcuSvcDevRequestsIdle((RDCU_HOST *)hc->Host, RdcuXhciDevHandle(dev)) &&
           !xhciBotPortCycleLocked(hc, dev);
}

/* Context: powered work, no lock held; takes the controller lock. One
 * successful admission consumes the snapshot for the current sleep. */
ULONG XhciBotLatch(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_TOKEN token;
    ULONG ok;

    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    ok = dev->BotFenced && dev->BotLatch && !dev->BotKeeping && !dev->BotProbeFault &&
         dev->BotCaptureGen == hc->BotSleepGen && dev->BotRecorded.Source &&
         dev->Location > 0 && dev->Location <= XHCI_MAX_ROOT_PORTS &&
         hc->Ports[dev->Location - 1].Device == dev &&
         hc->Ports[dev->Location - 1].ConnectGen == dev->BotCaptureConnect &&
         hcdBotIdleLocked(hc, dev);
    if (ok) {
        dev->BotKeeping = 1;
    }
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    return ok;
}

/*
 * One transfer of the bus's own, on the paused Bulk-In or Bulk-Out pipe:
 * `length` bytes at `at` in the scratch, published under the controller
 * lock as the hub's status read is (hcd_hub.c), its completion routed to
 * BotXfer's flags (XhciBotXferRetired) and awaited, polled, within
 * HCD_BOT_XFER_MS. A timed-out TD may still write to scratch. Capture
 * quarantines scratch under this slot until departure or HCRST. Wake
 * follows the ordinary reset path. Returns success, a retired STALL
 * or failure, with bytes moved on retirement. Context: powered work;
 * may sleep. Takes short controller holds outside waits.
 */
static ULONG hcdBotXfer(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                        PHCD_PIPE pipe, ULONG at, ULONG length, ULONG in,
                        PHCD_BOT_BUDGET cmd, PHCD_BOT_BUDGET check,
                        PHCD_BOT_BUDGET extra, PULONG moved)
{
    USBPORT_SCATTER_GATHER_LIST sg;
    XHCI_NORMAL_REQUEST nreq;
    XHCI_TRB trbs[XHCI_XFER_MAX_CONTROL_TRBS];
    RDCU_TOKEN token;
    PUCHAR b;
    ULONG answer;
    ULONG done;
    LONG usbd;
    ULONG i;

    *moved = 0;
    if (!length ||
        !((at == HCD_BOT_AT_DATA && length <= HCD_SCRATCH_CONTROL_BYTES) ||
          (at == HCD_BOT_AT_CBW && length == XHCI_BOT_CBW_BYTES) ||
          (at == HCD_BOT_AT_CSW && length == XHCI_BOT_CSW_BYTES)) ||
        hc->ScratchPa > 0xFFFFFFFFUL - at - (length - 1UL)) {
        return 0;
    }
    b = (PUCHAR)&sg;
    for (i = 0; i < sizeof(sg); i++) {
        b[i] = 0;
    }
    sg.SgElementCount = 1;
    sg.SgElement[0].SgPhysicalAddressLo = hc->ScratchPa + at;
    sg.SgElement[0].SgTransferLength = length;
    sg.SgElement[0].SgOffset = 0;
    b = (PUCHAR)&nreq;
    for (i = 0; i < sizeof(nreq); i++) {
        b[i] = 0;
    }
    nreq.TransferLength = length;
    nreq.DirectionIn = in;
    nreq.MaxPacketSize = pipe->MaxPacketSize;
    nreq.MaxBurstSize = pipe->Ep.MaxBurstSize;
    nreq.PacketAlign = hc->Hc.PacketAlign;
    nreq.SgList = &sg;
    nreq.TdSizeForm = XhciTdSizeFormOf(hc->Hc.HcInfo.HciVersion);

    /* A bound already spent publishes nothing: only a TD left outstanding
     * is worth the scratch's taint and the controller's reset below. */
    if (hcdBotBudgetSpent(hc, cmd) || hcdBotBudgetSpent(hc, check) ||
        (extra != NULL && hcdBotBudgetSpent(hc, extra))) {
        return 0;
    }
    answer = XHCI_XFER_BUSY;
    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    /* Task 50.30 step 3: nothing is published for a frozen device. */
    if (!dev->Gone && !pipe->Closed && !pipe->Halted && !dev->BotXferArmed &&
        !HCD_DEV_FROZEN(dev) &&
        (!dev->BotFenced || dev->BotLatch || dev->BotProbeFault)) {
        dev->BotXferDone = 0;
        answer = XhciXferSubmitNormal(pipe->Queue, pipe->Ring, &nreq, in,
                                      &dev->BotXfer, dev, trbs,
                                      XHCI_XFER_MAX_CONTROL_TRBS);
        if (answer == XHCI_XFER_OK) {
            dev->BotXferArmed = 1;
            if (at == HCD_BOT_AT_CBW) {
                dev->BotProbeFault = 1;
            }
            XhciWriteDoorbell(&hc->Hc, dev->SlotId, pipe->Dci);
        }
    }
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    if (answer != XHCI_XFER_OK) {
        return 0;
    }
    done = 0;
    for (;;) {
        token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
        done = dev->BotXferDone;
        RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
        if (done || hcdBotBudgetSpent(hc, cmd) ||
            hcdBotBudgetSpent(hc, check) ||
            (extra != NULL && hcdBotBudgetSpent(hc, extra))) {
            break;
        }
        (VOID)HcdDrainPending(hc->Host);
        if (!hcdBotSleep(hc, HCD_BOT_POLL_MS, cmd, check, extra)) {
            break;
        }
    }
    if (!done) {
        if (dev->BotCapturing) {
            hc->ScratchHeld = dev->SlotId;
        } else {
            hc->ScratchTainted = 1;
            HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_BOT_XFER, dev->SlotId, 0, 0);
        }
        XhciLogNote(&hc->Hc, "bot.check.timeout", (dev->SlotId << 8) | pipe->Dci);
        return 0;
    }
    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    usbd = dev->BotXfer.UsbdStatus;
    *moved = dev->BotXfer.BytesTransferred;
    dev->BotXferDone = 0;
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    if (*moved > length) {
        *moved = length;
    }
    if (done && !hcdBotBudgetSpent(hc, cmd) &&
        !hcdBotBudgetSpent(hc, check) &&
        (extra == NULL || !hcdBotBudgetSpent(hc, extra))) {
        if (usbd == XHCI_USBD_STATUS_STALL_PID) {
            return HCD_BOT_XFER_STALL;
        }
        return usbd == XHCI_USBD_STATUS_SUCCESS;
    }
    return 0;
}

/* Context: powered work; no locks held. Bound EP0 and endpoint recovery
 * commands by the same absolute probe deadlines as the bulk transfers. */
static ULONG hcdBotTimeLeft(PXHCI_CORE hc, PHCD_BOT_BUDGET cmd,
                            PHCD_BOT_BUDGET check, PHCD_BOT_BUDGET extra)
{
    ULONG limit;
    ULONG left;

    limit = hcdBotBudgetLeft(hc, check);
    left = hcdBotBudgetLeft(hc, cmd);
    if (left < limit) {
        limit = left;
    }
    if (extra != NULL) {
        left = hcdBotBudgetLeft(hc, extra);
        if (left < limit) {
            limit = left;
        }
    }
    return limit;
}

/* Context: powered work with client admission fenced; no locks held.
 * BOT 5.3.2 and 5.3.3 require a data halt cleared before reading the CSW
 * and allow one retry of a stalled CSW. xHCI 4.6.8 and 4.6.10 restart
 * the halted endpoint at the software dequeue after the retired TD. */
static ULONG hcdBotClearStall(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                              PHCD_BOT_BUDGET cmd, PHCD_BOT_BUDGET check,
                              PHCD_BOT_BUDGET extra)
{
    XHCI_TRB trb;
    RDCU_TOKEN token;
    ULONG bytes;
    ULONG pa;
    ULONG dcs;
    ULONG limit;

    limit = hcdBotTimeLeft(hc, cmd, check, extra);
    if (HcdBotProbeControl(hc, dev, 0x02, 1, 0, (USHORT)pipe->EndpointAddress,
                           0, limit, &bytes) != HCD_CTL_DONE ||
        XhciTrbResetEndpoint(&trb, dev->SlotId, pipe->Dci, 0) != XHCI_RING_OK ||
        !HcdBotProbeCommand(hc, &trb, hcdBotTimeLeft(hc, cmd, check, extra))) {
        return 0;
    }
    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    pa = XhciRingDequeuePA(pipe->Ring);
    dcs = XhciRingDequeueCycle(pipe->Ring);
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    if (XhciTrbSetTrDequeue(&trb, dev->SlotId, pipe->Dci, pa, dcs) != XHCI_RING_OK ||
        !HcdBotProbeCommand(hc, &trb, hcdBotTimeLeft(hc, cmd, check, extra))) {
        return 0;
    }
    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    pipe->Halted = 0;
    pipe->SeqUsed = 0;
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    return 1;
}

/* Context: powered work, no locks held; may wait. BOT 5.3 owns the
 * transport from CBW publication through validated CSW. An interrupted
 * sequence after publication leaves the device fenced for departure. */
static ULONG hcdBotCommand(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           const UCHAR *cdb, ULONG cdbLength,
                           ULONG dataLength, PHCD_BOT_BUDGET check,
                           PHCD_BOT_BUDGET extra, PULONG status,
                           PULONG usable)
{
    HCD_BOT_BUDGET cmd;
    PUCHAR s;
    PHCD_PIPE pin;
    PHCD_PIPE pout;
    ULONG moved;
    ULONG data;
    ULONG residue;
    ULONG tag;
    ULONG answer;

    s = (PUCHAR)hc->ScratchVa;
    pin = dev->Pipes[dev->BotDciIn];
    pout = dev->Pipes[dev->BotDciOut];
    if (s == NULL || pin == NULL || pout == NULL ||
        dataLength > HCD_SCRATCH_CONTROL_BYTES ||
        hcdBotBudgetSpent(hc, check) ||
        (extra != NULL && hcdBotBudgetSpent(hc, extra))) {
        return 0;
    }
    hcdBotBudgetStart(hc, &cmd, HCD_BOT_XFER_MS);
    tag = HCD_BOT_TAG_BASE | (++hc->BotTag & 0xFFFFUL);
    XhciBotBuildCbw(s + HCD_BOT_AT_CBW, tag, dataLength, dataLength != 0,
                    cdb, cdbLength);
    answer = hcdBotXfer(hc, dev, pout, HCD_BOT_AT_CBW, XHCI_BOT_CBW_BYTES, 0,
                       &cmd, check, extra, &moved);
    if (answer != 1 || moved != XHCI_BOT_CBW_BYTES) {
        if (answer == HCD_BOT_XFER_STALL) {
            (VOID)hcdBotClearStall(hc, dev, pout, &cmd, check, extra);
        }
        return 0;
    }
    data = 0;
    if (dataLength != 0) {
        answer = hcdBotXfer(hc, dev, pin, HCD_BOT_AT_DATA, dataLength, 1,
                           &cmd, check, extra, &data);
        if (answer == HCD_BOT_XFER_STALL) {
            answer = hcdBotClearStall(hc, dev, pin, &cmd, check, extra);
        }
        if (answer != 1) {
            return 0;
        }
    }
    answer = hcdBotXfer(hc, dev, pin, HCD_BOT_AT_CSW, XHCI_BOT_CSW_BYTES, 1,
                       &cmd, check, extra, &moved);
    if (answer == HCD_BOT_XFER_STALL &&
        hcdBotClearStall(hc, dev, pin, &cmd, check, extra)) {
        answer = hcdBotXfer(hc, dev, pin, HCD_BOT_AT_CSW, XHCI_BOT_CSW_BYTES, 1,
                           &cmd, check, extra, &moved);
    }
    if (answer != 1 ||
        !XhciBotParseCsw(s + HCD_BOT_AT_CSW, moved, tag, dataLength, status,
                         &residue) || *status == 2) {
        return 0;
    }
    dev->BotProbeFault = 0;
    *usable = XhciBotUsable(data, dataLength, residue);
    return 1;
}

#define HCD_BOT_PROBE_FAILED  0UL
#define HCD_BOT_PROBE_DONE    1UL
#define HCD_BOT_PROBE_SENSE   2UL

typedef struct _HCD_BOT_SENSE {
    ULONG Key;
    ULONG Asc;
    ULONG Ascq;
} HCD_BOT_SENSE;

/* Context: powered work, no locks held; may wait. A failed command's
 * sense belongs to that command. Only reset attention may be retried. */
static ULONG hcdBotProbe(PXHCI_CORE hc, PHCD_USB_DEVICE dev, const UCHAR *cdb,
                         ULONG cdbLength, ULONG length, PHCD_BOT_BUDGET check,
                         PHCD_BOT_BUDGET extra, PULONG bytes,
                         HCD_BOT_SENSE *sense)
{
    static const UCHAR requestSense[6] = {XHCI_BOT_OP_REQUEST_SENSE, 0, 0, 0, 18, 0};
    ULONG attempt;
    ULONG status;

    for (attempt = 0; attempt <= HCD_BOT_ATTENTIONS; attempt++) {
        if (hcdBotBudgetSpent(hc, check) ||
            (extra != NULL && hcdBotBudgetSpent(hc, extra))) {
            return HCD_BOT_PROBE_FAILED;
        }
        if (!hcdBotCommand(hc, dev, cdb, cdbLength, length, check, extra,
                           &status, bytes)) {
            return HCD_BOT_PROBE_FAILED;
        }
        if (status == 0) {
            return HCD_BOT_PROBE_DONE;
        }
        if (!hcdBotCommand(hc, dev, requestSense, sizeof(requestSense), 18,
                           check, extra, &status, bytes)) {
            return HCD_BOT_PROBE_FAILED;
        }
        if (status != 0 ||
            !XhciBotParseSense((PUCHAR)hc->ScratchVa, *bytes, &sense->Key,
                               &sense->Asc, &sense->Ascq)) {
            return HCD_BOT_PROBE_FAILED;
        }
        if (sense->Key != 6 || sense->Asc != 0x29) {
            break;
        }
    }
    if (sense->Key == 2 && sense->Asc == 4 && sense->Ascq != 1) {
        dev->BotCaptureWhy = XHCI_RKEEP_WHY_BOT_STOPPED;
    }
    return HCD_BOT_PROBE_SENSE;
}

/* Context: powered work, no locks held. Main and becoming-ready deadlines
 * apply to every command including REQUEST SENSE. */
static ULONG hcdBotReady(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         PHCD_BOT_BUDGET check, PXHCI_BOT_CAP cap)
{
    static const UCHAR tur[6] = {XHCI_BOT_OP_TEST_UNIT_READY, 0, 0, 0, 0, 0};
    HCD_BOT_BUDGET ready;
    PHCD_BOT_BUDGET extra;
    HCD_BOT_SENSE sense;
    ULONG answer;
    ULONG bytes;

    extra = NULL;
    for (;;) {
        answer = hcdBotProbe(hc, dev, tur, sizeof(tur), 0, check,
                             extra, &bytes, &sense);
        if (answer == HCD_BOT_PROBE_DONE) {
            return 1;
        }
        if (answer == HCD_BOT_PROBE_FAILED) {
            return 0;
        }
        switch (XhciBotTurSense(sense.Key, sense.Asc, sense.Ascq)) {
        case XHCI_BOT_TUR_NO_MEDIUM:
            cap->Kind = XHCI_BOT_CAP_NO_MEDIUM;
            return 1;
        case XHCI_BOT_TUR_BECOMING:
            if (extra == NULL) {
                hcdBotBudgetStart(hc, &ready, HCD_BOT_READY_MS);
                extra = &ready;
            }
            if (!hcdBotSleep(hc, HCD_BOT_READY_STEP_MS, check, extra, NULL)) {
                return 0;
            }
            break;
        default:
            return 0;
        }
    }
}

#define HCD_BOT_VPD_ALLOC 255UL

/* Context: powered work, no locks held; may wait. SPC INQUIRY vital
 * product data header gives the length after its four-byte header. */
static ULONG hcdBotVpd(PXHCI_CORE hc, PHCD_USB_DEVICE dev, UCHAR page,
                       PHCD_BOT_BUDGET check, PULONG length)
{
    UCHAR cdb[6] = {0x12, 1, 0, 0, HCD_BOT_VPD_ALLOC, 0};
    HCD_BOT_SENSE sense;
    PUCHAR s;
    ULONG bytes;
    ULONG answer;

    cdb[2] = page;
    *length = 0;
    answer = hcdBotProbe(hc, dev, cdb, sizeof(cdb), HCD_BOT_VPD_ALLOC, check, NULL,
                         &bytes, &sense);
    if (answer == HCD_BOT_PROBE_SENSE && sense.Key == 5 &&
        (sense.Asc == 0x20 || sense.Asc == 0x24)) {
        return 1;
    }
    s = (PUCHAR)hc->ScratchVa;
    if (answer != HCD_BOT_PROBE_DONE || bytes < 4 || s[1] != page) {
        return 0;
    }
    *length = ((ULONG)s[2] << 8) | s[3];
    if (page != 0 && bytes == HCD_BOT_VPD_ALLOC && *length > bytes - 4) {
        /* A full bounded read can identify an oversized optional page,
         * but it cannot provide serial bytes safe to compare. */
        *length = 0;
    }
    return *length <= bytes - 4;
}

/* Context: powered work, no locks held; may wait. USB 2.0 9.6.7:
 * read the full string in the language that returned the bus identity. */
static ULONG hcdBotUsbSerial(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                             PHCD_BOT_BUDGET check, PXHCI_BOT_ID id)
{
    PUCHAR s;
    ULONG bytes;
    ULONG index;
    ULONG outcome;
    ULONG i;

    index = dev->DeviceDesc[16];
    if (!index || !dev->SerialLang) {
        return 0;
    }
    s = (PUCHAR)hc->ScratchVa;
    outcome = HcdBotProbeControl(hc, dev, 0x80, 6,
               (USHORT)(0x0300 | index), (USHORT)dev->SerialLang,
               XHCI_BOT_ID_BYTES, hcdBotBudgetLeft(hc, check), &bytes);
    /* A retired STALL only makes this identity unavailable. The normal
     * EP0 work will recover the halt if the slot survives. */
    if (outcome != HCD_CTL_DONE || bytes < 4 || s[1] != 3 || s[0] < 4 ||
        (s[0] & 1) || s[0] > bytes) {
        return 0;
    }
    id->Length = s[0] - 2;
    for (i = 0; i < id->Length; i++) {
        id->Serial[i] = s[i + 2];
    }
    id->Source = XHCI_BOT_ID_USB;
    return 1;
}

/* Context: powered work, no locks held; may wait. Pick the first
 * usable serial source and copy it before scratch gets reused. */
static ULONG hcdBotSerial(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          PHCD_BOT_BUDGET check, PXHCI_BOT_ID id)
{
    static const UCHAR inquiry[6] = {0x12, 0, 0, 0, 36, 0};
    HCD_BOT_SENSE sense;
    PUCHAR data;
    ULONG length;
    ULONG pages;
    ULONG spaces;
    ULONG zeroes;
    ULONG i;

    data = (PUCHAR)hc->ScratchVa;
    if (hcdBotProbe(hc, dev, inquiry, sizeof(inquiry), 36, check, NULL,
                    &length, &sense) != HCD_BOT_PROBE_DONE ||
        length < 5 || data[4] < 1) {
        return 0;
    }
    id->Rmb = (data[1] & 0x80) != 0;
    if (!hcdBotVpd(hc, dev, 0, check, &length)) {
        return 0;
    }
    data += 4;
    pages = 0;
    for (i = 0; i < length; i++) {
        if (data[i] == 0x80) {
            pages |= 1;
        } else if (data[i] == 0x83) {
            pages |= 2;
        }
    }
    if (pages & 1) {
        if (!hcdBotVpd(hc, dev, 0x80, check, &length)) {
            return 0;
        }
        spaces = zeroes = 0;
        for (i = 0; i < length; i++) {
            spaces += data[i] == ' ';
            zeroes += data[i] == 0;
        }
        if (spaces != length && zeroes != length) {
            id->Source = XHCI_BOT_ID_80H;
            id->Length = length;
        }
    }
    if (!id->Source && (pages & 2)) {
        if (!hcdBotVpd(hc, dev, 0x83, check, &length)) {
            return 0;
        }
        if (length) {
            id->Source = XHCI_BOT_ID_83H;
            id->Length = length;
        }
    }
    if (!id->Source) {
        return hcdBotUsbSerial(hc, dev, check, id);
    }
    for (i = 0; i < id->Length; i++) {
        id->Serial[i] = data[i];
    }
    return 1;
}

/* Context: powered work, no locks held; may wait. SBC READ CAPACITY
 * (10/16) and READ (10) sample the full logical block at LBA 0. */
static ULONG hcdBotSample(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          PHCD_BOT_BUDGET check, PXHCI_BOT_ID id)
{
    static const UCHAR cap10[10] = {XHCI_BOT_OP_READ_CAPACITY10};
    static const UCHAR cap16[16] = {XHCI_BOT_OP_SERVICE_IN16,
        XHCI_BOT_SA_READ_CAPACITY16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32};
    static const UCHAR read0[10] = {0x28, 0, 0, 0, 0, 0, 0, 0, 1, 0};
    HCD_BOT_SENSE sense;
    PUCHAR s;
    ULONG bytes;
    ULONG block;

    s = (PUCHAR)hc->ScratchVa;
    id->Cap.Kind = XHCI_BOT_CAP_NONE;
    id->Source = id->Length = id->Crc = 0;
    if (s == NULL || hc->ScratchHeld || hc->ScratchTainted ||
        !hcdBotReady(hc, dev, check, &id->Cap) ||
        !hcdBotSerial(hc, dev, check, id)) {
        return 0;
    }
    if (id->Cap.Kind == XHCI_BOT_CAP_NO_MEDIUM) {
        return 1;
    }
    if (hcdBotProbe(hc, dev, cap10, sizeof(cap10), 8, check, NULL,
                    &bytes, &sense) != HCD_BOT_PROBE_DONE ||
        !XhciBotParseCapacity(s, bytes, 0, &id->Cap)) {
        return 0;
    }
    if (id->Cap.LastLbaLo == 0xFFFFFFFFUL &&
        (hcdBotProbe(hc, dev, cap16, sizeof(cap16), 32, check, NULL,
                     &bytes, &sense) != HCD_BOT_PROBE_DONE ||
         !XhciBotParseCapacity(s, bytes, 1, &id->Cap))) {
        return 0;
    }
    block = id->Cap.BlockLength;
    if (!block || block > HCD_SCRATCH_CONTROL_BYTES ||
        hcdBotProbe(hc, dev, read0, sizeof(read0), block, check, NULL,
                    &bytes, &sense) != HCD_BOT_PROBE_DONE || bytes != block) {
        return 0;
    }
    id->Crc = XhciBotBlockCrc(s, block);
    return 1;
}

/* Context: powered work, no locks held; may wait. The original sample
 * belongs to this sleep and the wake probe cannot replace it. */
static ULONG hcdBotMediumCheck(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    HCD_BOT_BUDGET check;
    XHCI_BOT_ID now;
    const XHCI_BOT_ID *was;
    ULONG i;

    was = &dev->BotRecorded;
    hcdBotBudgetStart(hc, &check, HCD_BOT_CHECK_MS);
    if (!was->Source || !hcdBotSample(hc, dev, &check, &now) ||
        !XhciBotSameMedium(&was->Cap, &now.Cap) || was->Crc != now.Crc ||
        was->Rmb != now.Rmb || was->Source != now.Source ||
        was->Length != now.Length) {
        return 0;
    }
    for (i = 0; i < was->Length; i++) {
        if (was->Serial[i] != now.Serial[i]) {
            return 0;
        }
    }
    return 1;
}

/* Context: powered work, no locks held; may wait. A single deadline is
 * consumed across all eligible root devices. Ordinary and probe transfers
 * cannot share a queue between the latch and the wake decision. */
VOID XhciBotCaptureSleep(PXHCI_CORE hc)
{
    HCD_BOT_BUDGET check;
    PHCD_USB_DEVICE dev;
    PHCD_PORT port;
    XHCI_BOT_ID id = {{0, 0, 0, 0}, 0, 0, 0, 0, {0}};
    RDCU_TOKEN token;
    ULONG i;
    ULONG dci;
    ULONG good;

    hc->BotSleepGen++;
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        dev = hc->Ports[i].Device;
        if (dev != NULL) {
            dev->BotCaptureWhy = XHCI_RKEEP_WHY_BOT_STATE;
        }
    }
    if (!hc->ResumeKeepOn || !(hc->ResumeKeepBot & hc->BotSleepMask)) {
        return;
    }
    hcdBotBudgetStart(hc, &check, HCD_BOT_CHECK_MS);
    for (i = 0; i < XHCI_MAX_ROOT_PORTS && !hcdBotBudgetSpent(hc, &check); i++) {
        port = &hc->Ports[i];
        dev = port->Device;
        if (dev == NULL || !dev->BotShape || !HcdEnumBotCaptureEligible(hc, port)) {
            continue;
        }
        token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
        if (dev->BotFenced || !hcdBotIdleLocked(hc, dev)) {
            RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
            continue;
        }
        dev->BotCaptureGen = hc->BotSleepGen;
        dev->BotCaptureConnect = port->ConnectGen;
        dev->BotRecorded.Source = 0;
        dev->BotProbeFault = 0;
        dev->BotCapturePaused = 1;
        dev->BotFenced = dev->BotCapturing = dev->BotLatch = 1;
        HcdIoPipePauseLocked(&dev->Ep0Pipe);
        for (dci = 2; dci < 32; dci++) {
            if (dev->Pipes[dci] != NULL) {
                HcdIoPipePauseLocked(dev->Pipes[dci]);
            }
        }
        RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
        good = hcdBotSample(hc, dev, &check, &id);
        token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
        dev->BotCapturing = 0;
        if (good && dev->BotLatch && hcdBotIdleLocked(hc, dev) &&
            port->Device == dev && port->ConnectGen == dev->BotCaptureConnect) {
            dev->BotRecorded = id;
        }
        RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
        if (dev->BotCaptureWhy == XHCI_RKEEP_WHY_BOT_STOPPED) {
            XhciLogNote(&hc->Hc, "bot.capture.stopped", dev->Location);
        }
    }
}

/* Context: work, controller lock held. Replay supplies its own pause. */
VOID XhciBotReplayPauseLocked(PHCD_USB_DEVICE dev)
{
    ULONG dci;
    PHCD_PIPE pipe;

    if (!dev->BotCapturePaused) {
        return;
    }
    dev->BotCapturePaused = 0;
    for (dci = 1; dci < 32; dci++) {
        pipe = dci == 1 ? &dev->Ep0Pipe : dev->Pipes[dci];
        if (pipe != NULL) {
            HcdIoPipeUnpauseLocked(pipe);
        }
    }
}

/* Context: work under the power gate, no locks held. Release only
 * the pause owned by the sleep capture. */
VOID XhciBotFinishSleep(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_TOKEN token;
    ULONG dci;
    PHCD_PIPE pipe;

    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    if (!dev->BotFenced || dev->BotProbeFault) {
        RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
        return;
    }
    dev->BotFenced = 0;
    dev->BotLatch = 0;
    dev->BotRecorded.Source = 0;
    XhciBotReplayPauseLocked(dev);
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    for (dci = 1; dci < 32; dci++) {
        pipe = dci == 1 ? &dev->Ep0Pipe : dev->Pipes[dci];
        if (pipe != NULL) {
            HcdIoPipeRelease(hc, pipe);
        }
    }
}

/*
 * The atomic reopening: in a serial hold that found no twin
 * of the serial (RdcuSvcSerialHold) and, inside it, of the controller lock -
 * the latch intact, no request of the class driver taken on any pipe or
 * queued for the thread, no cycle recorded for the port, the bus's own
 * transfer retired - every pipe's pause lifted and the machine set SYNC;
 * the pipes kicked after both holds. Returns 0, the pipes still paused, for
 * the caller's drop. Work sequence only. Context: work (the qemu delay
 * sleeps); no lock held by the caller, the serial hold then the controller
 * lock taken in that order and let go in the reverse.
 */
ULONG XhciBotReopen(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_TOKEN token;
    ULONG unique;
    ULONG ok;
    ULONG dci;

#if defined(XHCI_FLAVOUR_QEMU)
    if (hc->QemuBotDelayMs != 0) {
        XhciLogNote(&hc->Hc, "qemu.bot.delay", hc->QemuBotDelayMs);
        if (RdcuSvcSleep((RDCU_HOST *)hc->Host, hc->QemuBotDelayMs) !=
            RDCU_WAIT_ELAPSED) {
            return 0;
        }
    }
#endif
    unique = RdcuSvcSerialHold((RDCU_HOST *)hc->Host, RdcuXhciDevHandle(dev));
    ok = 0;
    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    if (unique && dev->BotLatch && !dev->BotProbeFault && !dev->BotXferArmed &&
        HcdIoDeviceIdleLocked(dev) &&
        XhciCfgQueueIdleLocked(dev) &&
        RdcuSvcDevRequestsIdle((RDCU_HOST *)hc->Host, RdcuXhciDevHandle(dev)) &&
        !xhciBotPortCycleLocked(hc, dev)) {
        for (dci = 2; dci < 32; dci++) {
            if (dev->Pipes[dci] != NULL) {
                HcdIoPipeUnpauseLocked(dev->Pipes[dci]);
            }
        }
        HcdIoPipeUnpauseLocked(&dev->Ep0Pipe);
        XhciBotPortReset(&dev->Bot);
        ok = 1;
    }
    dev->BotLatch = 0;
    dev->BotKeeping = 0;
    if (ok) {
        dev->BotFenced = 0;
    }
    dev->BotRecorded.Source = 0;
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    RdcuSvcSerialUnhold((RDCU_HOST *)hc->Host);
    XhciLogNote(&hc->Hc, "bot.reopen", (dev->Location << 8) | ok);
    if (!ok) {
        return 0;
    }
    for (dci = 2; dci < 32; dci++) {
        if (dev->Pipes[dci] != NULL) {
            HcdIoPipeRelease(hc, dev->Pipes[dci]);
        }
    }
    HcdIoPipeRelease(hc, &dev->Ep0Pipe);
    return 1;
}

/* The restore's Bulk-Only end: the replay held paused, then the medium
 * check; returns 1 for the same medium. Context: work (work sequence only);
 * no lock held by the caller, none taken here (the replay and the check
 * take what they need). */
ULONG XhciBotRestore(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    ULONG same;

    if (!HcdCfgResumeReplay(hc, dev, HCD_REPLAY_HOLD)) {
        return 0;
    }
    same = hcdBotMediumCheck(hc, dev);
    dev->BotRecorded.Source = 0;
    XhciLogNote(&hc->Hc, "bot.medium", (dev->Location << 8) | same);
    return same;
}
