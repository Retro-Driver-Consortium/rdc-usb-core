/*
 * Controller scheduling tests for record 0080.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "cfgqueue_fake.h"

static void order(void)
{
    CFG_REQUEST a, b, c;
    XHCI_LOCK_WORD lock;

    cfgInit();
    F.LinkActive = RDCU_FALSE;
    cfgOp(&a, RDCU_XHCI_CFG_SELECT_CONFIG);
    cfgOp(&b, RDCU_XHCI_CFG_RESET_PORT);
    cfgOp(&c, RDCU_XHCI_CFG_RESET_PORT);
    F.Dev.BotLatch = 1;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    CHECK(F.Dev.BotLatch == 0);
    CHECK(cfgSubmit(&a) == RDCU_E_PARAM);
    CHECK(cfgSubmit(&b) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.DoneCount == 0 && F.Dispatches == 0);
    CHECK(F.Core.Counters.SuspSlowDeferred == 2);
    CHECK(cfgPending() == 2);
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    CHECK(!XhciCfgQueueIdleLocked(&F.Dev));
    CHECK(XhciCfgQueueIdleLocked(&F.Other));
    XhciControllerLockRelease(&F.Core.Hc, lock);
    CHECK(cfgSubmit(&c) == RDCU_OK);
    cfgResume(&a, &b);
    F.Recursive = RDCU_TRUE;
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Dispatches == 3 && F.DoneCount == 3);
    CHECK(F.DoneOrder[0] == &a && F.DoneOrder[1] == &b && F.DoneOrder[2] == &c);
    CHECK(cfgPending() == 0);
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    CHECK(XhciCfgQueueIdleLocked(&F.Dev));
    XhciControllerLockRelease(&F.Core.Hc, lock);
}

static void flush(void)
{
    CFG_REQUEST a, b, c;

    cfgInit();
    F.LinkActive = RDCU_FALSE;
    cfgOp(&a, RDCU_XHCI_CFG_RESET_PORT);
    cfgOp(&b, RDCU_XHCI_CFG_SELECT_IFACE);
    cfgOp(&c, RDCU_XHCI_CFG_ABORT);
    a.Op.Device = (RDCU_DEV *)&F.OtherHandle;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    CHECK(cfgSubmit(&b) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(cfgSubmit(&c) == RDCU_OK);
    F.Core.ShutLatched = 1;
    CHECK(RdcuXhciCfgFlushAll((RDCU_CTL *)&F.Ctl, RDCU_XHCI_CFG_SHUTDOWN) == 3);
    CHECK(F.DoneCount == 3 && F.Dispatches == 0);
    CHECK(F.DoneOrder[0] == &b && F.DoneOrder[1] == &a && F.DoneOrder[2] == &c);
    CHECK(F.Result[0].FlushReason == RDCU_XHCI_CFG_SHUTDOWN);
    CHECK(F.Result[2].Status == RDCU_E_REFUSED);
    CHECK(cfgPending() == 0);
}

/* Context: host model on the serialized work sequence, no lock on entry. */
static void drainDevice(void)
{
    CFG_REQUEST a, b, c;

    cfgInit();
    F.LinkActive = RDCU_FALSE;
    cfgOp(&a, RDCU_XHCI_CFG_SELECT_IFACE);
    cfgOp(&b, RDCU_XHCI_CFG_ABORT);
    cfgOp(&c, RDCU_XHCI_CFG_RESET_PORT);
    c.Op.Device = (RDCU_DEV *)&F.OtherHandle;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(cfgSubmit(&b) == RDCU_OK);
    CHECK(cfgSubmit(&c) == RDCU_OK);
    F.Dev.Gone = 1;
    XhciCfgQueueFlushDevice(&F.Core, &F.Dev, RDCU_XHCI_CFG_UNREADABLE);
    CHECK(F.DoneCount == 2 && F.Dispatches == 0);
    CHECK(F.DoneOrder[0] == &a && F.DoneOrder[1] == &b);
    CHECK(F.Result[0].FlushReason == RDCU_XHCI_CFG_UNREADABLE);
    CHECK(F.Result[0].Status == RDCU_E_KEPT && F.Result[1].Status == RDCU_E_KEPT);
    CHECK(cfgPending() == 0);
    F.Core.ShutLatched = 1;
    CHECK(RdcuXhciCfgFlushAll((RDCU_CTL *)&F.Ctl, RDCU_XHCI_CFG_SHUTDOWN) == 1);
    CHECK(F.DoneCount == 3 && F.DoneOrder[2] == &c);
}

/* Context: host model. The test acquires the controller lock. */
static void contention(void)
{
    CFG_REQUEST a, b, c;
    XHCI_LOCK_WORD lock;

    cfgInit();
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    CHECK(!XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    F.Pipe.CancelPending = 1;
    CHECK(XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    F.Pipe.CancelPending = 0;
    F.Pipe.Paused = 1;
    CHECK(XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    F.Pipe.Paused = 0;
    F.Pipe.Closed = 1;
    CHECK(XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    F.Pipe.Closed = 0;
    F.Dev.AbortAll = 1;
    CHECK(XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    F.Dev.AbortAll = 0;
    XhciControllerLockRelease(&F.Core.Hc, lock);
    F.LinkActive = RDCU_FALSE;
    cfgOp(&a, RDCU_XHCI_CFG_RESET_HOST);
    cfgOp(&b, RDCU_XHCI_CFG_RESET_DEVICE);
    cfgOp(&c, RDCU_XHCI_CFG_RESET_PORT);
    a.Op.Pipe = (RDCU_PIPE *)&F.Stream;
    a.Op.PipeIsRecord = RDCU_TRUE;
    b.Op.Pipe = RdcuXhciPipeHandle(&F.Pipe);
    CHECK(cfgSubmit(&a) == RDCU_OK);
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    CHECK(XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    XhciControllerLockRelease(&F.Core.Hc, lock);
    XhciCfgQueueRun(&F.Core);
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    CHECK(!XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    XhciControllerLockRelease(&F.Core.Hc, lock);
    CHECK(cfgSubmit(&b) == RDCU_OK);
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    CHECK(!XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    XhciControllerLockRelease(&F.Core.Hc, lock);
    CHECK(cfgSubmit(&c) == RDCU_OK);
    XhciControllerLockAcquire(&F.Core.Hc, &lock);
    CHECK(XhciCfgQueueRetryContended(&F.Core, &F.Dev, &F.Pipe));
    CHECK(!XhciCfgQueueRetryContended(&F.Core, &F.Other, &F.Pipe));
    XhciControllerLockRelease(&F.Core.Hc, lock);
    RdcuXhciCfgFlush(a.Op.Device, RDCU_XHCI_CFG_REMOVE);
    CHECK(F.DoneOrder[0] == &a && F.Result[0].Status == RDCU_E_GONE);
    CHECK(cfgPending() == 0);
}

static void releases(void)
{
    CFG_REQUEST a, b;

    cfgInit();
    cfgOp(&a, RDCU_XHCI_CFG_SELECT_IFACE);
    cfgOp(&b, RDCU_XHCI_CFG_RESET_PORT);
    a.Op.Function = 1;
    a.Op.InterfaceMask = 3;
    F.Dev.FuncRelease = 7;
    F.Owed = 7;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    CHECK(cfgSubmit(&b) == RDCU_OK);
    F.Core.ScratchHeld = 1;
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Dispatches == 0 && cfgPending() == 2);
    F.Core.ScratchHeld = 0;
    F.Core.Hc.ControllerFailed = 1;
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Dispatches == 0 && cfgPending() == 2);
    F.Core.Hc.ControllerFailed = 0;
    F.FailRelease = RDCU_TRUE;
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Released == 7 && F.Dev.FuncRelease == 7);
    CHECK(F.Dispatches == 0 && cfgPending() == 2 && !F.Gate);
    F.FailRelease = RDCU_FALSE;
    F.Core.ScratchTainted = 0;
    XhciCfgQueueRun(&F.Core);
    CHECK(F.DoneOrder[0] == &a && F.DoneOrder[1] == &b);
    CHECK(F.Settled == 1 && cfgPending() == 0);
    CHECK(F.Released == 6);
}

static void admission(void)
{
    CFG_REQUEST a, b;

    cfgInit();
    cfgOp(&a, RDCU_XHCI_CFG_ABORT);
    cfgOp(&b, RDCU_XHCI_CFG_RESET_PORT);
    F.Core.ShutLatched = 1;
    CHECK(cfgSubmit(&a) == RDCU_E_REFUSED);
    F.Dev.Gone = 1;
    CHECK(cfgSubmit(&a) == RDCU_E_GONE);
    F.Core.Hc.Tol.Unreadable = 1;
    CHECK(cfgSubmit(&a) == RDCU_E_KEPT);
    CHECK(cfgSubmit(&b) == RDCU_E_GONE);
    CHECK(F.DoneCount == 0 && cfgPending() == 0);
    F.Core.Hc.Tol.Unreadable = 0;
    F.Dev.Gone = 0;
    F.Core.ShutLatched = 0;
    F.LinkActive = RDCU_FALSE;
    a.Op.Pipe = RdcuXhciPipeHandle(&F.Pipe);
    F.Dev.FuncRelease = 1;
    CHECK(cfgSubmit(&a) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.Released == 0 && F.Dev.FuncRelease == 1);
    CHECK(F.Dispatches == 1 && F.DoneCount == 1);
}

/* Context: host model on the serialized work sequence, no lock on entry. */
static void abortStatus(void)
{
    CFG_REQUEST failed, succeeded;

    cfgInit();
    cfgOp(&failed, RDCU_XHCI_CFG_ABORT);
    failed.Op.Pipe = RdcuXhciPipeHandle(&F.Pipe);
    F.AbortStatus = RDCU_E_IO;
    CHECK(cfgSubmit(&failed) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.DoneCount == 1 && F.DoneOrder[0] == &failed);
    CHECK(F.Result[0].Status == RDCU_E_IO);
    CHECK(F.Result[0].ExactStatus == (RDCU_U32)HCD_USBD_INTERNAL_HC_ERROR);

    cfgOp(&succeeded, RDCU_XHCI_CFG_ABORT);
    succeeded.Op.Pipe = RdcuXhciPipeHandle(&F.Pipe);
    F.AbortStatus = RDCU_OK;
    CHECK(cfgSubmit(&succeeded) == RDCU_OK);
    XhciCfgQueueRun(&F.Core);
    CHECK(F.DoneCount == 2 && F.DoneOrder[1] == &succeeded);
    CHECK(F.Result[1].Status == RDCU_OK);
    CHECK(F.Result[1].ExactStatus == 0);
}

int main(void)
{
    order();
    flush();
    drainDevice();
    contention();
    releases();
    admission();
    abortStatus();
    return cfgReport();
}
