/*
 * The xHCI configuration work queue (record 0080).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_cfgqueue.h"
#include "xhci_adapt.h"
#include "xhci_cfgctl.h"
#include "xhci_suspctl.h"
#include "xhci_bot.h"
#include "xhci_hw.h"
#include "xhci_pipe.h"
#include "rdcu_streams.h"

#define CFG_IDLE 0UL
#define CFG_ACTIVE 1UL
#define CFG_READY 2UL
#define CFG_DEFERRED 3UL
#define CFG_LIST 3UL
#define CFG_CANCELLED 4UL
#define CFG_CLAIMABLE 8UL
#define CFG_RETURNING 16UL

/* Context: request, deferred or work; controller lock held. */
static void cfgDescribe(PXHCI_CORE hc, RDCU_XHCI_CFG_LINK *link,
                        RDCU_XHCI_CFG_OP *op)
{
    RdcuSvcXhciCfgDescribe((RDCU_HOST *)hc->Host, link, op);
}

/* Context: request, deferred or work; controller lock held. */
static void cfgInsert(PXHCI_CORE hc, RDCU_XHCI_CFG_LINK *link,
                      ULONG index, RDCU_BOOL first)
{
    link->State = (index == 0 ? CFG_READY : CFG_DEFERRED) |
                  (link->State & CFG_CANCELLED);
    link->Next = first ? hc->CfgHead[index] : RDCU_NULL;
    if (hc->CfgTail[index] == RDCU_NULL || first) {
        hc->CfgHead[index] = link;
    } else {
        hc->CfgTail[index]->Next = link;
    }
    if (link->Next == RDCU_NULL) {
        hc->CfgTail[index] = link;
    }
}

/* Context: request, deferred or work; controller lock held. */
static void cfgDetach(PXHCI_CORE hc, RDCU_XHCI_CFG_LINK *link,
                      RDCU_XHCI_CFG_LINK *prev, ULONG index)
{
    if (prev != RDCU_NULL) {
        prev->Next = link->Next;
    } else {
        hc->CfgHead[index] = link->Next;
    }
    if (link->Next == RDCU_NULL) {
        hc->CfgTail[index] = prev;
    }
    link->Next = RDCU_NULL;
    link->State = CFG_ACTIVE | (link->State & CFG_CANCELLED);
}

/* Context: request, deferred or work; takes no lock. */
static PXHCI_CORE cfgCore(RDCU_DEV *dev)
{
    return RdcuXhciCore(RDCU_DEV_CTL(dev));
}

/* Context: request, deferred or work; controller lock held. */
RDCU_STATUS RdcuXhciCfgSubmitLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link)
{
    PXHCI_CORE hc;
    PHCD_USB_DEVICE dev;
    RDCU_XHCI_CFG_OP op;

    hc = RdcuXhciCore(ctl);
    if (hc == NULL || link == RDCU_NULL || link->State != CFG_IDLE) {
        return RDCU_E_PARAM;
    }
    cfgDescribe(hc, link, &op);
    if (op.Device == RDCU_NULL || RDCU_DEV_CTL(op.Device) != ctl || op.Kind < RDCU_XHCI_CFG_SELECT_CONFIG ||
        op.Kind > RDCU_XHCI_CFG_STREAMS_CLOSE) {
        return RDCU_E_PARAM;
    }
    dev = RdcuXhciDev(op.Device);
    if (hc->Hc.Tol.Unreadable && op.HasRequestData) {
        return RDCU_E_KEPT;
    }
    if (dev->Gone) {
        return RDCU_E_GONE;
    }
    if (hc->ShutLatched) {
        return RDCU_E_REFUSED;
    }
    dev->BotLatch = 0;
    if (dev->BotFenced || dev->ResumePortFence) {
        return RDCU_E_REFUSED;
    }
    cfgInsert(hc, link, 0, RDCU_FALSE);
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    return RDCU_OK;
}

/* Context: request, deferred or work; controller lock held by the host
 * holding the token. */
void RdcuXhciCfgCancelLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link)
{
    RDCU_XHCI_CFG_OP op;

    if (link->State != CFG_IDLE && link->State != CFG_RETURNING) {
        cfgDescribe(RdcuXhciCore(ctl), link, &op);
        if (RDCU_DEV_CTL(op.Device) == ctl) {
            link->State |= CFG_CANCELLED;
        }
    }
}

/* Context: request, deferred or work; controller lock held. */
void RdcuXhciCfgClaimableLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link)
{
    RDCU_XHCI_CFG_OP op;

    if ((link->State & CFG_LIST) == CFG_DEFERRED) {
        cfgDescribe(RdcuXhciCore(ctl), link, &op);
        if (RDCU_DEV_CTL(op.Device) == ctl) {
            link->State |= CFG_CLAIMABLE;
        }
    }
}

/* Context: request, deferred or work; controller lock held. The host
 * arbiter has already won its wrapper. */
RDCU_BOOL RdcuXhciCfgWithdraw(RDCU_DEV *dev, RDCU_XHCI_CFG_LINK *link)
{
    RDCU_XHCI_CFG_LINK *prev;
    RDCU_XHCI_CFG_LINK *at;
    RDCU_XHCI_CFG_OP op;
    PXHCI_CORE hc;
    unsigned list;
    ULONG slot;

    list = (unsigned)(link->State & CFG_LIST);
    if (list < CFG_READY) {
        return RDCU_FALSE;
    }
    hc = cfgCore(dev);
    cfgDescribe(hc, link, &op);
    if (op.Device != dev) {
        return RDCU_FALSE;
    }
    slot = list == CFG_READY ? 0 : RdcuXhciDev(dev)->SlotId;
    prev = RDCU_NULL;
    for (at = hc->CfgHead[slot]; at != RDCU_NULL; at = at->Next) {
        if (at == link) {
            cfgDetach(hc, link, prev, slot);
            link->State = CFG_IDLE;
            return RDCU_TRUE;
        }
        prev = at;
    }
    return RDCU_FALSE;
}

/* Context: request or work; controller lock held. */
static RDCU_BOOL cfgClaim(PXHCI_CORE hc, RDCU_XHCI_CFG_LINK *link,
                          RDCU_XHCI_CFG_OP *op)
{
    return (link->State & CFG_CLAIMABLE) != 0 ||
           RdcuSvcXhciCfgPrepare((RDCU_HOST *)hc->Host, op, RDCU_XHCI_CFG_CLAIM,
                                RDCU_NULL, RDCU_NULL) == RDCU_OK;
}

/* Context: request or work; controller lock held through the caller's
 * withdrawal. The caller already closed the binding's admission. */
RDCU_XHCI_CFG_LINK *RdcuXhciCfgClaimBindingLocked(RDCU_DEV *dev, void *binding)
{
    PXHCI_CORE hc;
    RDCU_XHCI_CFG_LINK *link;
    RDCU_XHCI_CFG_OP op;

    hc = cfgCore(dev);
    for (link = hc->CfgHead[RdcuXhciDev(dev)->SlotId];
         link != RDCU_NULL; link = link->Next) {
        cfgDescribe(hc, link, &op);
        if (op.Device == dev && op.Binding == binding && cfgClaim(hc, link, &op)) {
            link->State |= CFG_CLAIMABLE;
            return link;
        }
    }
    return RDCU_NULL;
}

/* Context: work; controller lock held. Restored work precedes ready
 * work, with both orders intact. */
void RdcuXhciCfgLinkReadyLocked(RDCU_DEV *dev)
{
    PXHCI_CORE hc;
    RDCU_XHCI_CFG_LINK *link;
    RDCU_XHCI_CFG_LINK *next;
    RDCU_XHCI_CFG_LINK *prev;
    RDCU_XHCI_CFG_LINK *head;
    RDCU_XHCI_CFG_LINK *tail;
    RDCU_XHCI_CFG_OP op;
    ULONG slot;

    hc = cfgCore(dev);
    slot = RdcuXhciDev(dev)->SlotId;
    head = tail = prev = RDCU_NULL;
    for (link = hc->CfgHead[slot]; link != RDCU_NULL; link = next) {
        next = link->Next;
        cfgDescribe(hc, link, &op);
        if (op.Device != dev || !cfgClaim(hc, link, &op)) {
            prev = link;
            continue;
        }
        cfgDetach(hc, link, prev, slot);
        link->State = CFG_READY | (link->State & CFG_CANCELLED);
        if (tail == RDCU_NULL) {
            head = link;
        } else {
            tail->Next = link;
        }
        tail = link;
    }
    if (head != RDCU_NULL) {
        tail->Next = hc->CfgHead[0];
        hc->CfgHead[0] = head;
        if (hc->CfgTail[0] == RDCU_NULL) {
            hc->CfgTail[0] = tail;
        }
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
}

/* Context: request, deferred or work; controller lock held. */
RDCU_U32 RdcuXhciCfgPendingLocked(RDCU_DEV *dev)
{
    PXHCI_CORE hc;
    RDCU_XHCI_CFG_LINK *link;
    RDCU_XHCI_CFG_OP op;
    RDCU_U32 list;
    ULONG slot;
    RDCU_U32 count;

    hc = cfgCore(dev);
    count = 0;
    for (list = 0; list < 2; list++) {
        slot = list == 0 ? 0 : RdcuXhciDev(dev)->SlotId;
        for (link = hc->CfgHead[slot]; link != RDCU_NULL; link = link->Next) {
            cfgDescribe(hc, link, &op);
            if (op.Device == dev) {
                count++;
            }
        }
    }
    return count;
}

/* Context: work, controller lock held. */
RDCU_BOOL XhciCfgQueueIdleLocked(PHCD_USB_DEVICE dev)
{
    RDCU_DEV *handle;

    handle = RdcuXhciDevHandle(dev);
    return handle == RDCU_NULL || RdcuXhciCfgPendingLocked(handle) == 0;
}

/* Context: deferred or work; controller lock held, device referenced.
 * Treat an identity as an address to compare until a live record matches. */
static PHCD_PIPE cfgResolve(PHCD_USB_DEVICE dev, const RDCU_XHCI_CFG_OP *op,
                            RDCU_BOOL streams)
{
    PHCD_PIPE pipe;
    ULONG dci;
    ULONG id;

    if (op->PipeIsRecord) {
        return streams ? hcdCfgEndpointPipe(dev, op->Pipe) :
                         HcdCfgPipe(dev, op->Pipe);
    }
    if (op->Pipe == RDCU_NULL) {
        return NULL;
    }
    for (dci = 2; dci < 32; dci++) {
        pipe = dev->Pipes[dci];
        if (pipe == NULL) {
            continue;
        }
        if (RdcuXhciPipeHandle(pipe) == op->Pipe) {
            return pipe;
        }
        if (streams || pipe->Streams == NULL || !pipe->Streams->Live) {
            continue;
        }
        for (id = 1; id <= pipe->Streams->Count; id++) {
            if (RdcuXhciPipeHandle(pipe->Streams->Pipe[id]) == op->Pipe) {
                return pipe->Streams->Pipe[id];
            }
        }
    }
    return NULL;
}

/* Context: deferred or work, controller lock held. Only ready work
 * contends with the retry; a stream names the endpoint it would reset. */
ULONG XhciCfgQueueRetryContended(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                PHCD_PIPE pipe)
{
    RDCU_XHCI_CFG_LINK *link;
    RDCU_XHCI_CFG_OP op;
    RDCU_DEV *handle;
    PHCD_PIPE target;

    if (pipe->CancelPending || pipe->Paused || pipe->Closed || dev->AbortAll) {
        return 1;
    }
    handle = RdcuXhciDevHandle(dev);
    for (link = hc->CfgHead[0]; link != RDCU_NULL; link = link->Next) {
        cfgDescribe(hc, link, &op);
        if (op.Device != handle) {
            continue;
        }
        if (op.Kind == RDCU_XHCI_CFG_RESET_PORT) {
            return 1;
        }
        if (op.Kind == RDCU_XHCI_CFG_ABORT ||
            op.Kind == RDCU_XHCI_CFG_RESET_BOTH ||
            op.Kind == RDCU_XHCI_CFG_RESET_HOST) {
            target = cfgResolve(dev, &op, RDCU_FALSE);
            if (target != NULL && hcdCfgEndpointOf(target) == pipe) {
                return 1;
            }
        }
    }
    return 0;
}

/* Context: work inside the device gate, no lock. */
RDCU_STATUS RdcuXhciCfgCopyComposite(RDCU_DEV *dev, RDCU_XHCI_CFG_PREP *prep,
                                      const RDCU_U8 *bytes, RDCU_U32 length)
{
    PXHCI_CORE hc;
    RDCU_U32 i;

    hc = cfgCore(dev);
    if (prep->Composite != RDCU_NULL || length > sizeof(hc->CfgComposite) ||
        (length != 0 && bytes == RDCU_NULL)) {
        return RDCU_E_PARAM;
    }
    if (length != 0) {
        for (i = 0; i < length; i++) {
            hc->CfgComposite[i] = bytes[i];
        }
        prep->Composite = hc->CfgComposite;
        prep->CompositeLength = length;
    }
    return RDCU_OK;
}

/* Context: work inside the device gate, no lock. Get the exact USB
 * transaction answer while the device layer's call is still current. */
static void cfgDeviceStatus(RDCU_DEV *dev, RDCU_XHCI_CFG_RESULT *r,
                            RDCU_STATUS status)
{
    r->Status = status;
    r->ExactStatus = RdcuXhciDevUsbd(dev);
    if (status != RDCU_OK && r->ExactStatus == XHCI_USBD_STATUS_SUCCESS) {
        r->ExactStatus = (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR;
    }
}

/* Context: work inside the device gate, no lock. A failed open closes
 * only endpoints this transaction opened. */
static void cfgOpenOffsets(const RDCU_XHCI_CFG_OP *op,
                           const RDCU_XHCI_CFG_PREP *prep,
                           RDCU_XHCI_CFG_RESULT *r)
{
    RDCU_DEV_INFO info;
    XHCI_PIPE_IFACE iface;
    const RDCU_U32 *offsets;
    RDCU_U32 count;
    RDCU_STATUS status;
    RDCU_U32 i;

    if (RdcuDevInfo(op->Device, &info) != RDCU_OK ||
        prep->OffsetCount > XHCI_PIPE_MAX_ENDPOINTS) {
        r->Status = RDCU_E_FAILED;
        r->ExactStatus = (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR;
        return;
    }
    offsets = prep->Offsets;
    count = prep->OffsetCount;
    if (op->Kind == RDCU_XHCI_CFG_SELECT_IFACE) {
        if (XhciPipeFindInterface(info.Config, info.ConfigLength, prep->Interface,
                                  prep->Alternate, &iface) != XHCI_PIPE_OK) {
            r->Status = RDCU_E_FAILED;
            r->ExactStatus = (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR;
            return;
        }
        offsets = iface.EndpointOffset;
        count = iface.EndpointCount;
    }
    r->Selected = RDCU_TRUE;
    for (i = 0; i < count; i++) {
        if (offsets[i] >= info.ConfigLength) {
            r->Status = RDCU_E_PARAM;
            r->ExactStatus = (RDCU_U32)HCD_USBD_INVALID_PARAMETER;
            break;
        }
        status = RdcuPipeOpen(op->Device, info.Config + offsets[i],
                              &r->Handles[i]);
        if (status != RDCU_OK) {
            cfgDeviceStatus(op->Device, r, status);
            break;
        }
        r->OpenedOffsets[i] = offsets[i];
        r->OpenedDci[i] = (RDCU_U8)RdcuXhciPipe(r->Handles[i])->Dci;
        r->Count++;
    }
    if (r->Status != RDCU_OK) {
        for (i = 0; i < r->Count; i++) {
            (void)RdcuPipeClose(r->Handles[i]);
        }
        r->Count = 0;
    }
}

/* Context: work inside the device gate, no lock. Reopen the old handles
 * only where the select's rollback left them available. */
static void cfgRestore(const RDCU_XHCI_CFG_OP *op,
                       const RDCU_XHCI_CFG_PREP *prep,
                       RDCU_XHCI_CFG_RESULT *r)
{
    RDCU_DEV_INFO info;
    RDCU_PIPE *ignored;
    RDCU_U32 dci;

    if (prep->RestoreMask == 0 || RdcuDevInfo(op->Device, &info) != RDCU_OK) {
        return;
    }
    for (dci = 2; dci < 32; dci++) {
        if ((prep->RestoreMask & (1UL << dci)) != 0 &&
            prep->RestoreOffsets[dci] < info.ConfigLength &&
            RdcuPipeOpen(op->Device, info.Config + prep->RestoreOffsets[dci],
                         &ignored) == RDCU_OK) {
            r->Restored |= 1UL << dci;
        }
    }
}

/* Context: work inside the device gate, no lock. */
static void cfgSelect(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                      const RDCU_XHCI_CFG_OP *op, RDCU_XHCI_CFG_PREP *prep,
                      RDCU_XHCI_CFG_RESULT *r, ULONG *held)
{
    RDCU_STATUS status;
    LONG exact;

    if (prep->DirectSelect != NULL) {
        prep->DirectSelect->RecBytes = prep->Composite;
        prep->DirectSelect->RecLength = prep->CompositeLength;
        if (op->Kind == RDCU_XHCI_CFG_SELECT_IFACE) {
            exact = hcdCfgSelectInterface(hc, dev, prep->DirectSelect);
        } else if (op->Function) {
            exact = hcdCfgSelectFunction(hc, dev, prep->DirectSelect, held);
        } else {
            exact = hcdCfgSelectOnce(hc, dev, prep->DirectSelect);
        }
        r->Outcome = prep->DirectSelect->Outcome;
        r->ExactStatus = (RDCU_U32)exact;
        r->Status = r->ExactStatus == XHCI_USBD_STATUS_SUCCESS ?
                    RDCU_OK : RDCU_E_IO;
        return;
    }
    if (op->Kind == RDCU_XHCI_CFG_SELECT_CONFIG) {
        status = RdcuDevSelectConfig(op->Device, prep->Config,
                                     prep->ConfigLength, prep->Pairs,
                                     prep->PairCount);
    } else {
        status = XhciAdaptDevSelectAltSource(op->Device, prep->Interface,
                                            prep->Alternate, op, prep);
    }
    cfgDeviceStatus(op->Device, r, status);
    if (status == RDCU_OK) {
        if (op->Kind != RDCU_XHCI_CFG_SELECT_CONFIG || prep->Config != NULL) {
            cfgOpenOffsets(op, prep, r);
        }
    } else if (op->Kind == RDCU_XHCI_CFG_SELECT_IFACE) {
        cfgRestore(op, prep, r);
    }
}

/* Context: work inside the device gate, no lock. */
static void cfgStreams(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                       const RDCU_XHCI_CFG_OP *op, const RDCU_XHCI_CFG_PREP *prep,
                       RDCU_XHCI_CFG_RESULT *r)
{
    RDCU_STREAMS_REQUEST request;
    ULONG i;

    if (op->Kind == RDCU_XHCI_CFG_STREAMS_OPEN &&
        (op->Streams == 0 || op->Streams > RDCU_STREAMS_MAX)) {
        r->StreamsReason = RDCU_STREAMS_INVALID_REQUEST;
    } else if (pipe == NULL ||
               (op->Kind == RDCU_XHCI_CFG_STREAMS_OPEN && pipe->Closed)) {
        r->StreamsReason = RDCU_STREAMS_INVALID_PIPE;
    } else if (op->Kind == RDCU_XHCI_CFG_STREAMS_CLOSE) {
        r->StreamsReason = pipe->Streams == NULL ? RDCU_STREAMS_NOT_OPEN :
                           hcdCfgStreamsClose(hc, dev, pipe);
    } else {
        request.StreamsRequested = op->Streams;
        request.StreamsGranted = 0;
        request.Flags = prep->StreamFlags;
        r->StreamsReason = hcdCfgStreamsOpen(hc, dev, pipe, op->Speed,
                                            &request, op->Exact);
        if (r->StreamsReason == RDCU_STREAMS_SUCCESS) {
            for (i = 1; i <= request.StreamsGranted; i++) {
                r->Handles[i] =
                    RdcuXhciPipeHandle((PHCD_PIPE)request.StreamPipeHandle[i]);
            }
            r->Count = request.StreamsGranted;
            r->StreamFlags = request.Flags;
        }
    }
    r->StreamsDispatched = RDCU_TRUE;
    r->Status = r->StreamsReason == RDCU_STREAMS_SUCCESS ?
                RDCU_OK : RDCU_E_IO;
}

/* Context: work inside the device gate, no lock. */
static void cfgDispatch(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                        RDCU_XHCI_CFG_OP *op, RDCU_XHCI_CFG_PREP *prep,
                        RDCU_XHCI_CFG_RESULT *r, ULONG *held)
{
    RDCU_STATUS status;
    ULONG parts;

    switch (op->Kind) {
    case RDCU_XHCI_CFG_SELECT_CONFIG:
    case RDCU_XHCI_CFG_SELECT_IFACE:
        cfgSelect(hc, dev, op, prep, r, held);
        break;
    case RDCU_XHCI_CFG_STREAMS_OPEN:
    case RDCU_XHCI_CFG_STREAMS_CLOSE:
        cfgStreams(hc, dev, pipe, op, prep, r);
        break;
    case RDCU_XHCI_CFG_RESET_PORT:
        status = RdcuDevReset(op->Device, RDCU_RESET_PORT);
        cfgDeviceStatus(op->Device, r, status);
        break;
    default:
        if (pipe == NULL) {
            r->Status = RDCU_E_PARAM;
            r->ExactStatus = (RDCU_U32)HCD_USBD_INVALID_PIPE;
        } else if (op->Kind == RDCU_XHCI_CFG_ABORT) {
            r->Status = RdcuXferCancel(prep->LivePipe);
            if (r->Status == RDCU_E_IO) {
                /* Preserve the hardware abort error for ABORT_PIPE. */
                r->ExactStatus = (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR;
            }
        } else if (op->Kind == RDCU_XHCI_CFG_RESET_BOTH &&
                   pipe->Dci >= 2 && hcdCfgEndpointOf(pipe) == pipe) {
            status = RdcuPipeReset(prep->LivePipe);
            cfgDeviceStatus(op->Device, r, status);
        } else {
            parts = op->Kind == RDCU_XHCI_CFG_RESET_HOST ? XHCI_PIPE_RESET_HOST :
                    op->Kind == RDCU_XHCI_CFG_RESET_DEVICE ? XHCI_PIPE_RESET_DEVICE :
                    XHCI_PIPE_RESET_HOST | XHCI_PIPE_RESET_DEVICE;
            r->ExactStatus = (RDCU_U32)hcdCfgReset(hc, dev, pipe, parts);
            r->Status = r->ExactStatus == XHCI_USBD_STATUS_SUCCESS ?
                        RDCU_OK : RDCU_E_IO;
        }
        break;
    }
}

/* Context: work inside the device gate, no lock. */
static void cfgBotEnd(const RDCU_XHCI_CFG_OP *op,
                      const RDCU_XHCI_CFG_PREP *prep,
                      const RDCU_XHCI_CFG_RESULT *r)
{
    ULONG event;

    switch (op->Kind) {
    case RDCU_XHCI_CFG_SELECT_CONFIG:
        event = RDCU_XHCI_BOT_EV_SELECT_CONFIG;
        break;
    case RDCU_XHCI_CFG_SELECT_IFACE:
        event = RDCU_XHCI_BOT_EV_SELECT_IFACE;
        break;
    case RDCU_XHCI_CFG_RESET_PORT:
        event = RDCU_XHCI_BOT_EV_RESET_PORT;
        break;
    case RDCU_XHCI_CFG_RESET_BOTH:
    case RDCU_XHCI_CFG_RESET_DEVICE:
        event = RDCU_XHCI_BOT_EV_RESET_CLEAR;
        break;
    case RDCU_XHCI_CFG_STREAMS_OPEN:
    case RDCU_XHCI_CFG_STREAMS_CLOSE:
        return;
    default:
        event = RDCU_XHCI_BOT_EV_OTHER;
        break;
    }
    RdcuXhciBotSlowEnd(op->Device, prep->LivePipe, event,
                      r->Status == RDCU_OK ? XHCI_BOT_XFER_OK : XHCI_BOT_XFER_ERROR);
}

/* Context: work, no lock and no device gate held. The cookie may be freed
 * inside Done; the executor makes no further access to the token. */
static void cfgDone(PXHCI_CORE hc, RDCU_XHCI_CFG_LINK *link,
                    const RDCU_XHCI_CFG_RESULT *r)
{
    XHCI_LOCK_WORD lock;
    RDCU_XHCI_CFG_OP op;

    XhciControllerLockAcquire(&hc->Hc, &lock);
    cfgDescribe(hc, link, &op);
    link->State = CFG_IDLE;
    XhciControllerLockRelease(&hc->Hc, lock);
    RdcuSvcXhciCfgDone((RDCU_HOST *)hc->Host, op.Cookie, r);
}

/* Context: serialized work, controller lock held on entry and released
 * here. Returns false when recovery must run before more work. */
static RDCU_BOOL cfgRunOne(PXHCI_CORE hc, RDCU_XHCI_CFG_LINK *link,
                           XHCI_LOCK_WORD dequeueLock)
{
    RDCU_XHCI_CFG_PREP prep = {0};
    RDCU_XHCI_CFG_RESULT result = {0};
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD lock;
    ULONG release;
    ULONG owed;
    ULONG held;
    RDCU_BOOL streams;
    RDCU_BOOL wakeMasks;
    RDCU_BOOL finalizeSelect;
    RDCU_XHCI_CFG_OP op;

    cfgDescribe(hc, link, &op);
    dev = RdcuXhciDev(op.Device);
    release = dev->FuncRelease;
    dev->FuncRelease = 0;
    cfgDetach(hc, link, RDCU_NULL, 0);
    XhciControllerLockRelease(&hc->Hc, dequeueLock);
    if (dev->Gone || HCD_DEV_FROZEN(dev)) {
        result.Status = RDCU_E_GONE;
        cfgDone(hc, link, &result);
        return RDCU_TRUE;
    }
    if (!XhciSuspLinkActive(dev)) {
        hcdCfgReleaseAgain(hc, dev, release);
        release = 0;
        if (XhciSuspDefers(dev, op.Kind == RDCU_XHCI_CFG_ABORT)) {
            XhciControllerLockAcquire(&hc->Hc, &lock);
            result.Status = RdcuSvcXhciCfgPrepare((RDCU_HOST *)hc->Host, &op,
                                                 RDCU_XHCI_CFG_DEFER,
                                                 RDCU_NULL, RDCU_NULL);
            if (result.Status != RDCU_E_REFUSED) {
                hc->Counters.SuspSlowDeferred++;
            }
            if (result.Status == RDCU_OK || result.Status == RDCU_E_BUSY) {
                cfgInsert(hc, link, dev->SlotId, RDCU_FALSE);
                XhciControllerLockRelease(&hc->Hc, lock);
                return RDCU_TRUE;
            }
            XhciControllerLockRelease(&hc->Hc, lock);
            if (result.Status == RDCU_E_REFUSED) {
                result.Status = RDCU_E_CANCELLED;
            }
            cfgDone(hc, link, &result);
            return RDCU_TRUE;
        }
    }
    HcdCfgReleaseEnter(hc->Host, dev);
    owed = hcdCfgReleaseOne(hc, dev, release);
    XhciControllerLockAcquire(&hc->Hc, &lock);
    cfgDescribe(hc, link, &op);
    XhciControllerLockRelease(&hc->Hc, lock);
    held = op.Function ? owed & op.InterfaceMask : 0;
    hcdCfgReleaseAgain(hc, dev, owed & ~held);
    if (hc->Hc.ControllerFailed || hc->ScratchTainted) {
        hcdCfgReleaseAgain(hc, dev, held);
        HcdCfgReleaseLeave(hc->Host, dev);
        XhciControllerLockAcquire(&hc->Hc, &lock);
        cfgInsert(hc, link, 0, RDCU_TRUE);
        XhciControllerLockRelease(&hc->Hc, lock);
        return RDCU_FALSE;
    }
    if (op.Inputs != RDCU_NULL) {
        prep = *op.Inputs;
        prep.Composite = RDCU_NULL;
        prep.CompositeLength = 0;
    }
    streams = op.Kind == RDCU_XHCI_CFG_STREAMS_OPEN ||
              op.Kind == RDCU_XHCI_CFG_STREAMS_CLOSE;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    pipe = cfgResolve(dev, &op, streams);
    prep.LivePipe = RdcuXhciPipeHandle(pipe);
    result.Status = (link->State & CFG_CANCELLED) != 0 ? RDCU_E_CANCELLED : RDCU_OK;
    XhciControllerLockRelease(&hc->Hc, lock);
    if (result.Status == RDCU_OK) {
        wakeMasks = op.Kind == RDCU_XHCI_CFG_SELECT_CONFIG && !op.Function;
        if (wakeMasks) {
            XhciSuspCfgEnter(hc, dev);
        }
        prep.StreamFlags = op.StreamFlags;
        result.Status = RdcuSvcXhciCfgPrepare((RDCU_HOST *)hc->Host, &op,
                                             RDCU_XHCI_CFG_PREPARE, &prep,
                                             RDCU_NULL);
        finalizeSelect = RDCU_FALSE;
        if (result.Status == RDCU_OK) {
            pipe = prep.LivePipe == RDCU_NULL ? NULL : pipe;
            cfgDispatch(hc, dev, pipe, &op, &prep, &result, &held);
            finalizeSelect = prep.DirectSelect != NULL &&
                (op.Kind == RDCU_XHCI_CFG_SELECT_CONFIG ||
                 op.Kind == RDCU_XHCI_CFG_SELECT_IFACE);
        } else {
            result.ExactStatus = prep.ExactStatus;
            finalizeSelect = prep.ExactStatus != 0 &&
                (op.Kind == RDCU_XHCI_CFG_SELECT_CONFIG ||
                 op.Kind == RDCU_XHCI_CFG_SELECT_IFACE);
        }
        (void)RdcuSvcXhciCfgPrepare((RDCU_HOST *)hc->Host, &op,
                                  RDCU_XHCI_CFG_FINISH, &prep, &result);
        if (op.Kind == RDCU_XHCI_CFG_SELECT_IFACE && result.Status == RDCU_OK &&
            prep.Interface < 32) {
            held &= ~(1UL << prep.Interface);
            hcdCfgReleaseSettled(dev, 1UL << prep.Interface);
        }
        if (wakeMasks) {
            XhciSuspCfgExit(hc, dev, dev->Selected, dev->SelectedLength,
                           result.Status == RDCU_OK && dev->ConfigValue != 0);
        }
        if (finalizeSelect) {
            result.ExactStatus = (RDCU_U32)hcdCfgSelectAnswer(
                hc, dev, (LONG)result.ExactStatus);
        }
        cfgBotEnd(&op, &prep, &result);
        if (op.Kind == RDCU_XHCI_CFG_SELECT_CONFIG ||
            op.Kind == RDCU_XHCI_CFG_SELECT_IFACE) {
            (void)RdcuSvcXhciCfgPrepare((RDCU_HOST *)hc->Host, &op,
                                      RDCU_XHCI_CFG_SETTLE, &prep, &result);
        }
    }
    hcdCfgReleaseAgain(hc, dev, held);
    HcdCfgReleaseLeave(hc->Host, dev);
    cfgDone(hc, link, &result);
    return RDCU_TRUE;
}

/* Context: serialized powered work, no lock. No recursively pumped work. */
void XhciCfgQueueRun(PXHCI_CORE hc)
{
    RDCU_XHCI_CFG_LINK *link;
    XHCI_LOCK_WORD lock;

    if (hc->CfgRunning) {
        return;
    }
    hc->CfgRunning = RDCU_TRUE;
    while (!hc->Hc.ControllerFailed && !hc->ScratchTainted &&
           hc->ScratchHeld == 0) {
        XhciControllerLockAcquire(&hc->Hc, &lock);
        link = hc->CfgHead[0];
        if (link == RDCU_NULL) {
            XhciControllerLockRelease(&hc->Hc, lock);
            break;
        }
        if (!cfgRunOne(hc, link, lock)) {
            break;
        }
    }
    hc->CfgRunning = RDCU_FALSE;
}

/* Context: work; controller lock held. Batch detach preserves the old
 * deferred-before-ready disposal order across completion callbacks. */
static void cfgTake(PXHCI_CORE hc, RDCU_DEV *dev, ULONG slot,
                    RDCU_XHCI_CFG_LINK **head, RDCU_XHCI_CFG_LINK **tail)
{
    RDCU_XHCI_CFG_LINK *link;
    RDCU_XHCI_CFG_LINK *prev;
    RDCU_XHCI_CFG_LINK *next;
    RDCU_XHCI_CFG_OP op;

    prev = RDCU_NULL;
    for (link = hc->CfgHead[slot]; link != RDCU_NULL; link = next) {
        next = link->Next;
        cfgDescribe(hc, link, &op);
        if ((dev != RDCU_NULL && op.Device != dev) ||
            (slot != 0 && !cfgClaim(hc, link, &op))) {
            prev = link;
            continue;
        }
        cfgDetach(hc, link, prev, slot);
        link->State = CFG_RETURNING;
        if (*tail == RDCU_NULL) {
            *head = link;
        } else {
            (*tail)->Next = link;
        }
        *tail = link;
    }
}

/* Context: serialized work, no controller lock on entry. When flushing
 * all devices, work must be excluded and admission closed. */
static RDCU_U32 cfgFlush(PXHCI_CORE hc, RDCU_DEV *dev, RDCU_U32 reason)
{
    RDCU_XHCI_CFG_LINK *head;
    RDCU_XHCI_CFG_LINK *tail;
    RDCU_XHCI_CFG_LINK *link;
    RDCU_XHCI_CFG_RESULT result = {0};
    XHCI_LOCK_WORD lock;
    ULONG slot;
    RDCU_U32 count;

    head = tail = RDCU_NULL;
    count = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    if (dev == RDCU_NULL) {
        for (slot = 1; slot <= XHCI_MAX_SLOTS; slot++) {
            cfgTake(hc, dev, slot, &head, &tail);
        }
    } else {
        cfgTake(hc, dev, RdcuXhciDev(dev)->SlotId, &head, &tail);
    }
    cfgTake(hc, dev, 0, &head, &tail);
    XhciControllerLockRelease(&hc->Hc, lock);
    result.FlushReason = reason;
    result.Status = reason == RDCU_XHCI_CFG_UNREADABLE ? RDCU_E_KEPT :
                    reason == RDCU_XHCI_CFG_SHUTDOWN ? RDCU_E_REFUSED :
                    RDCU_E_GONE;
    while (head != RDCU_NULL) {
        link = head;
        head = link->Next;
        link->Next = RDCU_NULL;
        cfgDone(hc, link, &result);
        count++;
    }
    return count;
}

/* Context: serialized work, no lock. An unpublished device has no tokens. */
void XhciCfgQueueFlushDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                             RDCU_U32 reason)
{
    RDCU_DEV *handle;

    handle = RdcuXhciDevHandle(dev);
    if (handle != RDCU_NULL) {
        (void)cfgFlush(hc, handle, reason);
    }
}

/* Context: serialized work, no lock. */
void RdcuXhciCfgFlush(RDCU_DEV *dev, RDCU_U32 reason)
{
    (void)cfgFlush(cfgCore(dev), dev, reason);
}

/* Context: serialized work, no lock, work excluded and admission closed. */
RDCU_U32 RdcuXhciCfgFlushAll(RDCU_CTL *ctl, RDCU_U32 reason)
{
    return cfgFlush(RdcuXhciCore(ctl), RDCU_NULL, reason);
}
