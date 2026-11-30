/*
 * Ownership and dispatch-time input tests for record 0080.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "cfgqueue_fake.h"
#include "rdcu_streams.h"

static void cancellation(void)
{
    CFG_REQUEST a, b, c;
    XHCI_LOCK_WORD lock;

    cfgInit();
    F.LinkActive = RDCU_FALSE;
    cfgOp(&a, RDCU_XHCI_CFG_SELECT_CONFIG);
    cfgOp(&b, RDCU_XHCI_CFG_SELECT_IFACE);
    cfgOp(&c, RDCU_XHCI_CFG_RESET_PORT);
    a.Op.Binding = &a;
    b.Op.Binding = &b;
    F.AlreadyCancelled = RDCU_TRUE;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.DoneCount == 1 && F.Result[0].Status == RDCU_E_CANCELLED);
    CHECK(cfgPending() == 0);
    F.AlreadyCancelled = RDCU_FALSE;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    CHECK(cfgSubmit(&b) == RDCU_OK);
    CHECK(cfgSubmit(&c) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    F.Closing = RDCU_TRUE;
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    /* A different binding precedes the one being closed. */
    CHECK(RdcuXhciCfgClaimBindingLocked(b.Op.Device, b.Op.Binding) == &b.Link);
    CHECK(RdcuXhciCfgWithdraw(b.Op.Device, &b.Link));
    XhciControllerLockRelease(&F.Core.Hc, lock);
    F.HostDone++;
    F.CancelOwns = &a;
    RdcuXhciCfgFlush(a.Op.Device, RDCU_XHCI_CFG_REMOVE);
    CHECK(F.DoneCount == 2 && F.DoneOrder[1] == &c);
    CHECK(F.HostDone == 1 && cfgPending() == 1);
    cfgHostWithdraw(&a);
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    CHECK(!RdcuXhciCfgWithdraw(a.Op.Device, &a.Link));
    XhciControllerLockRelease(&F.Core.Hc, lock);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.HostDone == 2 && F.DoneCount == 2 && cfgPending() == 0);
    CHECK(F.Dispatches == 0);
}

static void cancelAfterClaim(void)
{
    CFG_REQUEST a;
    XHCI_LOCK_WORD lock;

    cfgInit();
    F.LinkActive = RDCU_FALSE;
    cfgOp(&a, RDCU_XHCI_CFG_SELECT_CONFIG);
    CHECK(cfgSubmit(&a) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    cfgResume(&a, NULL);
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    RdcuXhciCfgCancelLocked((RDCU_CTL *)&F.Ctl, &a.Link);
    XhciControllerLockRelease(&F.Core.Hc, lock);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Dispatches == 0 && F.DoneCount == 1 && F.HostDone == 0);
    CHECK(F.Result[0].Status == RDCU_E_CANCELLED);
}

static void dispatchInputs(void)
{
    CFG_REQUEST a, b;
    RDCU_U8 first = 9;
    RDCU_U8 second = 17;

    cfgInit();
    cfgOp(&a, RDCU_XHCI_CFG_SELECT_CONFIG);
    a.Op.Function = 1;
    a.Op.InterfaceMask = 1;
    F.Composite = &first;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    F.Composite = &second;
    XhciCfgQueueRun(&F.Core);
    CHECK(first == 9 && second == 18 && F.SeenComposite == 17);

    cfgOp(&b, RDCU_XHCI_CFG_RESET_BOTH);
    /* Windows exposes the record's address. It may already be stale. */
    b.Op.Pipe = (RDCU_PIPE *)&F.Pipe;
    b.Op.PipeIsRecord = RDCU_TRUE;
    F.DropPipe = RDCU_TRUE;
    F.Dev.FuncRelease = 1;
    CHECK(cfgSubmit(&b) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Released == 1 && F.Dispatches == 2);
    CHECK(F.DoneCount == 2 && F.Result[1].Status == RDCU_E_PARAM);
    CHECK(F.Result[1].ExactStatus == (RDCU_U32)HCD_USBD_INVALID_PIPE);
    CHECK(!F.Gate && F.CompetitorRan && !F.CompetitorSawPipe);
}

/* Context: host model on the serialized work sequence, no lock on entry. */
static void defaultPipe(void)
{
    CFG_REQUEST abort, reset;

    cfgInit();
    cfgOp(&abort, RDCU_XHCI_CFG_ABORT);
    abort.Op.Pipe = (RDCU_PIPE *)&F.Dev.Ep0Pipe;
    abort.Op.PipeIsRecord = RDCU_TRUE;
    cfgOp(&reset, RDCU_XHCI_CFG_RESET_BOTH);
    reset.Op.Pipe = RdcuXhciPipeHandle(&F.Dev.Ep0Pipe);
    CHECK(abort.Op.Pipe != RDCU_NULL && reset.Op.Pipe != RDCU_NULL);
    CHECK(cfgSubmit(&abort) == RDCU_OK);
    CHECK(cfgSubmit(&reset) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.DoneCount == 2);
    CHECK(F.Result[0].ExactStatus == (RDCU_U32)HCD_USBD_INVALID_PIPE);
    CHECK(F.Result[1].ExactStatus == (RDCU_U32)HCD_USBD_INVALID_PIPE);
}

/* Context: host model with the device gate held; no controller lock. */
static void compositeCopy(void)
{
    RDCU_XHCI_CFG_PREP prep = {0};
    RDCU_DEV *dev;
    RDCU_U8 input[3] = {9, 17, 31};

    cfgInit();
    dev = (RDCU_DEV *)&F.DevHandle;
    F.Gate = RDCU_TRUE;
    CHECK(RdcuXhciCfgCopyComposite(dev, &prep, NULL, 0) == RDCU_OK);
    CHECK(prep.Composite == NULL && prep.CompositeLength == 0);
    CHECK(RdcuXhciCfgCopyComposite(dev, &prep, NULL, 1) == RDCU_E_PARAM);
    CHECK(RdcuXhciCfgCopyComposite(dev, &prep, input,
                                  sizeof(F.Core.CfgComposite) + 1) == RDCU_E_PARAM);
    CHECK(RdcuXhciCfgCopyComposite(dev, &prep, input, sizeof(input)) == RDCU_OK);
    input[1] = 0;
    CHECK(prep.Composite == F.Core.CfgComposite && prep.CompositeLength == 3);
    CHECK(prep.Composite[0] == 9 && prep.Composite[1] == 17 &&
          prep.Composite[2] == 31);
    CHECK(RdcuXhciCfgCopyComposite(dev, &prep, input, 1) == RDCU_E_PARAM);
    CHECK(prep.CompositeLength == 3 && prep.Composite[1] == 17);
}

static void shortSelect(void)
{
    CFG_REQUEST a;
    RDCU_XHCI_CFG_PREP prep = {0};
    XHCI_CFG_SELECT carrier = {0};

    cfgInit();
    cfgOp(&a, RDCU_XHCI_CFG_SELECT_CONFIG);
    F.PrepareStatus = RDCU_E_PARAM;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Selects == 0 && F.DoneCount == 1);
    CHECK(F.Result[0].ExactStatus == (RDCU_U32)HCD_USBD_BUFFER_TOO_SMALL);
    F.PrepareStatus = RDCU_OK;
    prep.DirectSelect = &carrier;
    a.Op.Inputs = &prep;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Selects == 1 && F.DoneCount == 2);
    CHECK(F.Result[1].ExactStatus == (RDCU_U32)HCD_USBD_BUFFER_TOO_SMALL);
}

/* Context: serialized host-model work, no lock on entry. */
static void selectEndpoints(void)
{
    static const RDCU_U32 expectedOffsets[CFG_ENDPOINTS] = {8, 2, 5};
    static const RDCU_U8 expectedDcis[CFG_ENDPOINTS] = {7, 11, 4};
    const RDCU_XHCI_CFG_RESULT *result;
    CFG_REQUEST request;
    RDCU_U32 i;

    cfgInit();
    F.SelectEndpoints = RDCU_TRUE;
    cfgOp(&request, RDCU_XHCI_CFG_SELECT_CONFIG);
    CHECK(cfgSubmit(&request) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    result = &F.Result[0];
    CHECK(F.Selects == 1 && F.Opens == CFG_ENDPOINTS && F.Closes == 0);
    CHECK(F.DoneCount == 1 && result->Status == RDCU_OK && result->Selected);
    CHECK(result->Count == CFG_ENDPOINTS && result->Restored == 0);
    for (i = 0; i < CFG_ENDPOINTS; i++) {
        CHECK(F.OpenedAt[i] == expectedOffsets[i]);
        CHECK(result->Handles[i] == (RDCU_PIPE *)&F.EndpointHandles[i]);
        CHECK(result->OpenedDci[i] == expectedDcis[i]);
        CHECK(result->OpenedOffsets[i] == expectedOffsets[i]);
    }
}

/* Context: serialized host-model work, no lock on entry. */
static void rollbackEndpoints(void)
{
    const RDCU_XHCI_CFG_RESULT *result;
    CFG_REQUEST request;

    cfgInit();
    F.SelectEndpoints = RDCU_TRUE;
    F.FailOpen = 2;
    cfgOp(&request, RDCU_XHCI_CFG_SELECT_CONFIG);
    CHECK(cfgSubmit(&request) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    result = &F.Result[0];
    CHECK(F.Selects == 1 && F.Opens == 2 && F.Closes == 1);
    CHECK(F.OpenedAt[0] == 8 && F.OpenedAt[1] == 2);
    CHECK(F.LastClosed == (RDCU_PIPE *)&F.EndpointHandles[0]);
    CHECK(F.DoneCount == 1 && result->Status == RDCU_E_IO);
    CHECK(result->Selected && result->Count == 0 && result->Restored == 0);
    /* Windows keeps the offset of the closed endpoint for reset bookkeeping. */
    CHECK(result->OpenedDci[0] == 7 && result->OpenedOffsets[0] == 8);
    CHECK(result->OpenedDci[1] == 0 && result->OpenedOffsets[1] == 0);
    CHECK(result->OpenedDci[2] == 0 && result->OpenedOffsets[2] == 0);
}

/* Context: serialized host-model work, no lock on entry. */
static void restoreEndpoints(void)
{
    const RDCU_XHCI_CFG_RESULT *result;
    CFG_REQUEST request;

    cfgInit();
    F.SelectEndpoints = RDCU_TRUE;
    F.SelectStatus = RDCU_E_IO;
    cfgOp(&request, RDCU_XHCI_CFG_SELECT_IFACE);
    CHECK(cfgSubmit(&request) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    result = &F.Result[0];
    CHECK(F.Selects == 1 && F.Opens == 2 && F.Closes == 0);
    CHECK(F.OpenedAt[0] == 5 && F.OpenedAt[1] == 8);
    CHECK(F.DoneCount == 1 && result->Status == RDCU_E_IO);
    CHECK(!result->Selected && result->Count == 0);
    CHECK(result->Restored == ((1UL << 4) | (1UL << 7)));
}

static void streamAnswers(void)
{
    CFG_REQUEST request;

    cfgInit();
    cfgOp(&request, RDCU_XHCI_CFG_STREAMS_OPEN);
    request.Op.Pipe = (RDCU_PIPE *)&F.Pipe;
    request.Op.PipeIsRecord = RDCU_TRUE;
    request.Op.Streams = 1;
    request.Op.StreamFlags = RDCU_STREAMS_F_CLIENT_MASK;
    CHECK(cfgSubmit(&request) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.DoneCount == 1 && F.Result[0].StreamsDispatched);
    CHECK(F.Result[0].StreamsReason == RDCU_STREAMS_SUCCESS);
    CHECK(F.Result[0].Count == 1 &&
          F.Result[0].Handles[1] == RdcuXhciPipeHandle(&F.Stream));
    CHECK(F.Result[0].StreamFlags ==
          (RDCU_STREAMS_F_CLIENT_MASK | RDCU_STREAMS_F_ACK_CONTRACT));
    CHECK(F.BotEvents == 0);
}

int main(void)
{
    cancellation();
    cancelAfterClaim();
    dispatchInputs();
    defaultPipe();
    compositeCopy();
    shortSelect();
    selectEndpoints();
    rollbackEndpoints();
    restoreEndpoints();
    streamAnswers();
    return cfgReport();
}
