/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 * Per-attempt counter initialization and mirror, record 0082. */
#include "xhci_core.h"
#include "xhci_counters.h"
#include "xhci_hw.h"
#include "xhci_quirkctl.h"
#include "xhci_cntrace.h"

/* Exclusive attempted-start work; no contract lock held or taken.
 * Poll, snapshot and lifecycle entries are excluded; never waits. */
VOID HcdCountersStartBegin(PXHCI_CORE core)
{
    PUCHAR p;
    ULONG i;

    p = (PUCHAR)&core->Counters;
    for (i = 0; i < sizeof(XHCIHC_COUNTERS); i++) {
        p[i] = 0;
    }
    core->Counters.HciVersions = 0xFFFFFFFFUL;
    core->Counters.HciAccept096Value = 0xFFFFFFFFUL;
    core->Counters.HciVersionPolicy = 0xFFFFFFFFUL;
    core->AttemptPrepared = 1;
}

/* Serialized controller work, no contract lock on entry. Takes controller
 * then timer, releases both before diagnostic traces; never waits. */
VOID XhciCountersPoll(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->Counters.FatalStatus = hc->Hc.FatalStatusDetected;
    hc->Counters.InterruptMaskFailures = hc->Hc.InterruptMaskFailures;
    /* An HCRST that retires a moved line and host proofs update the source. */
    hc->Counters.LineRetireState = hc->Hc.LineRetireState;
    /* Publish timer lateness under the table lock, inside controller. */
    XhciTimersPublish(&hc->Timers, hc->Counters.TimerLateMax,
                      hc->Counters.TimerLate);
    HcdQuirkPublishLocked(&hc->Hc, &hc->Counters);
    /* Occupancy comes from the array; the running total may differ. */
    hc->Counters.PoolRingsInUse =
        XHCI_MAX_POOL_RINGS - XhciPoolFree(&hc->Hc.RingPool);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
#ifdef XHCI_DBG_TRACE
    hcdCountersTrace(&hc->Counters);
    /* Unlocked scalar observations after publication, diagnostic only. */
    XHCI_DBG_VALUE_CHANGED("iso pages built", hc->IsoPagesBuilt);
    XHCI_DBG_VALUE_CHANGED("iso pages refused - budget",
                           hc->IsoPagesRefusedBudget);
    XHCI_DBG_VALUE_CHANGED("iso pages refused - memory",
                           hc->IsoPagesRefusedMemory);
    XHCI_DBG_VALUE_CHANGED("iso pages retired", hc->IsoPagesRetiredCount);
    XHCI_DBG_VALUE_CHANGED("iso budget counted", hc->IsoCapOut + hc->IsoOptionalOut);
    XHCI_DBG_VALUE_CHANGED("iso page largest request TRBs",
                           hc->IsoPageLargestTrbs);
    XHCI_DBG_VALUE_CHANGED("iso page largest request packets",
                           hc->IsoPageLargestPackets);
    XHCI_DBG_VALUE_CHANGED("iso BEI TDs", hc->IsoBeiTds);
#endif
}
