/*
 * Controller and host fakes for record 0080.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "cfgqueue_fake.h"
#include "xhci_adapt.h"
#include "xhci_hw.h"
#include "xhci_suspctl.h"
#include "rdcu_streams.h"

CFG_FIXTURE F;
static int Checks;
static int Failures;
static const RDCU_U8 Config[12];
/* Neither descriptor offsets nor DCIs sort in request order. */
static const RDCU_U32 Offsets[CFG_ENDPOINTS] = {8, 2, 5};
static const RDCU_U8 Dcis[CFG_ENDPOINTS] = {7, 11, 4};
static const RDCU_U32 RestoreOffsets[32] = {0, 0, 0, 0, 5, 0, 0, 8};
static XHCI_CFG_SELECT Direct;

void check(int truth, const char *what)
{
    Checks++;
    if (!truth) {
        printf("FAIL: %s\n", what);
        Failures++;
    }
}

int cfgReport(void)
{
    printf("%d checks, %d failures\n", Checks, Failures);
    return Failures != 0;
}

void cfgInit(void)
{
    RDCU_U32 i;

    memset(&F, 0, sizeof(F));
    memset(&Direct, 0, sizeof(Direct));
    F.DevHandle.Ctl = (RDCU_CTL *)&F.Ctl;
    F.OtherHandle.Ctl = F.DevHandle.Ctl;
    F.Core.Host = (struct _HCD_CONTROLLER *)&F;
    F.Dev.SlotId = 1;
    F.Other.SlotId = 2;
    F.Dev.Pipes[3] = &F.Pipe;
    F.Pipe.Dci = 3;
    for (i = 0; i < CFG_ENDPOINTS; i++) {
        F.Endpoints[i].Dci = Dcis[i];
    }
    F.Pipe.Streams = &F.Streams;
    F.Streams.Live = 1;
    F.Streams.Count = 1;
    F.Streams.Pipe[1] = &F.Stream;
    F.Stream.Parent = &F.Pipe;
    F.LinkActive = RDCU_TRUE;
}

void cfgOp(CFG_REQUEST *op, RDCU_U32 kind)
{
    memset(op, 0, sizeof(*op));
    op->Op.Device = (RDCU_DEV *)&F.DevHandle;
    op->Op.Cookie = op;
    op->Op.Kind = kind;
    op->Op.HasRequestData = kind != RDCU_XHCI_CFG_RESET_PORT;
}

RDCU_STATUS cfgSubmit(CFG_REQUEST *op)
{
    RDCU_STATUS s;
    XHCI_LOCK_WORD lock;

    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    s = RdcuXhciCfgSubmitLocked((RDCU_CTL *)&F.Ctl, &op->Link);
    XhciControllerLockRelease(&F.Core.Hc, lock);
    return s;
}

RDCU_U32 cfgPending(void)
{
    RDCU_U32 n;
    XHCI_LOCK_WORD lock;

    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    n = RdcuXhciCfgPendingLocked((RDCU_DEV *)&F.DevHandle);
    XhciControllerLockRelease(&F.Core.Hc, lock);
    return n;
}

void cfgResume(CFG_REQUEST *a, CFG_REQUEST *b)
{
    XHCI_LOCK_WORD lock;

    F.LinkActive = RDCU_TRUE;
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    RdcuXhciCfgClaimableLocked((RDCU_CTL *)&F.Ctl, &a->Link);
    if (b != NULL) {
        RdcuXhciCfgClaimableLocked((RDCU_CTL *)&F.Ctl, &b->Link);
    }
    RdcuXhciCfgLinkReadyLocked(a->Op.Device);
    XhciControllerLockRelease(&F.Core.Hc, lock);
}

void cfgHostWithdraw(CFG_REQUEST *op)
{
    XHCI_LOCK_WORD lock;
    RDCU_BOOL ok;

    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    ok = RdcuXhciCfgWithdraw(op->Op.Device, &op->Link);
    XhciControllerLockRelease(&F.Core.Hc, lock);
    CHECK(ok);
    CHECK(!F.Gate);
    F.HostDone += ok;
}

struct _XHCI_CORE *RdcuXhciCore(RDCU_CTL *ctl)
{
    return ctl == (RDCU_CTL *)&F.Ctl ? &F.Core : NULL;
}

struct _HCD_USB_DEVICE *RdcuXhciDev(RDCU_DEV *dev)
{
    return dev == (RDCU_DEV *)&F.DevHandle ? &F.Dev : &F.Other;
}

RDCU_DEV *RdcuXhciDevHandle(struct _HCD_USB_DEVICE *dev)
{
    return (RDCU_DEV *)(dev == &F.Dev ? &F.DevHandle : &F.OtherHandle);
}

/* Context: work inside the device gate, no controller lock. */
struct _HCD_PIPE *RdcuXhciPipe(RDCU_PIPE *pipe)
{
    RDCU_U32 i;

    for (i = 0; i < CFG_ENDPOINTS; i++) {
        if (pipe == (RDCU_PIPE *)&F.EndpointHandles[i]) {
            return &F.Endpoints[i];
        }
    }
    if (pipe == (RDCU_PIPE *)&F.PipeHandle) {
        return &F.Pipe;
    }
    return pipe == (RDCU_PIPE *)&F.StreamHandle ? &F.Stream : NULL;
}

RDCU_PIPE *RdcuXhciPipeHandle(struct _HCD_PIPE *pipe)
{
    if (pipe == &F.Dev.Ep0Pipe) {
        return (RDCU_PIPE *)&F.Ep0Handle;
    }
    if (pipe == &F.Pipe) {
        return (RDCU_PIPE *)&F.PipeHandle;
    }
    return pipe == &F.Stream ? (RDCU_PIPE *)&F.StreamHandle : NULL;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *lock)
{
    (void)ext;
    CHECK(!F.Locked);
    F.Locked = RDCU_TRUE;
    *lock = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD lock)
{
    (void)ext;
    (void)lock;
    CHECK(F.Locked);
    F.Locked = RDCU_FALSE;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&F);
    F.WakeCount++;
}

ULONG XhciSuspLinkActive(PHCD_USB_DEVICE dev)
{
    (void)dev;
    return F.LinkActive;
}

RDCU_BOOL XhciSuspDefers(PHCD_USB_DEVICE dev, RDCU_BOOL abortOnly)
{
    return !XhciSuspLinkActive(dev) && !abortOnly;
}

VOID XhciSuspCfgEnter(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
    CHECK(F.Gate && !F.Locked);
}

VOID XhciSuspCfgExit(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                    const UCHAR *config, ULONG length, ULONG ok)
{
    (void)hc;
    (void)dev;
    (void)config;
    (void)length;
    (void)ok;
    CHECK(F.Gate && !F.Locked);
}

VOID HcdCfgReleaseEnter(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
    CHECK(!F.Gate && !F.Locked);
    F.Gate = RDCU_TRUE;
}

VOID HcdCfgReleaseLeave(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    CHECK(F.Gate && !F.Locked);
    F.Gate = RDCU_FALSE;
    if (F.Competing) {
        F.CompetitorRan = RDCU_TRUE;
        F.CompetitorSawPipe = dev->Pipes[3] != NULL;
    }
}

ULONG hcdCfgReleaseOne(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG mask)
{
    CHECK(F.Gate && !F.Locked);
    F.Released = mask;
    if (F.DropPipe) {
        CHECK(!F.CompetitorRan);
        F.Competing = RDCU_TRUE;
        dev->Pipes[3] = NULL;
    }
    if (F.FailRelease) {
        hc->ScratchTainted = 1;
    }
    return F.Owed;
}

VOID hcdCfgReleaseAgain(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG owed)
{
    (void)hc;
    CHECK(!F.Locked);
    dev->FuncRelease |= owed;
}

VOID hcdCfgReleaseSettled(PHCD_USB_DEVICE dev, ULONG mask)
{
    (void)dev;
    CHECK(F.Gate && !F.Locked);
    F.Settled |= mask;
}

PHCD_PIPE hcdCfgEndpointOf(PHCD_PIPE pipe)
{
    return pipe->Parent == NULL ? pipe : pipe->Parent;
}

void RdcuSvcXhciCfgDescribe(RDCU_HOST *host, RDCU_XHCI_CFG_LINK *link,
                           RDCU_XHCI_CFG_OP *op)
{
    CHECK(host == (RDCU_HOST *)&F && F.Locked);
    *op = ((CFG_REQUEST *)link)->Op;
}

ULONG XhciPipeFindInterface(const UCHAR *cfg, ULONG length, ULONG ifNum,
                             ULONG alt, XHCI_PIPE_IFACE *out)
{
    (void)cfg;
    (void)length;
    (void)ifNum;
    (void)alt;
    memset(out, 0, sizeof(*out));
    return XHCI_PIPE_OK;
}

PHCD_PIPE hcdCfgEndpointPipe(PHCD_USB_DEVICE dev, PVOID handle)
{
    return dev->Pipes[3] != NULL && handle == dev->Pipes[3] ?
           dev->Pipes[3] : NULL;
}

PHCD_PIPE HcdCfgPipe(PHCD_USB_DEVICE dev, PVOID handle)
{
    return handle == &F.Stream ? &F.Stream : hcdCfgEndpointPipe(dev, handle);
}

RDCU_STATUS RdcuSvcXhciCfgPrepare(RDCU_HOST *host, RDCU_XHCI_CFG_OP *op,
                                 RDCU_U32 phase, RDCU_XHCI_CFG_PREP *prep,
                                 const RDCU_XHCI_CFG_RESULT *result)
{
    CHECK(host == (RDCU_HOST *)&F);
    if (phase == RDCU_XHCI_CFG_DEFER) {
        CHECK(F.Locked && !F.Gate);
        return F.Closing ? RDCU_E_REFUSED :
               F.AlreadyCancelled ? RDCU_E_CANCELLED : RDCU_OK;
    }
    if (phase == RDCU_XHCI_CFG_CLAIM) {
        CHECK(F.Locked && !F.Gate);
        return F.CancelOwns == op->Cookie ? RDCU_E_BUSY : RDCU_OK;
    }
    CHECK(F.Gate && !F.Locked);
    if (phase == RDCU_XHCI_CFG_FINISH || phase == RDCU_XHCI_CFG_SETTLE) {
        CHECK(result != NULL);
        return RDCU_OK;
    }
    F.Dispatches++;
    if (F.Recursive) {
        XhciCfgQueueRun(&F.Core);
    }
    if (F.PrepareStatus != RDCU_OK) {
        prep->ExactStatus = (RDCU_U32)HCD_USBD_BUFFER_TOO_SMALL;
        return F.PrepareStatus;
    }
    if (F.SelectEndpoints) {
        prep->Config = Config;
        prep->ConfigLength = sizeof(Config);
        prep->Offsets = Offsets;
        prep->OffsetCount = CFG_ENDPOINTS;
        prep->RestoreMask = (1UL << 4) | (1UL << 7);
        prep->RestoreOffsets = RestoreOffsets;
    }
    if (op->Kind == RDCU_XHCI_CFG_SELECT_CONFIG && F.Composite != NULL) {
        prep->DirectSelect = &Direct;
        CHECK(RdcuXhciCfgCopyComposite(op->Device, prep, F.Composite, 1) == RDCU_OK);
        CHECK(prep->Composite != F.Composite);
        (*F.Composite)++;
    }
    return RDCU_OK;
}

void RdcuSvcXhciCfgDone(RDCU_HOST *host, void *cookie,
                       const RDCU_XHCI_CFG_RESULT *result)
{
    CHECK(host == (RDCU_HOST *)&F);
    CHECK(!F.Locked && !F.Gate);
    F.DoneOrder[F.DoneCount] = (CFG_REQUEST *)cookie;
    F.Result[F.DoneCount] = *result;
    F.DoneCount++;
}

RDCU_U32 RdcuXhciDevUsbd(RDCU_DEV *dev)
{
    (void)dev;
    return F.SelectStatus == RDCU_OK ? 0UL : (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR;
}

/* Context: work inside the device gate, no controller lock. */
RDCU_STATUS RdcuDevInfo(RDCU_DEV *dev, RDCU_DEV_INFO *info)
{
    CHECK(dev == (RDCU_DEV *)&F.DevHandle && F.Gate && !F.Locked);
    info->Config = Config;
    info->ConfigLength = sizeof(Config);
    return RDCU_OK;
}

RDCU_STATUS RdcuDevSelectConfig(RDCU_DEV *dev, const RDCU_U8 *config,
                               RDCU_U32 length, const RDCU_U8 *pairs,
                               RDCU_U32 count)
{
    (void)dev;
    (void)config;
    (void)length;
    (void)pairs;
    (void)count;
    CHECK(F.Gate && !F.Locked);
    F.Selects++;
    return F.SelectStatus;
}

RDCU_STATUS XhciAdaptDevSelectAltSource(RDCU_DEV *dev, RDCU_U32 number,
                                      RDCU_U32 alternate,
                                      const RDCU_XHCI_CFG_OP *op,
                                      const RDCU_XHCI_CFG_PREP *prep)
{
    (void)number;
    (void)alternate;
    (void)op;
    return RdcuDevSelectConfig(dev, prep->Config, 0, NULL, 0);
}

/* Context: work inside the device gate, no controller lock. */
RDCU_STATUS RdcuPipeOpen(RDCU_DEV *dev, const RDCU_U8 *descriptor,
                        RDCU_PIPE **pipe)
{
    RDCU_U32 i;

    CHECK(dev == (RDCU_DEV *)&F.DevHandle && F.Gate && !F.Locked);
    CHECK(F.Selects == 1);
    for (i = 0; i < CFG_ENDPOINTS; i++) {
        if (descriptor == Config + Offsets[i]) {
            CHECK(F.Opens < CFG_ENDPOINTS);
            if (F.Opens < CFG_ENDPOINTS) {
                F.OpenedAt[F.Opens] = Offsets[i];
            }
            F.Opens++;
            if (F.Opens == F.FailOpen) {
                return RDCU_E_IO;
            }
            *pipe = (RDCU_PIPE *)&F.EndpointHandles[i];
            return RDCU_OK;
        }
    }
    CHECK(0);
    return RDCU_E_PARAM;
}

/* Context: work inside the device gate, no controller lock. */
RDCU_STATUS RdcuPipeClose(RDCU_PIPE *pipe)
{
    CHECK(F.Gate && !F.Locked);
    F.Closes++;
    F.LastClosed = pipe;
    return RDCU_OK;
}

RDCU_STATUS RdcuDevReset(RDCU_DEV *dev, RDCU_U32 kind)
{
    (void)dev;
    CHECK(F.Gate && !F.Locked && kind == RDCU_RESET_PORT);
    return RDCU_OK;
}

RDCU_STATUS RdcuPipeReset(RDCU_PIPE *pipe)
{
    (void)pipe;
    CHECK(F.Gate && !F.Locked);
    return RDCU_OK;
}

RDCU_STATUS RdcuXferCancel(RDCU_PIPE *pipe)
{
    (void)pipe;
    CHECK(F.Gate && !F.Locked);
    return F.AbortStatus;
}

LONG hcdCfgSelectAnswer(PXHCI_CORE hc, PHCD_USB_DEVICE dev, LONG usbd)
{
    (void)hc;
    (void)dev;
    CHECK(F.Gate && !F.Locked);
    return usbd;
}

LONG hcdCfgSelectFunction(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          PXHCI_CFG_SELECT sel, PULONG held)
{
    (void)hc;
    (void)dev;
    (void)held;
    CHECK(F.Gate && !F.Locked);
    CHECK(sel->RecLength == 1);
    F.SeenComposite = sel->RecBytes[0];
    F.Selects++;
    return XHCI_USBD_STATUS_SUCCESS;
}

LONG hcdCfgSelectOnce(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PXHCI_CFG_SELECT sel)
{
    (void)hc;
    (void)dev;
    (void)sel;
    F.Selects++;
    return HCD_USBD_BUFFER_TOO_SMALL;
}

LONG hcdCfgSelectInterface(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           PXHCI_CFG_SELECT sel)
{
    return hcdCfgSelectOnce(hc, dev, sel);
}

LONG hcdCfgReset(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                 ULONG parts)
{
    (void)hc;
    (void)dev;
    (void)pipe;
    CHECK(F.Gate && !F.Locked && parts != 0);
    return XHCI_USBD_STATUS_SUCCESS;
}

ULONG hcdCfgStreamsOpen(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                        ULONG speed, PRDCU_STREAMS_REQUEST request, ULONG exact)
{
    (void)hc;
    (void)dev;
    (void)pipe;
    (void)speed;
    (void)exact;
    CHECK(F.Gate && !F.Locked);
    CHECK(request->Flags == RDCU_STREAMS_F_CLIENT_MASK);
    request->Flags |= RDCU_STREAMS_F_ACK_CONTRACT;
    request->StreamsGranted = 1;
    request->StreamPipeHandle[1] = &F.Stream;
    return RDCU_STREAMS_SUCCESS;
}

ULONG hcdCfgStreamsClose(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe)
{
    (void)hc;
    (void)dev;
    (void)pipe;
    CHECK(F.Gate && !F.Locked);
    return RDCU_STREAMS_SUCCESS;
}

void RdcuXhciBotSlowEnd(RDCU_DEV *dev, RDCU_PIPE *pipe,
                        RDCU_U32 event, RDCU_U32 how)
{
    (void)dev;
    (void)pipe;
    (void)event;
    (void)how;
    CHECK(F.Gate && !F.Locked);
    F.BotEvents++;
}
