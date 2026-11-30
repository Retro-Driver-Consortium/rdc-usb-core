/*
 * xhci_tickctl.c - finer-timer request policy, from the timer producers.
 * Actual application and its worker remain the host's (record 0076).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "xhci_core.h"
#include "xhci_ctl.h"
#include "xhci_tickctl.h"
#include "rdcuxhc.h"

/* Context: work, no lock held, before producers; previous worker joined. */
VOID XhciTickReset(PXHCI_CORE hc)
{
    hc->Tick.Stop = 0;
    hc->Tick.Bar = 0;
    hc->Tick.Active = 0;
    hc->Tick.Generation = 0;
    hc->Tick.WantUs = 0;
    hc->Tick.Epoch = 0;
    hc->Tick.Phase = XHCI_POLL_TMR_RELEASED;
    hc->Tick.StartSerial++;
    hc->Tick.PendingTicket = 0;
    hc->Tick.PendingEvent = 0;
    hc->Tick.Actual100ns = 0;
    XhciPollTmrObsReset(&hc->Tick.Obs);
}

/* Context: deferred or work, controller lock held, poll lock not held.
 * The role snapshot is read inside that lock, released before TickWant. */
VOID XhciTickReconcileLocked(PXHCI_CORE hc)
{
    RDCU_TOKEN p;
    ULONG role;
    ULONG want;

    p = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    role = hc->Poll.Role;
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, p);
    want = (hc->Counters.TmrSwitch && !hc->Tick.Stop && !hc->Tick.Bar &&
            hc->Tick.Active && hc->Hc.PollService &&
            hc->Hc.EventDelivery == XHCI_POLL_DELIVERY_POLL &&
            role == XHCI_POLL_ROLE_SERVE &&
            (hc->Hc.Flags & XHCI_EXT_FLAG_SUSPENDED) == 0)
               ? hc->PollValues.ActiveMs * 1000UL : 0;
    hc->Tick.WantUs = want;
    /* Also publish unchanged requests: the generation may have changed. */
    RdcuSvcTickWant((RDCU_HOST *)hc->Host, want);
}

/* Context: deferred or work, controller lock held, no poll lock. */
VOID XhciTickActiveLocked(PXHCI_CORE hc, ULONG active)
{
    active = active ? 1UL : 0UL;
    if (hc->Tick.Active != active) {
        hc->Tick.Active = active;
        XhciTickReconcileLocked(hc);
    }
}

/* Context: deferred or work, controller lock held, no poll lock. */
VOID XhciTickBoundaryLocked(PXHCI_CORE hc)
{
    hc->Tick.Active = 0;
    hc->Tick.Generation++;
    XhciTickReconcileLocked(hc);
}

/* Context: deferred or work, controller lock held, no poll lock. */
VOID XhciTickGrantLocked(PXHCI_CORE hc)
{
    hc->Tick.Bar = 0;
    XhciTickReconcileLocked(hc);
}

/* Context: deferred or work, controller lock held, no poll lock.
 * An early host bar already supplies the suspend's boundary. */
VOID XhciTickBarLocked(PXHCI_CORE hc)
{
    if (!hc->Tick.Bar) {
        hc->Tick.Bar = 1;
        XhciTickBoundaryLocked(hc);
    }
}

/* Context: deferred or work, controller lock held, no poll lock. */
VOID XhciTickStopLocked(PXHCI_CORE hc)
{
    if (!hc->Tick.Stop) {
        hc->Tick.Stop = 1;
        hc->Tick.Bar = 1;
        XhciTickBoundaryLocked(hc);
    }
}

/* Context: work, controller lock held, no poll lock; no service or wait.
 * Tickets outlive resets, so a preceding start can never finish this one. */
ULONG XhciTickReportLocked(PXHCI_CORE hc, ULONG ticket, ULONG event,
                           ULONG actual100ns)
{
    XHCI_TICK_CTL *t;
    t = &hc->Tick;
    if (event == RDCU_XHCI_TICK_BEGIN_HOLD ||
        event == RDCU_XHCI_TICK_BEGIN_RELEASE) {
        if (ticket || actual100ns || t->PendingTicket || t->ObsDisabled)
            return 0;
        if (t->LastTicket == 0xFFFFFFFFUL) {
            t->ObsDisabled = 1;
            t->Obs.BaseValid = 0;
            return 0;
        }
        t->PendingTicket = ++t->LastTicket;
        t->PendingEvent = event;
        t->Epoch++;
        return t->PendingTicket;
    }
    if ((event != RDCU_XHCI_TICK_END_HOLD &&
         event != RDCU_XHCI_TICK_END_RELEASE) || !ticket ||
        ticket != t->PendingTicket || event != t->PendingEvent + 1)
        return 0;
    t->Actual100ns = actual100ns;
    t->Phase = (event == RDCU_XHCI_TICK_END_HOLD)
                   ? XHCI_POLL_TMR_HELD : XHCI_POLL_TMR_RELEASED;
    t->PendingTicket = 0;
    t->PendingEvent = 0;
    t->Epoch++;
    return ticket;
}

/* Context: deferred, no lock held; must precede the timestamp read. */
ULONG XhciTickEpoch(PXHCI_CORE hc)
{
    return hc->Tick.Epoch;
}

/* Context: deferred, controller and poll locks held; no service or wait. */
VOID XhciTickObserveLocked(PXHCI_CORE hc, ULONG now, ULONG epoch,
                           ULONG armedMs)
{
    XHCI_TICK_CTL *t;
    t = &hc->Tick;
    if (t->ObsDisabled) {
        t->Obs.BaseValid = 0;
        return;
    }
    XhciPollTmrObserve(&t->Obs, now, epoch, t->Epoch, t->Phase,
                       armedMs, t->StartSerial);
    hc->Counters.TmrObsCrossed = t->Obs.Crossed;
    hc->Counters.TmrObsReleasedCount =
        t->Obs.Count[XHCI_POLL_TMR_RELEASED];
    hc->Counters.TmrObsReleasedSumMs =
        t->Obs.SumMs[XHCI_POLL_TMR_RELEASED];
    hc->Counters.TmrObsReleasedLate = t->Obs.Late[XHCI_POLL_TMR_RELEASED];
    hc->Counters.TmrObsHeldCount = t->Obs.Count[XHCI_POLL_TMR_HELD];
    hc->Counters.TmrObsHeldSumMs = t->Obs.SumMs[XHCI_POLL_TMR_HELD];
    hc->Counters.TmrObsHeldLate = t->Obs.Late[XHCI_POLL_TMR_HELD];
}
