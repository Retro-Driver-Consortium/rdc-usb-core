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

/* Where the check's three phases sit in the controller scratch's control
 * area, which no control transfer uses while the thread runs the check. */
#define HCD_BOT_AT_CBW          0UL
#define HCD_BOT_AT_DATA         512UL
#define HCD_BOT_AT_CSW          1024UL

/* The bus's own CBW tags: a range of its own, though the device only echoes
 * them back and the class driver never sees one. */
#define HCD_BOT_TAG_BASE        0x42550000UL



/* A bound in milliseconds, read two ways so that neither a stalled clock
 * nor the time spent outside the polls lets it run long: the sleeps the
 * check itself counted, and the controller's tolerance clock (100 ms a
 * tick); the larger is the time spent. */
typedef struct _HCD_BOT_BUDGET {
    ULONG Start;                /* HcdTolNow at its start */
    ULONG Slept;                /* milliseconds of sleep counted */
    ULONG Limit;
} HCD_BOT_BUDGET, *PHCD_BOT_BUDGET;

/* A budget begun at the controller's tolerance clock. Context: work; takes no
 * lock and needs none held (a read of the clock). */
static VOID hcdBotBudgetStart(PXHCI_CORE hc, PHCD_BOT_BUDGET b,
                              ULONG limit)
{
    b->Start = HcdTolNow(hc->Host);
    b->Slept = 0;
    b->Limit = limit;
}

/* Whether the budget is spent, by either clock. Context: work; takes no lock
 * and needs none held. */
static ULONG hcdBotBudgetSpent(PXHCI_CORE hc, const HCD_BOT_BUDGET *b)
{
    ULONG ticks;
    ULONG clock;

    ticks = HcdTolNow(hc->Host) - b->Start;
    clock = ticks < (b->Limit / 100UL) + 1UL ? ticks * 100UL : b->Limit;
    return (clock > b->Slept ? clock : b->Slept) >= b->Limit ? 1UL : 0UL;
}

/* Context: work; no lock held; may sleep. A cancelled minimum is not
   counted as elapsed. Counted sleeps saturate even with a stalled clock. */
static ULONG hcdBotSleep(PXHCI_CORE hc, ULONG ms, PHCD_BOT_BUDGET a,
                         PHCD_BOT_BUDGET b, PHCD_BOT_BUDGET c)
{
    PHCD_BOT_BUDGET budgets[3];
    ULONG i;
    if (RdcuSvcSleep((RDCU_HOST *)hc->Host, ms) != RDCU_WAIT_ELAPSED) {
        return 0;
    }
    budgets[0] = a; budgets[1] = b; budgets[2] = c;
    for (i = 0; i < 3; i++) {
        if (budgets[i] != NULL) {
            if (ms >= budgets[i]->Limit - budgets[i]->Slept) {
                budgets[i]->Slept = budgets[i]->Limit;
            } else {
                budgets[i]->Slept += ms;
            }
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

/* Context: deferred/work; no lock held; takes controller lock, never waits. */
ULONG XhciBotLatch(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_TOKEN token;
    ULONG ok;

    token = RdcuSvcCtlLock((RDCU_HOST *)hc->Host);
    ok = dev->BotShape && XhciBotKeepable(&dev->Bot) &&
         HcdIoDeviceIdleLocked(dev) &&
         XhciCfgQueueIdleLocked(dev) &&
         RdcuSvcDevRequestsIdle((RDCU_HOST *)hc->Host, RdcuXhciDevHandle(dev)) &&
         !xhciBotPortCycleLocked(hc, dev);
    if (ok) {
        dev->BotLatch = 1;
        dev->BotKeeping = 1;
        dev->BotRecorded = dev->Bot.Cap;
    }
    RdcuSvcCtlUnlock((RDCU_HOST *)hc->Host, token);
    XHCI_DBG_VALUE("hcd: bot keep, latch/state/why",
                   (ok << 24) | (dev->Bot.State << 16) | dev->Bot.LastUnknown);
    XHCI_DBG_VALUE("hcd: bot keep, recorded kind/last LBA",
                   (dev->BotRecorded.Kind << 28) |
                       (dev->BotRecorded.LastLbaLo & 0x0FFFFFFFUL));
    return ok;
}

/*
 * One transfer of the bus's own, on the paused Bulk-In or Bulk-Out pipe:
 * `length` bytes at `at` in the scratch, published under the controller
 * lock as the hub's status read is (hcd_hub.c), its completion routed to
 * BotXfer's flags (XhciBotXferRetired) and awaited, polled, within
 * HCD_BOT_XFER_MS. A timeout leaves the TD possibly still able to write
 * the scratch: as an EP0 timeout does, the scratch is tainted and the
 * controller's reset requested, which takes every slot. Returns 1 on
 * success, *moved the bytes moved. Work sequence only, powered. IRQL:
 * PASSIVE_LEVEL (it sleeps between polls); no lock held by the caller, the
 * controller lock taken and let go around each read or write of the
 * device's flags and never across a sleep.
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
    if (at > HCD_SCRATCH_CONTROL_BYTES || length > HCD_SCRATCH_CONTROL_BYTES - at ||
        hc->ScratchPa > 0xFFFFFFFFUL - at) {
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
        !HCD_DEV_FROZEN(dev)) {
        dev->BotXferDone = 0;
        answer = XhciXferSubmitNormal(pipe->Queue, pipe->Ring, &nreq, in,
                                      &dev->BotXfer, dev, trbs,
                                      XHCI_XFER_MAX_CONTROL_TRBS);
        if (answer == XHCI_XFER_OK) {
            dev->BotXferArmed = 1;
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
        hc->ScratchTainted = 1;
        HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_BOT_XFER, dev->SlotId, 0, 0);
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
    return usbd == XHCI_USBD_STATUS_SUCCESS;
}

/*
 * One command of the medium check: its CBW, its data IN (at most
 * XHCI_BOT_STASH_BYTES) and its CSW, each validated by the machine's
 * parsers; any STALL or failure fails the command. Returns 1 with the CSW's
 * status and the data's usable length (section 5.3.3). Work sequence only. IRQL:
 * PASSIVE_LEVEL; no lock held by the caller, none taken here (hcdBotXfer
 * takes the controller lock briefly).
 */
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

    s = (PUCHAR)hc->ScratchVa;
    pin = dev->Pipes[dev->BotDciIn];
    pout = dev->Pipes[dev->BotDciOut];
    if (s == NULL || pin == NULL || pout == NULL ||
        dataLength > XHCI_BOT_STASH_BYTES) {
        return 0;
    }
    hcdBotBudgetStart(hc, &cmd, HCD_BOT_XFER_MS);
    tag = HCD_BOT_TAG_BASE | (++hc->BotTag & 0xFFFFUL);
    XhciBotBuildCbw(s + HCD_BOT_AT_CBW, tag, dataLength, dataLength != 0,
                    cdb, cdbLength);
    if (!hcdBotXfer(hc, dev, pout, HCD_BOT_AT_CBW, XHCI_BOT_CBW_BYTES, 0,
                    &cmd, check, extra, &moved) ||
        moved != XHCI_BOT_CBW_BYTES) {
        return 0;
    }
    data = 0;
    if (dataLength != 0) {
        if (!hcdBotXfer(hc, dev, pin, HCD_BOT_AT_DATA, dataLength, 1,
                        &cmd, check, extra, &data)) {
            return 0;
        }
    }
    if (!hcdBotXfer(hc, dev, pin, HCD_BOT_AT_CSW, XHCI_BOT_CSW_BYTES, 1,
                    &cmd, check, extra, &moved) ||
        !XhciBotParseCsw(s + HCD_BOT_AT_CSW, moved, tag, dataLength, status,
                         &residue) ||
        *status == 2) {
        return 0;
    }
    *usable = XhciBotUsable(data, dataLength, residue);
    return 1;
}

/*
 * The bounded medium check, the class driver fenced by the latch: TEST UNIT READY,
 * REQUEST SENSE on its CHECK CONDITION (only the reset's attention read
 * past, up to four times; becoming ready retried every 500 ms within 10 s;
 * medium not present the no-medium answer; anything else fails), then READ
 * CAPACITY (10), and (16) when (10) reports the largest LBA; the answer
 * compared with the class driver's own last one, recorded at the decision.
 * Returns 1 for the same medium. Work sequence only, powered. Context: work
 * (it sleeps); no lock held by the caller, none taken here (the commands
 * take the controller lock briefly).
 */
static ULONG hcdBotMediumCheck(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    UCHAR cdb[16];
    XHCI_BOT_CAP now;
    HCD_BOT_BUDGET check;
    HCD_BOT_BUDGET ready;
    PUCHAR s;
    ULONG attentions;
    ULONG becoming;
    ULONG status;
    ULONG usable;
    ULONG key;
    ULONG asc;
    ULONG ascq;
    ULONG verdict;
    ULONG i;

    s = (PUCHAR)hc->ScratchVa;
    if (s == NULL || hc->ScratchHeld != 0 || hc->ScratchTainted ||
        dev->BotRecorded.Kind == XHCI_BOT_CAP_NONE) {
        XHCI_DBG_VALUE("hcd: bot check, not begun, kind",
                       dev->BotRecorded.Kind);
        return 0;
    }
    now.Kind = XHCI_BOT_CAP_NONE;
    attentions = 0;
    becoming = 0;
    hcdBotBudgetStart(hc, &check, HCD_BOT_CHECK_MS);
    for (;;) {
        if (hcdBotBudgetSpent(hc, &check) ||
            (becoming && hcdBotBudgetSpent(hc, &ready))) {
            return 0;
        }
        for (i = 0; i < sizeof(cdb); i++) {
            cdb[i] = 0;
        }
        cdb[0] = (UCHAR)XHCI_BOT_OP_TEST_UNIT_READY;
        if (!hcdBotCommand(hc, dev, cdb, 6, 0, &check,
                           becoming ? &ready : NULL, &status, &usable)) {
            return 0;
        }
        if (becoming && hcdBotBudgetSpent(hc, &ready)) {
            /* Ready, or not, only past the retries' bound: not kept. */
            return 0;
        }
        if (status == 0) {
            break;
        }
        cdb[0] = (UCHAR)XHCI_BOT_OP_REQUEST_SENSE;
        cdb[4] = 18;
        if (!hcdBotCommand(hc, dev, cdb, 6, 18, &check,
                           becoming ? &ready : NULL, &status, &usable) ||
            status != 0 ||
            !XhciBotParseSense(s + HCD_BOT_AT_DATA, usable, &key, &asc,
                               &ascq)) {
            return 0;
        }
        verdict = XhciBotTurSense(key, asc, ascq);
        XHCI_DBG_VALUE("hcd: bot check, sense key/asc/ascq",
                       (key << 16) | (asc << 8) | ascq);
        if (verdict == XHCI_BOT_TUR_NO_MEDIUM) {
            now.Kind = XHCI_BOT_CAP_NO_MEDIUM;
            return XhciBotSameMedium(&dev->BotRecorded, &now);
        }
        if (verdict == XHCI_BOT_TUR_RETRY && attentions < HCD_BOT_ATTENTIONS) {
            attentions++;
            continue;
        }
        if (verdict == XHCI_BOT_TUR_BECOMING) {
            if (!becoming) {
                becoming = 1;
                hcdBotBudgetStart(hc, &ready, HCD_BOT_READY_MS);
            }
            if (!hcdBotBudgetSpent(hc, &ready)) {
                if (!hcdBotSleep(hc, HCD_BOT_READY_STEP_MS, &check, &ready, NULL)) {
                    return 0;
                }
                continue;
            }
        }
        return 0;
    }
    for (i = 0; i < sizeof(cdb); i++) {
        cdb[i] = 0;
    }
    cdb[0] = (UCHAR)XHCI_BOT_OP_READ_CAPACITY10;
    if (!hcdBotCommand(hc, dev, cdb, 10, 8, &check, NULL, &status,
                       &usable) ||
        status != 0 ||
        !XhciBotParseCapacity(s + HCD_BOT_AT_DATA, usable, 0, &now)) {
        return 0;
    }
    if (now.LastLbaLo == 0xFFFFFFFFUL) {
        for (i = 0; i < sizeof(cdb); i++) {
            cdb[i] = 0;
        }
        cdb[0] = (UCHAR)XHCI_BOT_OP_SERVICE_IN16;
        cdb[1] = (UCHAR)XHCI_BOT_SA_READ_CAPACITY16;
        cdb[13] = 32;
        if (!hcdBotCommand(hc, dev, cdb, 16, 32, &check, NULL, &status,
                           &usable) ||
            status != 0 ||
            !XhciBotParseCapacity(s + HCD_BOT_AT_DATA, usable, 1, &now)) {
            return 0;
        }
    }
    XHCI_DBG_VALUE("hcd: bot check, capacity low/block",
                   now.LastLbaLo);
    return XhciBotSameMedium(&dev->BotRecorded, &now);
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
    if (unique && dev->BotLatch && !dev->BotXferArmed &&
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
    XhciLogNote(&hc->Hc, "bot.medium", (dev->Location << 8) | same);
    return same;
}
