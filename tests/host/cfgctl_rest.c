/*
 * cfgctl_rest.c - counting stubs for the calls of the xHCI core's moved
 * configuration (src/xhci/xhci_cfgctl.c, design record 0050, pair 5) that
 * tests/host/test_xhci_cfgctl.c does not drive: the commands but the
 * Configure Endpoint, the rings' and the transfer layer's calls but those a
 * pipe's opening and closing make, the streams' and the pool's machines,
 * the hub classes and the host's interim calls. Each counts a stray call
 * and answers 0; the suite checks the count. A unit of its own, with no
 * header: each stub is an old-style definition taking whatever it is
 * passed. Made by a script from the link's undefined names, less the
 * names the suite fakes to open pipes.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

unsigned long RestStrayCalls;
const char *RestStrayLast;

#define REST_STUB(n)                                                         \
    unsigned long n()                                                        \
    {                                                                        \
        RestStrayCalls++;                                                    \
        RestStrayLast = #n;                                                  \
        return 0;                                                            \
    }

REST_STUB(HcdDevRetryReplay)
REST_STUB(HcdDevStopSettle)
#if !defined(XHCI_ISOBUDGET_TEST)
REST_STUB(HcdDmaStreamAlloc)
REST_STUB(HcdDmaStreamFree)
#endif
REST_STUB(HcdDmaStreamKeep)
REST_STUB(HcdEnumCycle)
REST_STUB(HcdEnumFailAlone)
REST_STUB(HcdHubClearTt)
REST_STUB(HcdHubPathPresent)
REST_STUB(HcdHubPortStatus)
REST_STUB(HcdIoDeferred)
REST_STUB(HcdIoPipeMarkAll)
REST_STUB(HcdIoPipePauseLocked)
REST_STUB(HcdIoPipeWaitCancelledFor)
REST_STUB(HcdIoRefillFlush)
REST_STUB(HcdIoRemoved)
REST_STUB(HcdIoTruncating)
REST_STUB(HcdIoWideStop)
REST_STUB(HcdStageStreamsClose)
REST_STUB(HcdStageStreamsOpen)
REST_STUB(XhciSuspCfgEnter)
REST_STUB(XhciSuspCfgExit)
REST_STUB(HcdSvcRequestResetWhy)
REST_STUB(HcdThreadCommandRaw)
REST_STUB(HcdThreadControlOutcome)
REST_STUB(HcdThreadReaddress)
REST_STUB(HcdThreadSameIdentity)
REST_STUB(HcdTolCycleResolve)
REST_STUB(HcdTolLocCharge)
REST_STUB(HcdTrace)
REST_STUB(HcdTraceCapture)
REST_STUB(HcdTraceLocked)
REST_STUB(RdcuSvcWakeWork)
REST_STUB(XhciIsoTimingGapLagNote)
REST_STUB(XhciQuirkOutcome)
REST_STUB(XhciReadPortsc)
#if !defined(XHCI_ISOBUDGET_TEST)
REST_STUB(XhciRingCapacity)
#endif
REST_STUB(XhciRingNextIndex)
REST_STUB(XhciRingNoOpAt)
REST_STUB(XhciRingRestart)
REST_STUB(XhciRingResyncOwed)
REST_STUB(XhciStreamAckFlags)
REST_STUB(XhciStreamAfterRestop)
REST_STUB(XhciStreamBigBytesPad)
REST_STUB(XhciStreamContextBuild)
REST_STUB(XhciStreamDebtReplaced)
REST_STUB(XhciStreamDebtSet)
REST_STUB(XhciStreamDoorbell)
REST_STUB(XhciStreamEndpointContext)
REST_STUB(XhciStreamFlagDecide)
REST_STUB(XhciStreamFlagSetsDebt)
REST_STUB(XhciStreamLayoutPad)
REST_STUB(XhciStreamLayoutPlacedPad)
REST_STUB(XhciStreamMayResend)
REST_STUB(XhciStreamReadBack)
REST_STUB(XhciStreamRecycleFailed)
REST_STUB(XhciStreamResendAfter)
REST_STUB(XhciStreamRingOffset)
REST_STUB(XhciStreamSetDequeueTrb)
REST_STUB(XhciStreamSurvivorDoorbell)
REST_STUB(XhciTrbResetEndpoint)
REST_STUB(XhciTrbSetTrDequeue)
REST_STUB(XhciTrbStopEndpoint)
REST_STUB(XhciWriteDoorbell)
REST_STUB(XhciXferCancelPlace)
REST_STUB(XhciXferIsoBlockBytes)
REST_STUB(XhciXferQueueRemove)
REST_STUB(XhciXferQueueRestart)
REST_STUB(XhciXferRetryClear)
REST_STUB(XhciXferRetryHeadIs)
REST_STUB(XhciXferRetryPending)
REST_STUB(XhciXferStopPosition)
REST_STUB(XhciCfgQueueRetryContended)
REST_STUB(hcdSysUnitsNow)

#if !defined(XHCI_ISOBUDGET_TEST)
REST_STUB(HcdIsoMaxRuns)
REST_STUB(hcdIsoRunBlockBytes)
REST_STUB(XhciStageIsoSharePacked)
REST_STUB(RdcuSvcDmaAlloc)
#endif
