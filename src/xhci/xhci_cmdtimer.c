/*
 * xhci_cmdtimer.c - the command watchdog's order of arms, moved from the
 * bus driver's timer service (rdc-usb-windows's rdcu_hcd_svc.c,
 * hcdArmIsOlder) with the watchdog into the core's logical timers
 * (record 0034, its first step).
 */

#include "xhci.h"
#include "xhci_hw.h"
#include "xhci_timers.h"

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
