/*
 * Real request policy with recording services; no application in TickWant.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include <string.h>
#include "xhci_core.h"
#ifdef XHCI_TICKCTL_SRC
#include XHCI_TICKCTL_SRC
#else
#include "../../src/xhci/xhci_tickctl.c"
#endif
static XHCI_CORE Core;
static ULONG Ctl, Poll, Want, Calls, Fail, Checks;
#define CHECK(x) do { Checks++; if (!(x)) { Fail++; printf("FAIL line %d\n", __LINE__); } } while (0)
/* The controller lock is held by the test's producer context. */
RDCU_TOKEN RdcuSvcPollLock(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&Core && Ctl && !Poll);
    Poll = 1;
    return 1;
}
void RdcuSvcPollUnlock(RDCU_HOST *host, RDCU_TOKEN word)
{
    CHECK(host == (RDCU_HOST *)&Core && Ctl && Poll && word == 1);
    Poll = 0;
}
void RdcuSvcTickWant(RDCU_HOST *host, RDCU_U32 us)
{
    CHECK(host == (RDCU_HOST *)&Core && Ctl && !Poll);
    Calls++;
    Want = us;
}
static void observer(void)
{
    ULONG ticket, old, serial, epoch, n;
    XHCI_TICK_CTL *t;
    t = &Core.Tick;
    XhciTickReset(&Core);
    Ctl = 1;
    CHECK(t->Phase == XHCI_POLL_TMR_RELEASED && !(t->Epoch & 1));
    XhciTickObserveLocked(&Core, 0, XhciTickEpoch(&Core), 1);
    XhciTickObserveLocked(&Core, 10000, XhciTickEpoch(&Core), 1);
    CHECK(Core.Counters.TmrObsReleasedCount == 1);
    ticket = XhciTickReportLocked(&Core, 0, 1, 0);
    CHECK(ticket && (t->Epoch & 1));
    CHECK(!XhciTickReportLocked(&Core, 0, 3, 0));
    CHECK(!XhciTickReportLocked(&Core, ticket, 4, 0));
    XhciTickObserveLocked(&Core, 20000, t->Epoch, 1);
    CHECK(!t->Obs.BaseValid && Core.Counters.TmrObsCrossed == 1);
    CHECK(XhciTickReportLocked(&Core, ticket, 2, 0) == ticket);
    CHECK(t->Phase == XHCI_POLL_TMR_HELD && !(t->Epoch & 1));
    CHECK(!XhciTickReportLocked(&Core, ticket, 2, 4));
    XhciTickObserveLocked(&Core, 30000, t->Epoch, 1);
    XhciTickObserveLocked(&Core, 130000, t->Epoch, 1);
    CHECK(Core.Counters.TmrObsHeldCount == 1 &&
          Core.Counters.TmrObsHeldSumMs == 10 &&
          Core.Counters.TmrObsHeldLate == 1);
    t->Obs.SumMs[XHCI_POLL_TMR_HELD] = 0xFFFFFFFEUL;
    XhciTickObserveLocked(&Core, 230000, t->Epoch, 1);
    CHECK(Core.Counters.TmrObsHeldSumMs == 0xFFFFFFFFUL);
    epoch = XhciTickEpoch(&Core);
    ticket = XhciTickReportLocked(&Core, 0, 3, 0);
    CHECK(XhciTickReportLocked(&Core, ticket, 4, 123) == ticket);
    CHECK(t->Actual100ns == 123 && t->Phase == XHCI_POLL_TMR_RELEASED);
    n = Core.Counters.TmrObsReleasedCount;
    XhciTickObserveLocked(&Core, 240000, epoch, 1);
    CHECK(!t->Obs.BaseValid && Core.Counters.TmrObsReleasedCount == n);
    XhciTickObserveLocked(&Core, 250000, t->Epoch, 1);
    XhciTickObserveLocked(&Core, 260000, t->Epoch, 2);
    CHECK(Core.Counters.TmrObsReleasedCount == n);
    XhciTickObserveLocked(&Core, 270000, t->Epoch, 50);
    XhciTickObserveLocked(&Core, 770000, t->Epoch, 50);
    CHECK(Core.Counters.TmrObsReleasedCount == n);
    ticket = XhciTickReportLocked(&Core, 0, 1, 0);
    old = ticket;
    serial = t->StartSerial;
    Ctl = 0;
    XhciTickReset(&Core);
    Ctl = 1;
    CHECK(t->StartSerial == serial + 1 && !t->Obs.BaseValid);
    CHECK(!XhciTickReportLocked(&Core, old, 2, 1));
    ticket = XhciTickReportLocked(&Core, 0, 1, 0);
    CHECK(ticket != old);
    CHECK(!XhciTickReportLocked(&Core, old, 2, 1));
    CHECK(XhciTickReportLocked(&Core, ticket, 2, 5) == ticket);
    CHECK(!XhciTickReportLocked(&Core, 0, 9, 0));
    CHECK(!XhciTickReportLocked(&Core, 0, 1, 1));
    t->LastTicket = 0xFFFFFFFEUL;
    ticket = XhciTickReportLocked(&Core, 0, 3, 0);
    CHECK(ticket == 0xFFFFFFFFUL);
    CHECK(XhciTickReportLocked(&Core, ticket, 4, 0) == ticket);
    CHECK(!XhciTickReportLocked(&Core, 0, 1, 0) && t->ObsDisabled);
    XhciTickObserveLocked(&Core, 900000, t->Epoch, 1);
    CHECK(!t->Obs.BaseValid);
    Ctl = 0;
    XhciTickReset(&Core);
    Ctl = 1;
    CHECK(!XhciTickReportLocked(&Core, 0, 3, 0));
    CHECK(t->ObsDisabled && t->LastTicket == 0xFFFFFFFFUL);
    Ctl = 0;
}

int main(void)
{
    ULONG gen, state, held, act, n;
    memset(&Core, 0, sizeof(Core));
    Core.Host = &Core;
    XhciTickReset(&Core);
    CHECK(!Core.Tick.Stop && !Core.Tick.Active && !Core.Tick.WantUs);
    Ctl = 1;
    Core.Counters.TmrSwitch = 1;
    Core.PollValues.ActiveMs = 3;
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_POLL;
    Core.Hc.PollService = 1;
    Core.Poll.Role = XHCI_POLL_ROLE_SERVE;
    XhciTickGrantLocked(&Core);
    CHECK(Want == 0);
    XhciTickActiveLocked(&Core, 7);
    CHECK(Want == 3000 && Core.Tick.Active == 1);
    CHECK(Core.Tick.Phase == XHCI_POLL_TMR_RELEASED &&
          Core.Tick.Epoch == 0);
    n = Calls;
    XhciTickActiveLocked(&Core, 1);
    CHECK(Calls == n);
    state = XHCI_POLL_TMR_RELEASED;
    held = 0;
    gen = Core.Tick.Generation;
    CHECK(XhciPollTmrStep(&state, &held, 1, gen) == XHCI_POLL_TMR_HOLD);
    XhciTickBoundaryLocked(&Core);
    CHECK(!Want && Core.Tick.Generation == gen + 1);
    XhciTickActiveLocked(&Core, 1);
    CHECK(Want == 3000);
    act = XhciPollTmrStep(&state, &held, 1, Core.Tick.Generation);
    CHECK(act == XHCI_POLL_TMR_RELEASE_FORCED);
    CHECK(XhciPollTmrStep(&state, &held, 1, Core.Tick.Generation) == XHCI_POLL_TMR_HOLD);
    Core.Poll.Role = XHCI_POLL_ROLE_WATCH;
    XhciTickReconcileLocked(&Core);
    CHECK(!Want);
    Core.Poll.Role = 0;
    XhciTickReconcileLocked(&Core);
    CHECK(!Want);
    Core.Poll.Role = XHCI_POLL_ROLE_SERVE;
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_LINE;
    XhciTickReconcileLocked(&Core);
    CHECK(!Want);
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_POLL;
    Core.Hc.PollService = 0;
    XhciTickReconcileLocked(&Core);
    CHECK(!Want);
    Core.Hc.PollService = 1;
    Core.Hc.Flags = XHCI_EXT_FLAG_SUSPENDED;
    XhciTickReconcileLocked(&Core);
    CHECK(!Want);
    Core.Hc.Flags = 0;
    Core.Counters.TmrSwitch = 0;
    XhciTickReconcileLocked(&Core);
    CHECK(!Want);
    Core.Counters.TmrSwitch = 1;
    XhciTickBarLocked(&Core);
    gen = Core.Tick.Generation;
    XhciTickBarLocked(&Core);
    CHECK(gen == Core.Tick.Generation && !Want);
    XhciTickGrantLocked(&Core);
    XhciTickActiveLocked(&Core, 1);
    CHECK(Want == 3000);
    XhciTickStopLocked(&Core);
    gen = Core.Tick.Generation;
    CHECK(!Want && Core.Tick.Stop && Core.Tick.Bar);
    XhciTickStopLocked(&Core);
    CHECK(gen == Core.Tick.Generation);
    XhciTickGrantLocked(&Core);
    XhciTickActiveLocked(&Core, 1);
    CHECK(!Want && Core.Tick.Stop);
    Ctl = 0;
    Core.Poll.State = XHCI_POLL_S_ARMED;
    XhciTickReset(&Core);
    CHECK(!Core.Tick.Stop && Core.Poll.State == XHCI_POLL_S_ARMED);
    observer();
    printf("test_xhci_tickctl: %lu checks, %lu failures\n", Checks, Fail);
    return Fail ? 1 : 0;
}
