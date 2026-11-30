/*
 * xhci_msg4ctl.c - controller side of the mode-4 watchdog (record 0082).
 * Source: xHCI98 3.6.0.0 snapshot.
 */

#include "xhci_msg4ctl.h"
#include "xhci_ctl.h"
#include "xhci_hw.h"

/* Context: any; no lock taken, controller lock may be held. */
static ULONG xhciMsg4TolNow(PXHCI_CORE core)
{
    return *(volatile ULONG *)&core->Hc.Tol.Clock;
}

/* Context: exclusive start/connect work before delivery; no lock held
 * or taken. The second call is still before a look can be owed. */
VOID HcdMsg4JudgeFresh(PXHCI_CORE core)
{
    core->Msg4LookOwed = 0;
    core->Msg4Judge.Stranded = 0;
    core->Msg4Judge.Tripped = 0;
    XhciMsg4JudgeReset(&core->Msg4Judge, 0);
    core->Msg4JudgeGen++;
    core->Msg4JudgeEvents = core->Hc.EventsTotal;
}

/* Context: deferred/work; controller lock held, no lock taken. */
VOID HcdMsg4JudgeResetLocked(PXHCI_CORE core)
{
    XhciMsg4JudgeReset(&core->Msg4Judge, core->Hc.InterruptsClaimed);
    core->Msg4JudgeGen++;
    core->Msg4JudgeEvents = core->Hc.EventsTotal;
}

/* Context: deferred/work after live check; no lock held on entry.
 * Takes and releases the controller lock. */
VOID HcdMsg4JudgeRestart(PXHCI_CORE core)
{
    XHCI_LOCK_WORD saved;

    XhciControllerLockAcquire(&core->Hc, &saved);
    HcdMsg4JudgeResetLocked(core);
    XhciControllerLockRelease(&core->Hc, saved);
}

/* Context: work; no lock held on entry. Takes the controller lock. */
ULONG HcdMsg4StrandedCount(PXHCI_CORE core)
{
    XHCI_LOCK_WORD saved;
    ULONG count;

    XhciControllerLockAcquire(&core->Hc, &saved);
    count = core->Msg4Judge.Stranded;
    XhciControllerLockRelease(&core->Hc, saved);
    return count;
}

/* Context: work; no lock held on entry. The controller lock pairs the
 * test with the clear so a later stranded event still owes a look. */
ULONG HcdMsg4TakeLook(PXHCI_CORE core, ULONG due)
{
    XHCI_LOCK_WORD saved;
    ULONG look;

    XhciControllerLockAcquire(&core->Hc, &saved);
    look = (due || core->Msg4LookOwed) ? 1UL : 0UL;
    if (look) {
        core->Msg4LookOwed = 0;
    }
    XhciControllerLockRelease(&core->Hc, saved);
    return look;
}

/* Context: deferred/work; controller lock held, no lock taken. */
VOID HcdMsg4StrandedLocked(PXHCI_CORE core, PULONG lost)
{
    *lost = (XhciMsg4JudgeStranded(&core->Msg4Judge, xhciMsg4TolNow(core)) ==
             XHCI_MSG4_JUDGE_TRIP)
                ? 1UL
                : 0UL;
    core->Counters.Msg4Stranded = core->Msg4Judge.Stranded;
    core->Msg4LookOwed = 1;
    XhciLogNoteLocked(&core->Hc, "msg4.stranded", core->Msg4Judge.Stranded);
}

/* Context: deferred/work; controller lock held, no lock taken. */
VOID HcdMsg4DrainLocked(PXHCI_CORE core, PULONG lost)
{
    ULONG events;

    *lost = 0;
    events = core->Hc.EventsTotal - core->Msg4JudgeEvents;
    core->Msg4JudgeEvents = core->Hc.EventsTotal;
    if (!HcdMsg4WatchedLocked((struct _HCD_CONTROLLER *)core->Host)) {
        return;
    }
    XhciMsg4JudgeDrain(&core->Msg4Judge, events, core->Hc.InterruptsClaimed,
                      xhciMsg4TolNow(core));
}

/* Context: deferred/work; controller lock held, no lock taken. */
VOID HcdMsg4TickLocked(PXHCI_CORE core, PULONG lost)
{
    *lost = 0;
    if (!HcdMsg4WatchedLocked((struct _HCD_CONTROLLER *)core->Host)) {
        return;
    }
    if (XhciMsg4JudgeTick(&core->Msg4Judge, core->Hc.InterruptsClaimed,
                         xhciMsg4TolNow(core)) == XHCI_MSG4_JUDGE_TRIP) {
        *lost = 1;
        XhciLogNoteLocked(&core->Hc, "msg4.stranded.run", core->Msg4Judge.Run);
    }
}

/* Read back Bus Master Enable for the diagnostic. Failure here is not a
 * proof of silence. Context: work; no lock held across the PCI calls;
 * logging takes the controller lock. May wait. */
VOID HcdMsg4ClearBusMaster(PXHCI_CORE core)
{
    USHORT command;

    command = 0xFFFFU;
    if (XhciReadPciConfig(&core->Hc, XHCI_PCI_COMMAND, &command,
                          sizeof(USHORT)) != MP_STATUS_SUCCESS ||
        command == 0xFFFFU) {
        XhciLogNote(&core->Hc, "msg4.bme", 0xFFFFFFFFUL);
        return;
    }
    command = (USHORT)(command & ~XHCI_PCI_COMMAND_BME);
    (VOID)XhciWritePciConfig(&core->Hc, XHCI_PCI_COMMAND, &command,
                             sizeof(USHORT));
    command = 0xFFFFU;
    (VOID)XhciReadPciConfig(&core->Hc, XHCI_PCI_COMMAND, &command,
                            sizeof(USHORT));
    XhciLogNote(&core->Hc, "msg4.bme", (ULONG)command);
}

/* Context: work; no lock held or taken. PCI access may wait. */
ULONG XhciMsg4ConfigGone(PXHCI_CORE core)
{
    ULONG id;

    id = 0xFFFFFFFFUL;
    if (XhciReadPciConfig(&core->Hc, XHCI_PCI_VENDOR_DEVICE, &id,
                          sizeof(ULONG)) != MP_STATUS_SUCCESS) {
        return 0;
    }
    return (id == 0xFFFFFFFFUL) ? 1UL : 0UL;
}
