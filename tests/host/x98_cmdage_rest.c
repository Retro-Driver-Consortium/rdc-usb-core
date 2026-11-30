/*
 * x98_cmdage_rest.c - counting stubs for the calls of the xHCI core's command engine (src/xhci/xhci_cmd.c)
 * that test_x98_cmdage.c does not drive: each counts a stray call and answers 0, and
 * the suite checks the count. A unit of its own, with no header: each stub
 * is an old-style definition taking whatever it is passed. Made from the
 * link's undefined names, less those the suite fakes.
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

REST_STUB(HcdSvcRequestResetPlaced)
REST_STUB(HcdSvcRequestResetWhy)
REST_STUB(HcdSvcWhyStageLocked)
REST_STUB(RdcuSvcAtomicAdd)
REST_STUB(XhciCmdTimerOlder)
REST_STUB(XhciLogAppendAddress)
REST_STUB(XhciMaskInterrupts)
REST_STUB(XhciRingClassifyEvent)
REST_STUB(XhciRingEnqueue)
REST_STUB(XhciRingIndexFromPA)
REST_STUB(XhciRingIsOutstanding)
REST_STUB(XhciRingNoOpAtType)
REST_STUB(XhciRingRetireTd)
REST_STUB(XhciRingSetDequeue)
REST_STUB(XhciRingStopAbandoned)
REST_STUB(XhciRingTrbPA)
REST_STUB(XhciRootHubRetireOperations)
REST_STUB(XhciSlotCommandAbortEnded)
REST_STUB(XhciSlotCommandEvent)
REST_STUB(XhciSlotCommandLost)
REST_STUB(XhciSlotCommandSlotFatal)
REST_STUB(XhciTimerArm)
REST_STUB(XhciTimerRungPublish)
REST_STUB(XhciTrbNoOpCommand)
REST_STUB(XhciWriteDoorbell)
REST_STUB(XhciXferCodeInfo)
