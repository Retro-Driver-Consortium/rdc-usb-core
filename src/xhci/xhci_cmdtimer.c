/*
 * xhci_cmdtimer.c - the command watchdog's order of arms, moved from the
 * bus driver's timer service (rdc-usb-windows's rdcu_hcd_svc.c,
 * hcdArmIsOlder) with the watchdog into the core's logical timers
 * (record 0034, its first step); and the one further wait after a
 * standstill of the machine (record 0125).
 */

#include "xhci.h"
#include "xhci_hw.h"
#include "xhci_timers.h"
#include "rdcuhost.h"
#include "xhci_core.h"

/*
 * Is an incoming context older than a pending one of the same callback? The
 * only caller arms with an XHCI_COMMAND_TIMEOUT, whose (Epoch, Generation,
 * Phase, Attempt) orders its arms: a command timeout's abort-arm, made after
 * the controller lock is dropped, can land after the next command's own
 * watchdog, and superseding that would leave the newer command unwatched.
 * Epoch and generation wrap, so they are ordered by signed difference. An
 * older arm is always a stale one: its callback could only count itself
 * stale. Context: any; the table lock held (XhciTimerArm). Pure.
 */
ULONG XhciCmdTimerOlder(const UCHAR *context, ULONG contextLength,
                        const UCHAR *heldContext, ULONG heldLength)
{
    XHCI_COMMAND_TIMEOUT incoming;
    XHCI_COMMAND_TIMEOUT held;
    PUCHAR in;
    PUCHAR out;
    ULONG i;

    if (contextLength != sizeof(XHCI_COMMAND_TIMEOUT) ||
        heldLength != sizeof(XHCI_COMMAND_TIMEOUT)) {
        return 0;
    }
    in = (PUCHAR)context;
    out = (PUCHAR)&incoming;
    for (i = 0; i < sizeof(XHCI_COMMAND_TIMEOUT); i++) {
        out[i] = in[i];
    }
    out = (PUCHAR)&held;
    for (i = 0; i < sizeof(XHCI_COMMAND_TIMEOUT); i++) {
        out[i] = heldContext[i];
    }
    if (incoming.Epoch != held.Epoch) {
        return ((LONG)(incoming.Epoch - held.Epoch) < 0) ? 1UL : 0UL;
    }
    if (incoming.Generation != held.Generation) {
        return ((LONG)(incoming.Generation - held.Generation) < 0) ? 1UL : 0UL;
    }
    if (incoming.Phase != held.Phase) {
        return (incoming.Phase < held.Phase) ? 1UL : 0UL;
    }
    return (incoming.Attempt < held.Attempt) ? 1UL : 0UL;
}

/* The time left, in ms, of the one further wait a command is given after a
 * standstill of the machine, 0 when none is due or it is over (design
 * record 0125): once while it waits and once while the watchdog's abort of
 * it does. due is the caller's own deadline, on the clock. The wait is begun
 * by whoever comes first, the watchdog or the work, XHCI_COMMAND_HELD_MS or
 * more after its own deadline or after the watchdog's armed one, and both
 * keep to it. Context: deferred or work; controller lock held. */
ULONG XhciCommandHeldLocked(PXHCI_EXTENSION ext, const XHCI_COMMAND_KEY *key,
                            ULONG due)
{
    PXHCI_CORE core = XhciCoreFromExt(ext);
    const XHCI_TIMER_RUNG *rung = &core->CmdRung;
    ULONG now = RdcuSvcClockMs();
    ULONG phase;
    ULONG armed;

    if (!XhciCommandKeyMatchesLocked(ext, key)) {
        return 0;
    }
    if (ext->CommandState == XHCI_CMD_STATE_PENDING) {
        phase = XHCI_CMD_PHASE_COMMAND;
    } else if (ext->CommandState == XHCI_CMD_STATE_ABORTING &&
               ext->CommandAbortOrigin == XHCI_ABORT_WATCHDOG) {
        phase = XHCI_CMD_PHASE_ABORT;
    } else {
        return 0;
    }
    if (core->CmdHeldEpoch != key->Epoch ||
        core->CmdHeldGeneration != key->Generation ||
        core->CmdHeldPhase != phase) {
        if (rung->Valid && rung->Epoch == key->Epoch &&
            rung->Generation == key->Generation && rung->Phase == phase) {
            armed = rung->Deadline;
        } else if (phase == XHCI_CMD_PHASE_ABORT) {
            /* The abort is written before its rung is armed and published. */
            armed = ext->CommandAbortAt + XHCI_COMMAND_ABORT_MS;
        } else {
            armed = due;
        }
        if ((LONG)(now - due) < (LONG)XHCI_COMMAND_HELD_MS &&
            (LONG)(now - armed) < (LONG)XHCI_COMMAND_HELD_MS) {
            return 0;
        }
        core->CmdHeldEpoch = key->Epoch;
        core->CmdHeldGeneration = key->Generation;
        core->CmdHeldPhase = phase;
        core->CmdHeldUntil = now + XHCI_COMMAND_HELD_MS;
    }
    return (LONG)(core->CmdHeldUntil - now) > 0 ? core->CmdHeldUntil - now : 0UL;
}
