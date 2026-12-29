/*
 * xhci_enumctl.c - the enumeration's command and endpoint 0 layer (record
 * 0050, section 5, pair 2), moved from the bus driver's
 * enumeration (rdc-usb-windows's rdcu_hcd_enum.c): a command's issue and
 * its waits, the admission of a left command, the device record's
 * allocation and free, the slot's disable, endpoint 0's state, reset,
 * withdrawal and retirement, Address Device and Evaluate Context, and the
 * thread's synchronous control transfer. Its waits are the contract's
 * (RdcuSvcEventWait, RdcuSvcSleep) and its local timers deadlines on the
 * contract's clock (XHCI_DEADLINE, xhci_core.h); its calls to the host are
 * the interim seam's, declared in xhci_enumctl.h. Since record 0050's
 * pair 4 also the rest of the enumeration, moved from the same file: the
 * root ports and the machine's driver, the holds of a USB 3 device on its
 * companion, the serial and text reads, tolerance, the resume keep, the
 * subtree's teardown and the device's departure, the left commands'
 * settlement, the settle of the first answer, and the service pass with
 * the entries the host calls. The host keeps the system time
 * (HcdEnumSettleClock) and the walk of a device's PDOs
 * (RdcuSvcDevClientState).
 *
 * Context: work, the controller's thread, except where a function says
 * otherwise.
 */

#include "xhci_enumctl.h"
#include "xhci_suspctl.h"
#include "xhci_botctl.h"
#include "xhci_hubctl.h"
#include "xhci_sshubctl.h"
#include "xhci_cfgctl.h"
#include "xhci_hw.h"
#include "hcd_svc.h"
#include "xhci_xfer.h"
#include "xhci_enum.h"
#include "xhci_xport.h"
#include "xhci_dbg.h"
#include "xhci_reset.h"
#include "xhci_staging.h"
#include "xhci_xferio.h"
#include "xhci_quirkctl.h"
#include "xhci_timers.h"
#include "xhci_poller.h"
#include "xhci_retry.h"
#include "xhci_retryctl.h"

#define HCD_DEBOUNCE_MS        100UL
/* Passes a root port's PORTSC may read all ones - at its inspection, or at
 * a pending hold's reads - before the controller is handed to recovery:
 * about five seconds at the thread's 100 ms tick; a bus policy number. */
#define HCD_PORT_UNREADABLE_PASSES 50UL
#define HCD_HOLD_UNREADABLE_PASSES HCD_PORT_UNREADABLE_PASSES
#define HCD_RESET_WAIT_MS      500UL
/* A warm reset is LFPS for tReset, 80 to 120 ms (USB 3.2 Table 6-30, USB
 * 3.2 p.100; verified), then Rx.Detect and link training (7.4.2, p.158); a
 * hub gives one up after 100 to 200 ms in Rx.Detect (tTimeForResetError,
 * Table 10-19, p.460). Twice the hot reset's wait covers both, and is this
 * driver's margin, not a specification number. */
#define HCD_WARM_RESET_WAIT_MS 1000UL
#define HCD_RESET_RECOVERY_MS  10UL

/* The bound of the wait's second phase, the abort ladder's own worst case
 * after the watchdog (the abort written, at most three abort intervals)
 * plus a second's margin - a detector of a ladder that never ran, never a
 * competing timeout - and below the health poll's backstop. */
#define HCD_COMMAND_VERDICT_MS (HCD_COMMAND_ABORT_WINDOW_MS + 1000UL)
/* The nominal order, for every timeout T (the first phase is T): the
 * waiter gives up at T + the verdict, after the ladder's nominal worst
 * case, T + 3 abort intervals, and before the backstop, T + 3 abort
 * intervals + its margin. Nominal only: the ladder re-arms each interval
 * from when its callback ran, so delayed callbacks add up; so past the
 * nominal end the waiter waits on while the ladder's published rung still
 * moves, up to the absolute bound (rdc-usb-windows's issue 0012, closed). */
XHCI_C_ASSERT(verdict_outlasts_the_abort_ladder,
              HCD_COMMAND_VERDICT_MS >
                  (XHCI_COMMAND_ABORT_WAITS + 1UL) * XHCI_COMMAND_ABORT_MS);
XHCI_C_ASSERT(verdict_below_the_command_age,
              HCD_COMMAND_VERDICT_MS <
                  (XHCI_COMMAND_ABORT_WAITS + 1UL) * XHCI_COMMAND_ABORT_MS +
                      XHCI_COMMAND_AGE_MARGIN_MS);
/* The wait for a command, and the busy episode's deadline: the latched
 * command timeout (rdc-usb-core record 0033), 5,000 ms unless set.
 * Thread only (the controller thread's waits), at PASSIVE_LEVEL; no lock
 * held or needed: the core latched the value at the start, before any
 * command, and it is stable for that start. */
static ULONG hcdCommandWaitMs(PXHCI_CORE hc)
{
    return XhciCommandTimeoutMs(&hc->Hc);
}
#define HCD_TRANSFER_WAIT_MS   5000UL
#define HCD_POLL_STEP_MS       10UL
/* Looks at a hub port whose GET_STATUS failed, in a row, before its look is no
 * longer owed: a bus policy number. */
#define HCD_HUB_LOOK_TRIES     3UL
/* A warm reset read still in progress: the passes after which, whatever the
 * clock says, it is the controller's failure, and the mark that its recovery
 * has been asked for. */
#define HCD_LINK_RECOVERY_PASSES 600UL
#define HCD_LINK_RECOVERY_FAILED 0xFFFFFFFFUL
/* The slice the thread's own control transfer waits on its wake event
 * between looks at its one deadline and at a cycle mark: the deadline is a
 * word read against the clock, which the event wait does not watch, so a
 * timeout is taken at most this late; a wake ends a slice at once. */
#define HCD_WAIT_SLICE_MS      100UL

#define HCD_DESC_DEVICE        1
#define HCD_DESC_CONFIGURATION 2
#define HCD_DESC_BOS           15

/* No RtlCopyBytes: the DDK spells it as memcpy, an import no row admits. */
static VOID hcdCopy(PUCHAR to, const UCHAR *from, ULONG bytes)
{
    ULONG i;

    for (i = 0; i < bytes; i++) {
        to[i] = from[i];
    }
}

/* ----------------------------------------------------------------------- */
/* Waits                                                                    */
/* ----------------------------------------------------------------------- */

static ULONG hcdWaitEvent(PXHCI_CORE hc, RDCU_EVENT *event,
                          ULONG milliseconds)
{
    return RdcuSvcEventWait((RDCU_HOST *)hc->Host, event, milliseconds) ==
           RDCU_WAIT_SIGNALLED;
}

/* ----------------------------------------------------------------------- */
/* Commands                                                                 */
/* ----------------------------------------------------------------------- */

/* The enumeration stops for the pass once the controller has failed or a
 * timed-out transfer may still DMA into the scratch: the recovery that
 * follows invalidates every slot, and the thread rescans from there. */
static ULONG hcdHalted(PXHCI_CORE hc)
{
    return hc->Hc.ControllerFailed || hc->ScratchTainted;
}

/*
 * The waiter's marks cleared in the same controller-lock hold that reads
 * the command engine idle, and only then. The completion and loss paths
 * publish the marks under that lock, and an idle engine has no command left
 * to complete or lose, so whatever the waiter sees after the submit is its
 * own command's: a loss published between a clear outside the lock and the
 * submit - an earlier command's abort ending - would otherwise be taken for
 * the new command's. An invalidation in between is the controller's
 * failure or stop, which the submit then refuses. The abort mark is the
 * waiter's too, cleared with the others (XhciCmdAbortClear), so an earlier
 * command's clean abort is never this one's verdict; and `routes`, when
 * given, takes the routes' bits in the same hold. Returns whether the
 * engine read idle. Thread only.
 */
static ULONG hcdCommandArm(PXHCI_CORE hc, PULONG routes)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG idle;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    idle = (hc->Hc.CommandState == XHCI_CMD_STATE_IDLE) ? 1UL : 0UL;
    if (idle) {
        RdcuSvcEventReset((RDCU_HOST *)hc->Host, &hc->CmdDoneEvent);
        hc->CmdDoneLost = 0;
        hc->CmdDonePA = 0;
        XhciCmdAbortClear(&hc->CmdAbort);
    }
    if (routes != NULL) {
        *routes = hc->CmdWaitLeave;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return idle;
}

/*
 * The engine answered XHCI_CMD_BUSY (as at the boot-time no-slot
 * refusal), so an earlier command is outstanding or an abort is in
 * progress - the start's asynchronous No Op, whose completion
 * on the E7250 came with no interrupt and which the backstop cannot drain
 * while this thread waits here. A drain is asked for (HcdCommandDrain, only
 * when an event stands), a completion waited for a slice at a time, and the
 * engine looked at again, under one deadline of the command timeout for the
 * whole episode; the command is submitted again only once the engine reads
 * idle under the controller lock, and never once the controller has failed
 * or the start generation has moved (XhciEnumBusyStep). The idle read is
 * hcdCommandArm's, which clears the waiter's marks in the same hold, so
 * only this command's own TRB counts afterwards. Returns the last submit's
 * answer; *trbPA its TRB, *submitAt the clock read just before it
 * (RdcuSvcClockMs). Thread only. It drains; it does not decide that a line
 * is dead, which is the dead-line rule's (xhci_poller.c).
 */
static ULONG hcdCommandBusy(PXHCI_CORE hc, const XHCI_TRB *trb,
                            PULONG trbPA, PULONG submitAt)
{
    XHCI_DEADLINE deadline;
    ULONG answer;
    ULONG expired;
    ULONG idle;
    ULONG gen;
    ULONG looks;
    ULONG step;
    ULONG routes;

    hc->EnumCommandsBusy++;
    gen = hc->TolStartGen;
#if defined(XHCI_FLAVOUR_QEMU)
    /* The test aid has done its work: this episode's own completion is
     * drained as ever. */
    XhciTestStartRelease(hc);
#endif
    XhciWaitArm(&deadline, hcdCommandWaitMs(hc), XHCI_ENUM_BUSY_SLICE_MS);
    answer = XHCI_CMD_BUSY;
    looks = 0;
    for (;;) {
        expired = XhciWaitSpent(&deadline, "cmd.busy.poll.cap");
        idle = hcdCommandArm(hc, &routes);
        looks++;
        if (hc->IsolationApplies && routes != 0) {
            /* A route's bit; nothing of this command was placed, so it is
             * refused and owes nothing. */
            break;
        }
        step = XhciEnumBusyStep(hcdHalted(hc), hc->TolStartGen != gen,
                                expired, idle);
        if (step == XHCI_ENUM_BUSY_STOP) {
            break;
        }
        if (step == XHCI_ENUM_BUSY_SUBMIT) {
            *trbPA = 0;
            *submitAt = RdcuSvcClockMs();
            answer = XhciCommandSubmit(&hc->Hc, trb, trbPA,
                                       XHCI_ARM_UNLOCKED);
            if (answer != XHCI_CMD_BUSY) {
                break;
            }
        }
        (VOID)HcdCommandDrain(hc->Host);
        (VOID)hcdWaitEvent(hc, &hc->CmdDoneEvent, XHCI_ENUM_BUSY_SLICE_MS);
    }
    XhciDeadlineStop(&deadline);
    if (answer == XHCI_CMD_OK) {
        hc->EnumCommandsBusyCleared++;
    }
    XhciLogNote(&hc->Hc, "enum.cmd.busy.end",
                XhciEnumNoteBusy(XHCI_TRB_GET_TYPE(trb->Control), answer,
                                 looks));
    return answer;
}

/*
 * The dead line under delivery mode 1: the backstop once ran on this
 * thread and could not drain while the thread waited for a completion of
 * its own, so on a line that delivers nothing - mode 1, which never moves
 * to polling, or mode 0 before its move - a command's or an EP0 transfer's
 * completion stood undrained until the wait expired and the controller was
 * reset. The backstop is now the tolerance clock's deferred routine's
 * (HcdCtlBackstopTick) and drains such a completion within its interval;
 * this drain stays because it is quicker, at each slice rather than after
 * the interval. Between the slices of such a wait the thread asks for a drain
 * itself: only when an event stands at the dequeue and the drain is
 * admitted (HcdDrainPending), and only at tolerance 1; at 0 nothing
 * but the ISR and the poller drains, as before. On a working line the
 * ISR's drain has normally taken the event before a slice ends, and an
 * extra queued drain finds the ring empty. Counts the drains queued (not
 * the events they took): enum.wait.drains. Thread only.
 */
static VOID hcdThreadWaitDrain(PXHCI_CORE hc)
{
    if (hc->Hc.Tol.Stats.Tolerance != 0 && HcdDrainPending(hc->Host)) {
        hc->EnumWaitDrains++;
    }
}

/*
 * The wait for a submitted command's completion event, the command timeout,
 * a slice at a time, a drain asked for between slices (hcdThreadWaitDrain).
 * A deadline found passed is followed by one more zero-time look at the
 * event, so a completion signalled before the deadline is never taken for a
 * timeout because the thread ran late. Returns whether the event was
 * signalled. Thread only.
 */
static ULONG hcdCommandWaitDone(PXHCI_CORE hc)
{
    XHCI_DEADLINE deadline;
    ULONG done;

    XhciWaitArm(&deadline, hcdCommandWaitMs(hc), XHCI_ENUM_BUSY_SLICE_MS);
    done = 0;
    for (;;) {
        if (hcdWaitEvent(hc, &hc->CmdDoneEvent, XHCI_ENUM_BUSY_SLICE_MS)) {
            done = 1;
            break;
        }
        if (XhciWaitSpent(&deadline, "cmd.done.poll.cap")) {
            done = hcdWaitEvent(hc, &hc->CmdDoneEvent, 0);
            break;
        }
        hcdThreadWaitDrain(hc);
    }
    XhciDeadlineStop(&deadline);
    return done;
}

/* ----------------------------------------------------------------------- */
/* A left command's debt                                                   */
/* ----------------------------------------------------------------------- */

#define HCD_ADMIT_NO        0UL     /* refused: HCD_CMD_LEFT                */
#define HCD_ADMIT_YES       1UL
#define HCD_ADMIT_HELD      2UL     /* an Enable Slot while it is held: 0   */

/*
 * Whether a command may be submitted under the controller's debt, read
 * under the controller lock. An ordinary submission (`settle` 0) only with
 * no debt; the settlement's own (hcdCmdSettle, `settle` 1) only in
 * SETTLING, and only the command the list's head admits - a Disable Slot of
 * its slot, or for an owed record a Stop Endpoint of it as well
 * (XhciTolLeftAdmit). An Enable Slot is refused while CmdEnableHeld, until
 * an HCRST or a start. Thread only.
 */
static ULONG hcdLeftAdmit(PXHCI_CORE hc, const XHCI_TRB *trb,
                          ULONG settle)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG type;
    ULONG slot;
    ULONG onList;
    ULONG admit;
    PXHCI_LEFT_ENTRY e;

    type = XHCI_TRB_GET_TYPE(trb->Control);
    slot = XHCI_TRB_GET_SLOT_ID(trb->Control);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    onList = 0;
    if (settle && hc->Left.Owed == XHCI_LEFT_SETTLING &&
        hc->Left.Head < hc->Left.Count) {
        e = &hc->Left.List[hc->Left.Head];
        if (slot == e->Slot &&
            (type == XHCI_TRB_TYPE_DISABLE_SLOT ||
             (type == XHCI_TRB_TYPE_STOP_EP &&
              e->Kind == XHCI_LEFT_ENTRY_RECORD))) {
            onList = 1;
        }
    }
    admit = XhciTolLeftAdmit(hc->Left.Owed, settle, onList)
                ? HCD_ADMIT_YES
                : HCD_ADMIT_NO;
    if (admit == HCD_ADMIT_YES && type == XHCI_TRB_TYPE_ENABLE_SLOT &&
        hc->Left.EnableHeld) {
        admit = HCD_ADMIT_HELD;
    }
    if (admit == HCD_ADMIT_NO) {
        hc->CmdLeftRefused++;
    } else if (admit == HCD_ADMIT_HELD) {
        hc->CmdEnableRefused++;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return admit;
}

/*
 * An ordinary command refused at admission because a left command's debt
 * stands. Nothing of it was submitted, but the device its slot names may
 * already have been changed for it - a pipe paused for a Reset Endpoint -
 * and no reset its caller requests goes out before the debt clears. So the
 * device is marked (AdmitRefused, XhciTolAdmitMarks: the first refused type
 * kept, noted cmd.left.admit once), which freezes it and gives it the left
 * command's ownership: its caller's hcdCfgFault fails it alone, and
 * hcdMarkedService does once the debt has cleared if no caller did. The
 * left command's own device is marked already (CmdLeft). A refused Stop
 * Endpoint outside the teardown owes the reset whichever caller issued it
 * (XhciTolAdmitOwesReset): deferred here, with the device's place, and
 * requested as the debt clears. Thread only.
 */
static VOID hcdAdmitRefusedMark(PXHCI_CORE hc, const XHCI_TRB *trb)
{
    PHCD_USB_DEVICE dev;
    XHCI_RESET_REC at;
    XHCI_LOCK_WORD oldIrql;
    ULONG type;
    ULONG slot;

    type = XHCI_TRB_GET_TYPE(trb->Control);
    slot = XHCI_TRB_GET_SLOT_ID(trb->Control);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    dev = (slot != 0 && slot <= XHCI_MAX_SLOTS) ? hc->SlotDevice[slot]
                                                : NULL;
    if (XhciTolAdmitMarks(type, dev != NULL ? 1UL : 0UL) &&
        dev->AdmitRefused == 0) {
        dev->AdmitRefused = type;
        XhciLogNoteLocked(&hc->Hc, "cmd.left.admit",
                          (type << 24) | ((slot & 0xFFUL) << 16) |
                              (XHCI_TRB_GET_EP_ID(trb->Control) << 8));
    }
    if (XhciTolAdmitOwesReset(type, dev != NULL ? 1UL : 0UL,
                              hc->CmdTeardown != 0 ? 1UL : 0UL)) {
        HcdSvcWhyPlaceLocked(&hc->Hc, slot, &at);
        if (XhciLeftDebtDefer(&hc->Left, XHCI_WHY_CMD_KEPT, type, &at)) {
            hc->Hc.Tol.Stats.ResetLeftSuppressed++;
        }
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/* Context: deferred or work; controller lock released. */
ULONG HcdEnumLeftInputOk(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG ok;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    ok = XhciTolLeftInputOk(hc->Left.Owed);
    if (hc->InputHeldSlot != 0) {
        ok = 0;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return ok;
}

static ULONG hcdCommandEx(PXHCI_CORE hc, const XHCI_TRB *trb,
                          PULONG control, ULONG settle);

/*
 * The failed device is frozen: whether `trb` names the slot of a device one
 * of whose marks is set and is not the teardown's own Stop Endpoint or
 * Disable Slot (XhciTolFrozenAdmits: issued inside the teardown's scope,
 * CmdTeardown, or by the settlement, `settle`; never another caller's Stop
 * of the same type). Such a command is refused before it is built and
 * answered 25, so every caller's row owns it as an aborted one; nothing of
 * it reached the controller. The marks are set only where the new handling
 * applies. Thread only.
 */
static ULONG hcdFrozenRefuses(PXHCI_CORE hc, const XHCI_TRB *trb,
                              ULONG settle)
{
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;
    ULONG type;
    ULONG slot;
    ULONG refused;

    type = XHCI_TRB_GET_TYPE(trb->Control);
    slot = XHCI_TRB_GET_SLOT_ID(trb->Control);
    if (slot == 0 || slot > XHCI_MAX_SLOTS ||
        type == XHCI_TRB_TYPE_ENABLE_SLOT ||
        XhciTolFrozenAdmits(type, (settle || hc->CmdTeardown != 0) ? 1UL
                                                                  : 0UL)) {
        return 0;
    }
    refused = 0;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    dev = hc->SlotDevice[slot];
    if (dev != NULL && HCD_DEV_FROZEN(dev)) {
        hc->CmdFrozenRefused++;
        refused = 1;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return refused;
}

/* Context: work; controller lock released. */
VOID HcdEnumLeaveRaise(PXHCI_CORE hc, ULONG bit)
{
    XHCI_LOCK_WORD oldIrql;

#if defined(XHCI_FLAVOUR_QEMU)
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    XhciTestRouteRaiseLocked(hc, bit);
    if (!hc->IsolationApplies) {
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return;
    }
#else
    if (!hc->IsolationApplies) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
#endif
    hc->CmdWaitLeave |= bit;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->CmdDoneEvent);
}

/* Context: work; controller lock released. */
VOID HcdEnumLeaveClear(PXHCI_CORE hc, ULONG bit)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
#if defined(XHCI_FLAVOUR_QEMU)
    if (XhciTestRouteClearLocked(hc, bit))
#endif
    {
        hc->CmdWaitLeave &= ~bit;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/* Context: work; controller lock held. A joined abort keeps its original
 * deadline, even when the command completion cleared the live TRB address. */
static ULONG hcdCommandAbortEndLocked(PXHCI_EXTENSION ext,
                                       const XHCI_COMMAND_KEY *key,
                                       ULONG note, ULONG now)
{
    if (xhciCommandAbortRungLocked(ext, key, XHCI_ABORT_WAITER)) {
        XhciLogNoteLocked(ext, "cmd.wait.abort", note);
    }
    if (ext->CommandAbortOrigin != 0) {
        ext->CommandWaitWindow = 1;
        return ext->CommandAbortAt + HCD_COMMAND_ABORT_WINDOW_MS;
    }
    return now;
}

/* Context: work; controller lock held. Preserve the place across the
 * unlocked reset handoff. */
static VOID hcdCommandClaimLocked(PXHCI_EXTENSION ext,
                                   const XHCI_COMMAND_KEY *key,
                                   ULONG reason, ULONG slot, ULONG type,
                                   ULONG isolated, XHCI_COMMAND_RESET *claim)
{
    claim->Key = *key;
    claim->Reason = reason;
    claim->Extra = type;
    claim->Isolated = isolated;
    HcdSvcWhyPlaceLocked(ext, slot, &claim->Place);
}

/* Context: work; controller lock released before drains and sliced waits. */
static VOID hcdCommandWaitSlice(PXHCI_CORE hc, ULONG end)
{
    ULONG slice;

    hcdThreadWaitDrain(hc);
    slice = XhciTimerWaitSlice(RdcuSvcClockMs(), end, XHCI_ENUM_BUSY_SLICE_MS);
    if (slice != 0) {
        (VOID)hcdWaitEvent(hc, &hc->CmdDoneEvent, slice);
    }
}

/* Context: work; controller lock released on entry. The initial phases use
 * the watchdog's rung and the submission bound. Every no-verdict look then
 * starts or joins one bounded abort window on the host clock. */
static ULONG hcdCommandWaitIsolated(PXHCI_CORE hc, const XHCI_TRB *trb,
                                    const XHCI_COMMAND_KEY *key,
                                    ULONG submitAt, PULONG control,
                                    ULONG strictOn, HCD_STRICT_SNAP *strict,
                                    ULONG settle)
{
    PXHCI_EXTENSION ext;
    PHCD_USB_DEVICE dev;
    XHCI_RESET_REC at;
    XHCI_COMMAND_RESET claim;
    XHCI_DEADLINE phase1;
    XHCI_DEADLINE phase2;
    XHCI_DEADLINE abortWait;
    XHCI_LOCK_WORD oldIrql;
    ULONG verdict;
    ULONG phase;
    ULONG expired;
    ULONG nominal;
    ULONG extended;
    ULONG code;
    ULONG proposed;
    ULONG request;
    ULONG bound;
    ULONG held;
    ULONG due;
    ULONG end;
    ULONG now;
    ULONG how;
    ULONG type;
    ULONG slot;
    ULONG note;

    ext = &hc->Hc;
    type = XHCI_TRB_GET_TYPE(trb->Control);
    slot = XHCI_TRB_GET_SLOT_ID(trb->Control);
    note = (type << 24) | ((slot & 0xFFUL) << 16) |
           (XHCI_TRB_GET_EP_ID(trb->Control) << 8);
    bound = submitAt + XhciCommandAgeMs(ext);
    end = bound;
    extended = 0;
    XhciWaitArm(&phase1, hcdCommandWaitMs(hc), XHCI_ENUM_BUSY_SLICE_MS);
    phase = 1;
    code = 0;
    how = 0;
    proposed = 0;
    for (;;) {
        /* Clear before looking at the marks so that a later update wakes
         * the wait below. */
        RdcuSvcEventReset((RDCU_HOST *)hc->Host, &hc->CmdDoneEvent);
        XhciControllerLockAcquire(ext, &oldIrql);
        now = RdcuSvcClockMs();
        if (phase == 1 &&
            (hc->CmdDoneLost || XhciWaitSpent(&phase1, "cmd.phase1.poll.cap"))) {
            phase = 2;
            hc->CmdVerdictWaits++;
            XhciWaitArm(&phase2, HCD_COMMAND_VERDICT_MS,
                        XHCI_ENUM_BUSY_SLICE_MS);
        }
        held = 0;
        if (phase == 3) {
            /* A watchdog's abort joined here keeps its own further wait. */
            if ((LONG)(now - end) >= 0 &&
                (held = XhciCommandHeldLocked(ext, key, end)) != 0) {
                end = now + held;
            }
            expired = (LONG)(now - end) >= 0 ||
                      XhciWaitPollsSpent(&abortWait, "cmd.abort.poll.cap");
        } else {
            nominal = phase == 2 && XhciDeadlineDue(&phase2);
            expired = XhciTimerWaitGiveUp(&hc->CmdRung, key->Epoch,
                                          key->Generation, now, bound, nominal,
                                          XHCI_COMMAND_ABORT_MS);
            /* The deadline that ended the wait: the nominal one, unless a
             * live rung put it off until the bound. */
            due = nominal && !XhciTimerRungMoving(&hc->CmdRung, key->Epoch,
                                  key->Generation, now,
                                  XHCI_COMMAND_ABORT_MS) ? phase2.Due : bound;
            if (expired && ext->CommandState == XHCI_CMD_STATE_PENDING &&
                (held = XhciCommandHeldLocked(ext, key, due)) != 0) {
                expired = 0;
            }
            end = held != 0 ? now + held : bound;
            if (phase == 2 && !expired) {
                expired = XhciWaitPollsSpent(&phase2, "cmd.verdict.poll.cap");
            }
            if (nominal && !expired && !extended) {
                extended = 1;
                XhciLogNoteLocked(ext, "cmd.wait.ladder", note);
            }
        }
        verdict = XhciTolWaitVerdict(
            hc->CmdDonePA == key->PA,
            XhciCmdAbortMatches(&hc->CmdAbort, key->PA, key->Generation),
            ext->ControllerFailed,
            !XhciCommandKeyMatchesLocked(ext, key) ||
                !XhciCommandRecoveryOpenLocked(ext),
            hc->CmdWaitLeave != 0, expired);
        request = 0;
        dev = NULL;
        if (slot != 0 && slot <= XHCI_MAX_SLOTS &&
            type != XHCI_TRB_TYPE_ENABLE_SLOT) {
            dev = hc->SlotDevice[slot];
        }
        if (verdict == XHCI_WAIT_OWN) {
            code = hc->CmdDoneCode;
            *control = hc->CmdDoneControl;
        } else if (verdict == XHCI_WAIT_ABORTED) {
            how = hc->CmdAbort.How;
            if (XhciTolAbortKeepsReset(type)) {
                request = XHCI_WHY_CMD_KEPT;
            } else if (dev != NULL) {
                dev->AbortVerdict = type;
            }
        } else if (verdict == XHCI_WAIT_LEFT) {
            /* A settlement command's leave keeps the debt it settles. */
            HcdSvcWhyPlaceLocked(ext, dev != NULL ? slot : 0UL, &at);
            if (XhciLeftDebtLeave(&hc->Left, settle, type, slot, key->PA,
                                  key->Generation, dev != NULL ? 1UL : 0UL,
                                  hc->CmdDoneLost, &at) == XHCI_LEFT_TOOK_OWED &&
                dev != NULL) {
                dev->CmdLeft = type;
            }
            how = hc->CmdWaitLeave;
        } else if (verdict == XHCI_WAIT_NO_VERDICT) {
            if (phase != 3) {
                phase = 3;
                end = hcdCommandAbortEndLocked(ext, key, note, now);
                XhciWaitArm(&abortWait, HCD_COMMAND_ABORT_WINDOW_MS,
                            XHCI_ENUM_BUSY_SLICE_MS);
                verdict = XHCI_WAIT_WAIT;
            } else {
                request = XHCI_WHY_CMD_NO_VERDICT;
            }
        }
        if (request != 0) {
            hcdCommandClaimLocked(ext, key, request, slot, type, 1, &claim);
        }
        XhciControllerLockRelease(ext, oldIrql);
        if (request != 0) {
            /* A route leave can be raised during the handoff and cleared
             * by the next look. Never repeat the same proposal. */
            if ((proposed & (1UL << verdict)) != 0) {
                verdict = XHCI_WAIT_LOST;
                break;
            }
            proposed |= 1UL << verdict;
            if (!HcdSvcRequestCommandReset(ext, &claim)) {
                continue;
            }
            if (verdict == XHCI_WAIT_ABORTED && dev != NULL) {
                XhciControllerLockAcquire(ext, &oldIrql);
                if (XhciCommandKeyMatchesLocked(ext, key) &&
                    hc->SlotDevice[slot] == dev) {
                    dev->AbortVerdict = type;
                }
                XhciControllerLockRelease(ext, oldIrql);
            }
        }
        if (verdict != XHCI_WAIT_WAIT) {
            break;
        }
        hcdCommandWaitSlice(hc, end);
    }
    XhciDeadlineStop(&phase1);

    switch (verdict) {
    case XHCI_WAIT_OWN:
        if (strictOn) {
            HcdStrictAfter(&hc->Strict, strict, code, *control);
        }
        return code;
    case XHCI_WAIT_ABORTED:
        hc->EnumCommandsAborted++;
        XhciLogNote(ext, "cmd.aborted", note | (how & 0xFFUL));
        return XHCI_CC_COMMAND_ABORTED;
    case XHCI_WAIT_LEFT:
        hc->CmdWaitLefts++;
        XhciLogNote(ext, "cmd.left", note | (how & 0xFFUL));
        return HCD_CMD_LEFT;
    case XHCI_WAIT_NO_VERDICT:
        hc->EnumCommandsTimedOut++;
        hc->Counters.CommandsGivenUp++;
        XhciLogNote(ext, "cmd.givenup", note);
        return 0;
    default:
        return 0;
    }
}

/* Context: work; controller lock released on entry. The initial wait
 * ends at the first silent timeout, or after four rounds with wakes.
 * A live COMMAND rung has priority through its fixed grace period. */
static ULONG hcdCommandWaitOrdinary(PXHCI_CORE hc, const XHCI_TRB *trb,
                                    const XHCI_COMMAND_KEY *key, PULONG control,
                                    ULONG strictOn, HCD_STRICT_SNAP *strict)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    XHCI_COMMAND_RESET claim;
    XHCI_DEADLINE recovery;
    ULONG rounds;
    ULONG initial;
    ULONG aborting;
    ULONG end;
    ULONG now;
    ULONG code;
    ULONG type;
    ULONG slot;
    ULONG note;
    ULONG reset;
    ULONG proposed;
    ULONG moving;
    ULONG held;
    ULONG due;

    ext = &hc->Hc;
    type = XHCI_TRB_GET_TYPE(trb->Control);
    slot = XHCI_TRB_GET_SLOT_ID(trb->Control);
    note = (type << 24) | (slot << 16) | (XHCI_TRB_GET_EP_ID(trb->Control) << 8);
    rounds = 0;
    initial = 1;
    aborting = 0;
    proposed = 0;
    end = 0;
    due = RdcuSvcClockMs() + hcdCommandWaitMs(hc);
    XhciWaitArm(&recovery, XhciCommandAgeMs(ext), XHCI_ENUM_BUSY_SLICE_MS);
    for (;;) {
        RdcuSvcEventReset((RDCU_HOST *)hc->Host, &hc->CmdDoneEvent);
        XhciControllerLockAcquire(ext, &oldIrql);
        if (hc->CmdDonePA == key->PA) {
            code = hc->CmdDoneCode;
            *control = hc->CmdDoneControl;
            XhciControllerLockRelease(ext, oldIrql);
            if (strictOn) {
                HcdStrictAfter(&hc->Strict, strict, code, *control);
            }
            return code;
        }
        if (!XhciCommandKeyMatchesLocked(ext, key) ||
            !XhciCommandRecoveryOpenLocked(ext)) {
            XhciControllerLockRelease(ext, oldIrql);
            return 0;
        }
        if (proposed) {
            /* The final locked look found no completion after refusal. */
            XhciControllerLockRelease(ext, oldIrql);
            return 0;
        }
        /* A loss of this lifetime leaves the command's effects unknown.
         * Invalidation also signals loss, but changes the command key. */
        reset = hc->CmdDoneLost != 0;
        if (!reset && initial && rounds < 4) {
            XhciControllerLockRelease(ext, oldIrql);
            rounds++;
            initial = hcdCommandWaitDone(hc);
            continue;
        }
        now = RdcuSvcClockMs();
        if (!reset && !aborting) {
            moving = ext->CommandState == XHCI_CMD_STATE_PENDING &&
                hc->CmdRung.Phase == XHCI_CMD_PHASE_COMMAND &&
                XhciTimerRungMoving(&hc->CmdRung, key->Epoch, key->Generation,
                                    now, XHCI_COMMAND_ABORT_MS);
            /* An abort already begun is joined, and has its wait below. */
            held = moving || ext->CommandState != XHCI_CMD_STATE_PENDING ? 0 :
                       XhciCommandHeldLocked(ext, key, due);
            if ((moving || held != 0) &&
                !XhciWaitPollsSpent(&recovery, "cmd.recovery.poll.cap")) {
                end = moving ? hc->CmdRung.Deadline + XHCI_COMMAND_ABORT_MS + 1UL :
                               now + held;
            } else {
                aborting = 1;
                end = hcdCommandAbortEndLocked(ext, key, note, now);
                XhciWaitArm(&recovery, HCD_COMMAND_ABORT_WINDOW_MS,
                            XHCI_ENUM_BUSY_SLICE_MS);
            }
        }
        if (!reset && aborting && (LONG)(now - end) >= 0 &&
            (held = XhciCommandHeldLocked(ext, key, end)) != 0) {
            /* A watchdog's abort joined here keeps its own further wait. */
            end = now + held;
        }
        if (reset || (aborting && ((LONG)(now - end) >= 0 ||
            XhciWaitPollsSpent(&recovery, "cmd.recovery.abort.poll.cap")))) {
            hcdCommandClaimLocked(ext, key, XHCI_WHY_CMD_NO_VERDICT,
                                   slot, type, 0, &claim);
            XhciControllerLockRelease(ext, oldIrql);
            proposed = 1;
            if (!HcdSvcRequestCommandReset(ext, &claim)) {
                continue;
            }
            hc->EnumCommandsTimedOut++;
            hc->Counters.CommandsGivenUp++;
            XhciLogNote(ext, "cmd.givenup", note);
            return 0;
        }
        XhciControllerLockRelease(ext, oldIrql);
        hcdCommandWaitSlice(hc, end);
    }
}

/*
 * The settlement's own entry ("The settlement state"): the controller thread's
 * settlement pass alone calls it, and only in SETTLING; it submits through the
 * same engine path as any command, and admits only the command at the head of
 * the settlement's list. Thread only.
 */
static ULONG hcdCmdSettle(PXHCI_CORE hc, const XHCI_TRB *trb,
                          PULONG control)
{
    return hcdCommandEx(hc, trb, control, 1);
}

/*
 * Submit one command and wait for its own completion. Returns the completion
 * code, or 0 when it never completed (lost, refused or timed out); *control
 * receives the Command Completion Event's DW3. A busy engine is waited out
 * first (hcdCommandBusy).
 *
 * A completion counts only when its TRB is the one this submit placed
 * (CmdDonePA, from hcd_dev.c): a completion of an earlier command, the
 * start's No Op among them, can land between the clear and the submit.
 * The event is cleared
 * before the address is read, so a completion arriving in between still
 * leaves it signalled. A command that never answers is the controller's
 * failure: the reset is requested, and the recovery's invalidation settles
 * whatever the command owned.
 *
 * Under a left command's debt nothing is submitted
 * (HCD_CMD_LEFT), but for the settlement's own entry (`settle`,
 * hcdCmdSettle); an Enable Slot while CmdEnableHeld answers 0 with no
 * request (the reset that set it is the controller's already).
 */
static ULONG hcdCommandEx(PXHCI_CORE hc, const XHCI_TRB *trb,
                          PULONG control, ULONG settle)
{
    ULONG trbPA;
    ULONG answer;
    XHCI_COMMAND_KEY key;
    XHCI_LOCK_WORD oldIrql;
    ULONG admit;
    ULONG submitAt;
    HCD_STRICT_SNAP strict;
    ULONG strictOn;

    *control = 0;
    if (hcdHalted(hc)) {
        return 0;
    }
    if (hcdFrozenRefuses(hc, trb, settle)) {
        return XHCI_CC_COMMAND_ABORTED;
    }
    admit = hcdLeftAdmit(hc, trb, settle);
    if (admit != HCD_ADMIT_YES &&
        XHCI_TRB_GET_TYPE(trb->Control) == XHCI_TRB_TYPE_ENABLE_SLOT) {
        /* An Enable Slot refused before anything went out - the debt's or
         * the hold's - answers a value of its own, so the enumeration
         * defers rather than fails; it marks nothing (XhciTolAdmitMarks). */
        return HCD_CMD_NOT_ADMITTED;
    }
    if (admit == HCD_ADMIT_NO) {
        if (!settle) {
            hcdAdmitRefusedMark(hc, trb);
        }
        return HCD_CMD_LEFT;
    }
    if (admit == HCD_ADMIT_HELD) {
        return 0;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* A command to an endpoint the injection answers for is completed by
     * it, never sent. */
    if (XhciTestCommand(hc, trb, control, &answer)) {
        return answer;
    }
    /* The test build's hang faults: marked; withheld at its own doorbell. */
    XhciTestHangCommand(hc, trb);
#endif
    /* Read before the doorbell: the completion rewrites the contexts. */
    strictOn = hc->StrictOn;
    if (strictOn) {
        HcdStrictBefore(&hc->Strict, trb, &strict);
    }
    trbPA = 0;
    answer = XHCI_CMD_BUSY;
    submitAt = RdcuSvcClockMs();
    if (hcdCommandArm(hc, NULL)) {
        submitAt = RdcuSvcClockMs();
        answer = XhciCommandSubmit(&hc->Hc, trb, &trbPA, XHCI_ARM_UNLOCKED);
    }
    if (answer == XHCI_CMD_BUSY) {
        answer = hcdCommandBusy(hc, trb, &trbPA, &submitAt);
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* The test build's hang faults: whatever the submit answered, the mark
     * ends. */
    XhciTestHangSubmitted(hc);
#endif
    if (answer != XHCI_CMD_OK) {
        hc->EnumCommandsRefused++;
        return 0;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    key = hc->Hc.CommandKey;
    key.PA = trbPA;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (hc->IsolationApplies || hc->StreamsOpenAlone) {
        return hcdCommandWaitIsolated(hc, trb, &key, submitAt, control,
                                      strictOn, &strict, settle);
    }
    return hcdCommandWaitOrdinary(hc, trb, &key, control, strictOn, &strict);
}

/* Every ordinary command. Thread only. */
static ULONG hcdCommand(PXHCI_CORE hc, const XHCI_TRB *trb,
                        PULONG control)
{
    return hcdCommandEx(hc, trb, control, 0);
}

/* Context: powered work; no lock held. Probe recovery commands are
 * issued only to an idle command ring and do not ask for a reset on
 * expiration. The command engine retains its own outstanding record. */
ULONG HcdBotProbeCommand(PXHCI_CORE hc, const XHCI_TRB *trb, ULONG limit)
{
    HCD_STRICT_SNAP strict;
    XHCI_DEADLINE budget;
    XHCI_LOCK_WORD oldIrql;
    ULONG trbPa;
    ULONG started;
    ULONG elapsed;
    ULONG code;
    ULONG control;
    ULONG lost;

    if (!limit || hcdHalted(hc) || !hcdCommandArm(hc, NULL) ||
        hcdLeftAdmit(hc, trb, 0) != HCD_ADMIT_YES) {
        return 0;
    }
    if (hc->StrictOn) {
        HcdStrictBefore(&hc->Strict, trb, &strict);
    }
    started = RdcuSvcClockMs();
    XhciWaitArm(&budget, limit, 5UL);
    if (XhciCommandSubmit(&hc->Hc, trb, &trbPa, XHCI_ARM_UNLOCKED) != XHCI_CMD_OK) {
        return 0;
    }
    for (;;) {
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        code = hc->CmdDonePA == trbPa ? hc->CmdDoneCode : 0;
        control = hc->CmdDoneControl;
        lost = hc->CmdDoneLost || hc->Hc.ControllerFailed;
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (code) {
            if (hc->StrictOn) {
                HcdStrictAfter(&hc->Strict, &strict, code, control);
            }
            return code == XHCI_CC_SUCCESS;
        }
        elapsed = RdcuSvcClockMs() - started;
        if (lost || elapsed >= limit ||
            XhciWaitPollsSpent(&budget, "cmd.budget.poll.cap")) {
            return 0;
        }
        hcdThreadWaitDrain(hc);
        elapsed = RdcuSvcClockMs() - started;
        if (elapsed >= limit ||
            RdcuSvcSleep((RDCU_HOST *)hc->Host,
                limit - elapsed < 5UL ? limit - elapsed : 5UL) != RDCU_WAIT_ELAPSED) {
            return 0;
        }
    }
}

/* A command from the thread for the configuration code (hcd_cfg.c), the
 * suspend machine, the hubs and the qemu flavour's injection. On QEMU's
 * xHCI a Stop or Reset Endpoint that succeeded is followed, before it
 * returns, by the stream resync (HcdCfgQemuStreamResync decides whether the
 * endpoint has streams and is held) - once, by the outermost call: the
 * injection's command hook sends a command it lets through by a nested
 * call. Not for the injection's own commands, whose verdict reads the
 * Stream Context as QEMU left it; the injection resyncs once it has read it
 * (xhciTestBulkStop). The command's own completion and control are
 * returned, except after a resync that could not finish: it has requested
 * the controller reset, as hcdCommand does for a command that never
 * completes, and the answer is the same 0 - no usable completion - which
 * every caller already contains. Thread only. */
ULONG HcdThreadCommand(PXHCI_CORE hc, const XHCI_TRB *trb,
                       PULONG control)
{
    ULONG code;
    ULONG type;
    ULONG own;

    hc->ThreadCommandDepth++;
    code = hcdCommand(hc, trb, control);
    hc->ThreadCommandDepth--;
#if defined(XHCI_FLAVOUR_QEMU)
    own = hc->TestEngine.OwnCmd;
#else
    own = 0;
#endif
    type = XHCI_TRB_GET_TYPE(trb->Control);
    if (hc->QemuStreamQuirk && hc->ThreadCommandDepth == 0 && !own &&
        code == XHCI_CC_SUCCESS &&
        (type == XHCI_TRB_TYPE_STOP_EP || type == XHCI_TRB_TYPE_RESET_EP) &&
        HcdCfgQemuStreamResync(hc, XHCI_TRB_GET_SLOT_ID(trb->Control),
                               XHCI_TRB_GET_EP_ID(trb->Control)) ==
            HCD_RESYNC_FAILED) {
        return 0;
    }
    return code;
}

/* The same command with no resync: the resync's own Stop Endpoint and Set
 * TR Dequeue commands (hcd_cfg.c). In the qemu flavour they are the
 * injection's own as well, so its command hook lets them through without
 * reading them as the driver's - a resync inside the injection's own stop
 * must not end the withholding it is still carrying out. Thread only. */
ULONG HcdThreadCommandRaw(PXHCI_CORE hc, const XHCI_TRB *trb,
                          PULONG control)
{
    ULONG code;
#if defined(XHCI_FLAVOUR_QEMU)
    ULONG own;

    own = hc->TestEngine.OwnCmd;
    hc->TestEngine.OwnCmd = 1;
#endif
    hc->ThreadCommandDepth++;
    code = hcdCommand(hc, trb, control);
    hc->ThreadCommandDepth--;
#if defined(XHCI_FLAVOUR_QEMU)
    hc->TestEngine.OwnCmd = own;
#endif
    return code;
}

/* ----------------------------------------------------------------------- */
/* Device records                                                           */
/* ----------------------------------------------------------------------- */

static PHCD_USB_DEVICE hcdDeviceNew(PXHCI_CORE hc, PHCD_PORT port,
                                    ULONG slotId, ULONG speed)
{
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;
    PUCHAR p;
    ULONG bytes;
    ULONG i;

    bytes = (ULONG)sizeof(HCD_USB_DEVICE) + HcdDeviceHostBytes();
    dev = (PHCD_USB_DEVICE)RdcuSvcMemAlloc(bytes);
    if (dev == NULL) {
        return NULL;
    }
    p = (PUCHAR)dev;
    for (i = 0; i < bytes; i++) {
        p[i] = 0;
    }
    dev->Host = (struct _HCD_DEVICE_HOST *)(dev + 1);
    dev->Controller = (struct _HCD_CONTROLLER *)hc->Host;
    dev->Port = (port->Hub != NULL && port->Hub->Device != NULL)
                    ? port->Hub->Device->Port
                    : port->PortId;
    dev->Location = port->PortId;
    dev->SlotId = slotId;
    dev->Speed = speed;
    XhciSuspDeviceInit(dev, port);
    XhciXferQueueInit(&dev->Ep0Queue);
    HcdIoPipeInitEp0(dev);
    /* The default pipe's staging, before the record is published; a device
     * that cannot have it is not enumerated. */
    if (HcdStagePipeOpen(hc, &dev->Ep0Pipe) != XHCI_USBD_STATUS_SUCCESS) {
        XhciMemFree(dev);
        return NULL;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->SlotDevice[slotId] = dev;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return dev;
}

/* The record leaves the slot table under the controller lock, so the event
 * DPC, which matches EP0 events through SlotDevice[] (hcd_dev.c), never holds
 * a record being freed. Context: work, controller lock not held. */
static VOID hcdDeviceFree(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG kept;

    if (dev == NULL) {
        return;
    }
    /* Its slot is the controller's no longer, nor the abandoned TD that
     * held the scratch (the cycle's abandon). */
    if (dev->SlotId != 0 && hc->ScratchHeld == dev->SlotId) {
        hc->ScratchHeld = 0;
    }
    /* Its URBs first: the slot is disabled or HCRST has taken it, so the
     * engine's queue can be drained and every IRP completed (hcd_io.c). */
    kept = !HcdIoDeviceGone(hc->Host, dev);
    if (!kept) {
        HcdCfgDeviceGone(hc, dev);
    }
    if (dev->SlotId != 0 && dev->SlotId <= XHCI_MAX_SLOTS) {
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        if (hc->SlotDevice[dev->SlotId] == dev) {
            hc->Hc.EndpointDoorbells[dev->SlotId] = 0;
            hc->SlotDevice[dev->SlotId] = NULL;
        }
        XhciControllerLockRelease(&hc->Hc, oldIrql);
    }
    if (kept) {
        /* URBs still pending against a controller that may still DMA:
         * the record and its pipes stay allocated for good. */
        hc->DevicesKept++;
        return;
    }
    /* Its URBs are complete, so no TD names the default
     * pipe's staging; freed, or kept with the rest while the controller
     * may still be mastering (HcdDmaStreamFree). */
    HcdStagePipeClose(hc, &dev->Ep0Pipe);
    XhciMemFree(dev->Config);
    XhciMemFree(dev->Bos);
    XhciMemFree(dev->Selected);
    XhciMemFree(dev);
}

/* Disable Slot for a slot id. Returns 1 when the controller confirmed it; on
 * any other outcome the reset is requested, since only the HCRST still
 * proves the slot's contexts and rings out of the controller's hands -
 * but for a left command's debt, which submitted
 * nothing: HCD_DISABLE_LEFT, no request. */
#define HCD_DISABLE_LEFT    2UL

/*
 * The bookkeeping of every Disable Slot the controller confirmed, whoever
 * issued it - the ordinary teardown's (hcdDisableSlotId) and the
 * settlement's of an owed record or a left Enable Slot's slot
 * (hcdLeftSettleRecord, hcdLeftSettleSlot). An input context held for this
 * slot's aborted re-address is out of the controller's hands now, so both
 * input builders may build again (XhciTolInputHeldAfter). Thread only.
 */
static VOID hcdSlotDisabled(PXHCI_CORE hc, ULONG slotId)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG held;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    held = hc->InputHeldSlot;
    hc->InputHeldSlot = XhciTolInputHeldAfter(held, slotId);
    if (held != 0 && hc->InputHeldSlot == 0) {
        XhciLogNoteLocked(&hc->Hc, "cfg.input.released", slotId);
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/* A record whose Disable Slot the controller confirmed (hcdSlotDisabled
 * done): its DCBAA entry cleared and the record freed, its URBs completed
 * with it (hcdDeviceFree). The ordinary teardown's and the settlement's
 * alike. Thread only. */
static VOID hcdRecordGiveBack(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PXHCI_EXTENSION ext;
    volatile ULONG *dcbaa;

    ext = &hc->Hc;
    dcbaa = XhciCommonAt(ext, ext->Layout.DcbaaOffset + dev->SlotId * 8UL);
    dcbaa[0] = 0;
    dcbaa[1] = 0;
    hcdDeviceFree(hc, dev);
}

static ULONG hcdDisableSlotId(PXHCI_CORE hc, ULONG slotId)
{
    XHCI_TRB trb;
    ULONG control;
    ULONG code;

    code = 0;
    if (XhciTrbDisableSlot(&trb, slotId) == XHCI_RING_OK) {
        hc->CmdTeardown++;
        code = hcdCommand(hc, &trb, &control);
        hc->CmdTeardown--;
    }
    if (code == XHCI_CC_SUCCESS) {
        hcdSlotDisabled(hc, slotId);
        return 1;
    }
    if (code == HCD_CMD_LEFT) {
        return HCD_DISABLE_LEFT;
    }
    hc->EnumDisableFailures++;
    HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_DISABLE_SLOT, slotId, 0, 0);
    return 0;
}

/*
 * Give a slot back: Disable Slot, then its DCBAA entry cleared and its
 * record freed. A Disable Slot the controller did not confirm leaves the
 * record quarantined instead - off the port, still in SlotDevice[], its
 * DCBAA entry and EP0 ring untouched - until the recovery the failure
 * requested invalidates every slot and the thread frees it. One that met
 * a left command's debt is quarantined the same way but owed (a root hub
 * removed while a command is left): no reset, and the settlement pass
 * disables it.
 */
static VOID hcdDisableRecord(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PXHCI_EXTENSION ext;
    ULONG slotId;
    ULONG done;

    ext = &hc->Hc;
    slotId = dev->SlotId;
    done = hcdDisableSlotId(hc, slotId);
    if (done == HCD_DISABLE_LEFT) {
        dev->Abandoned = 0;
        dev->OwedQuarantine = 1;
        XhciLogNote(ext, "cmd.left.owed", slotId);
        return;
    }
    if (!done) {
        dev->Abandoned = 0;
        if (dev->Ep0Abandoned) {
            /* Nothing took the abandoned TD back: the scratch stays out of
             * use until the recovery the failure asked for. */
            hc->ScratchTainted = 1;
        }
        return;
    }
    hcdRecordGiveBack(hc, dev);
}

/* How a device leaves (hcdSubtreeGo). */
#define HCD_GO_UNPLUG   0UL     /* slots live, powered: endpoints stopped,
                                 * URBs completed, then Disable Slot      */
#define HCD_GO_TAKEN    1UL     /* HCRST took every slot: no command      */
#define HCD_GO_DETACH   2UL     /* the root hub leaves: every machine back
                                 * to Empty, the slot disabled when
                                 * powered and left Abandoned otherwise   */

static ULONG hcdSubtreeGo(PXHCI_CORE hc, PHCD_PORT p, ULONG how,
                          ULONG powered);
static ULONG hcdCycleResolve(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
static VOID hcdDeferDropLocked(PXHCI_CORE hc, PHCD_PORT p);
static VOID hcdDeferTake(PXHCI_CORE hc, PHCD_PORT p);

/* An endpoint's state as the controller keeps it in the output Device
 * Context (xHCI 6.2.3, EP State); Disabled when the slot has no context. */
static ULONG hcdEpState(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG dci)
{
    ULONG offset;

    if (XhciEndpointContextOffset(&hc->Hc.Layout, dev->SlotId, dci,
                                  &offset) != XHCI_LAYOUT_OK) {
        return XHCI_EP_STATE_DISABLED;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* The test build: Halted or Error, as the injection answers it. */
    return XhciTestEpState(hc, dev->SlotId, dci,
                         XHCI_EP_GET_STATE(XhciCommonAt(&hc->Hc, offset)[0]));
#else
    return XHCI_EP_GET_STATE(XhciCommonAt(&hc->Hc, offset)[0]);
#endif
}

static ULONG hcdEp0State(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    return hcdEpState(hc, dev, 1);
}

/*
 * EP0 needed recovery on a URB's control transfer (hcd_dev.c set
 * Ep0Halted): repositioned by the state the controller left it in, since
 * not every failure halts it - a TRB Error leaves it in Error (xHCI 4.8.3),
 * and Reset Endpoint anywhere but Halted is a Context State Error (4.6.8):
 *
 *   Halted          Reset Endpoint with TSP 0, then Set TR Dequeue;
 *   Error, Stopped  Set TR Dequeue alone;
 *   Running         Stop Endpoint, then by the state that leaves;
 *   Disabled        no command - the slot is disabled, its record on the
 *                   way out; EP0 stays paused and 0 is returned with no
 *                   reset requested.
 *
 * Set TR Dequeue goes to where the transfer engine already moved the
 * software dequeue - the next TD's head, or the enqueue position -
 * mandatory for a control endpoint after a reset (4.6.8), and the doorbell
 * again if transfers are waiting. A device clears a control endpoint's
 * stall itself at the next SETUP, so no CLEAR_FEATURE is owed (USB 2.0
 * section 8.5.3.4; xhci_pipe.c, XhciPipeResetSteps). Returns 0 when a
 * command failed (EP0 then stays paused and the controller reset is
 * requested) or EP0 is Disabled. Thread only, powered.
 */
/*
 * A Reset Endpoint or Set TR Dequeue of EP0's recovery answered 25
 * or left (`type` its TRB type, `part` EP0_RECOVERY's extra) - removed,
 * never continued: the device fails alone, a published one cycled once,
 * one with no PDO failing its step (cause UNANSWERED); EP0 stays paused
 * and no doorbell is rung. A hub keeps the reset.
 * Thread only, powered.
 */
static VOID hcdEp0Removed(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          ULONG type, ULONG part)
{
    if (dev->Hub != NULL) {
        HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_EP0_RECOVERY, dev->SlotId, 0,
                              part);
        return;
    }
    (VOID)HcdEnumFailAlone(hc, dev, HCD_ALONE_COMMAND, type);
    if (dev->Presented != 0 && dev->PdoGroup != 0 && dev->Location != 0 &&
        dev->Location <= HCD_PORT_COUNT &&
        hc->Ports[dev->Location - 1].Device == dev) {
        HcdCfgCycleAlone(hc, dev);
    }
}

static ULONG hcdResetEp0(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_TRB trb;
    XHCI_LOCK_WORD oldIrql;
    ULONG control;
    ULONG code;
    ULONG state;
    ULONG pa;
    ULONG dcs;
    ULONG waiting;

    if (HCD_DEV_FROZEN(dev)) {
        /* The failed device is frozen: no recovery command for it - its EP0
         * stays as it is for its teardown, which stops what runs before the
         * Disable Slot. */
        return 0;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    dev->Ep0Halted = 0;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    hc->Ep0Resets++;
    /* EP0's pipe paused for the commands: a URB's doorbell meanwhile would
     * run on the endpoint being repositioned. */
    HcdIoPipePause(hc, &dev->Ep0Pipe);
    state = hcdEp0State(hc, dev);
    if (state == XHCI_EP_STATE_RUNNING) {
        code = 0;
        if (XhciTrbStopEndpoint(&trb, dev->SlotId, 1, 0) == XHCI_RING_OK) {
            code = hcdCommand(hc, &trb, &control);
        }
        /* A Context State Error: it halted or stopped meanwhile, which the
         * state read again tells. */
        if (code != XHCI_CC_SUCCESS && code != XHCI_CC_CONTEXT_STATE_ERROR) {
            HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_EP0_RECOVERY, dev->SlotId,
                                  0, 1);
            return 0;
        }
        state = hcdEp0State(hc, dev);
    }
    if (state == XHCI_EP_STATE_DISABLED) {
        /* No doorbell may reach a disabled context: EP0 stays paused, and
         * the record's freeing completes what waits on it. */
        XHCI_DBG_VALUE("hcd: EP0 recovery skipped, disabled, slot",
                       dev->SlotId);
        return 0;
    }
    if (state == XHCI_EP_STATE_HALTED) {
        code = 0;
        if (XhciTrbResetEndpoint(&trb, dev->SlotId, 1, 0) == XHCI_RING_OK) {
            code = hcdCommand(hc, &trb, &control);
        }
        if (XhciTolCmdVerdict(code)) {
            hcdEp0Removed(hc, dev, XHCI_TRB_TYPE_RESET_EP, 2);
            return 0;
        }
        if (code != XHCI_CC_SUCCESS) {
            HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_EP0_RECOVERY,
                                  dev->SlotId, 0, 2);
            return 0;
        }
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    pa = XhciRingDequeuePA(&dev->Ep0);
    dcs = XhciRingDequeueCycle(&dev->Ep0);
    waiting = dev->Ep0Queue.Count != 0;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    code = 0;
    if (XhciTrbSetTrDequeue(&trb, dev->SlotId, 1, pa, dcs) == XHCI_RING_OK) {
        code = hcdCommand(hc, &trb, &control);
    }
    if (XhciTolCmdVerdict(code)) {
        hcdEp0Removed(hc, dev, XHCI_TRB_TYPE_SET_TR_DEQUEUE, 3);
        return 0;
    }
    if (code != XHCI_CC_SUCCESS) {
        /* EP0 stays paused until the reset the failure asked for
         * invalidates the device. */
        HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_EP0_RECOVERY, dev->SlotId, 0,
                              3);
        return 0;
    }
    if (state == XHCI_EP_STATE_HALTED) {
        /* Before the doorbell: behind a TT, the halted control transfer
         * may still sit in the TT's buffer (xHCI 4.6.8 p.116). */
        HcdHubClearTt(hc, dev, 0, XHCI_HUB_TT_EP_CONTROL, 0);
    }
    /* Not for a device being torn down: its freeze set Gone under this
     * lock. */
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (waiting && !dev->Gone && !HCD_DEV_FROZEN(dev) &&
        dev->Susp.State != XHCI_SUSP_SUSPENDED &&
        dev->Susp.State != XHCI_SUSP_RECOVERING &&
        dev->Susp.State != XHCI_SUSP_GONE) {
        /* Not on a suspended link, one whose state is unknown, or one
         * the machine saw leave: the survivors wait for selective
         * suspend's restart, or go with the device. */
        XhciWriteDoorbell(&hc->Hc, dev->SlotId, 1);
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    HcdIoPipeResume(hc, &dev->Ep0Pipe);
    XHCI_DBG_VALUE("hcd: EP0 recovered, slot/state",
                   (dev->SlotId << 8) | state);
    return 1;
}

/* What hcdEp0Withdraw did with the thread's own transfer. */
#define HCD_EP0_NOT_WITHDRAWN   0UL /* left to the controller recovery    */
#define HCD_EP0_WITHDRAWN       1UL /* off the ring, the scratch free     */
#define HCD_EP0_COMPLETED       2UL /* it completed before the stop       */
#define HCD_EP0_KEEP_RESET      3UL /* a command of it
                                     * aborted or left - the reset, the
                                     * scratch tainted, no late path      */

/*
 * A door transfer (the door's GET_DESCRIPTOR) the device
 * has not ended by its deadline, taken back without the controller
 * recovery the thread's other transfers fall to: EP0 stopped (Stop
 * Endpoint), and once it reads Stopped with the thread's record the only
 * one queued - the quiet wait let every client transfer finish and EP0's
 * gate holds the rest - the record leaves the engine's queue and the
 * dequeue moves to the enqueue position (Set TR Dequeue). A stopped TD is
 * not processed again (xHCI 4.6.9), so the scratch is free; the device
 * drops the unfinished control transfer at the next SETUP. A Stop
 * Endpoint's own Transfer Event completes nothing (hcd_dev.c), so an
 * Ep0Done read after it is a real completion. A device behind a TT is not
 * withdrawn: its stopped split may hold the hub's TT buffer, and the clear
 * that frees it reports no failure (HcdHubClearTt), so the withdrawal could
 * not be finished checked. That, and anything else - a command failing,
 * EP0 Halted or in Error, another record queued - is left to the caller's
 * recovery, EP0 still paused. A Stop Endpoint or Set TR Dequeue of
 * the withdrawal aborted or left is not withdrawn and keeps the reset with
 * the shared scratch tainted (HCD_EP0_KEEP_RESET): only proof that the
 * scratch is out of the controller's hands lets it be reused. Thread only,
 * powered, EP0 paused.
 */
static ULONG hcdEp0Withdraw(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_TRB trb;
    XHCI_LOCK_WORD oldIrql;
    ULONG control;
    ULONG code;
    ULONG state;
    ULONG pa;
    ULONG dcs;
    ULONG ok;

    if (dev->TtSlot != 0) {
        return HCD_EP0_NOT_WITHDRAWN;
    }
    state = hcdEp0State(hc, dev);
    if (state == XHCI_EP_STATE_RUNNING) {
        code = 0;
        if (XhciTrbStopEndpoint(&trb, dev->SlotId, 1, 0) == XHCI_RING_OK) {
            code = hcdCommand(hc, &trb, &control);
        }
        if (XhciTolCmdVerdict(code)) {
            return HCD_EP0_KEEP_RESET;
        }
        if (code != XHCI_CC_SUCCESS && code != XHCI_CC_CONTEXT_STATE_ERROR) {
            return HCD_EP0_NOT_WITHDRAWN;
        }
        state = hcdEp0State(hc, dev);
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (dev->Ep0Done) {
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return HCD_EP0_COMPLETED;
    }
    ok = state == XHCI_EP_STATE_STOPPED && !dev->Gone &&
         dev->Ep0Queue.Head == &dev->Ep0Xfer && dev->Ep0Xfer.Next == NULL &&
         XhciXferQueueRemove(&dev->Ep0Queue, &dev->Ep0Xfer) &&
         XhciRingSetDequeue(&dev->Ep0, XhciRingTrbPA(&dev->Ep0,
                                                     dev->Ep0.Enqueue)) ==
             XHCI_RING_OK;
    pa = XhciRingDequeuePA(&dev->Ep0);
    dcs = XhciRingDequeueCycle(&dev->Ep0);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (!ok) {
        return HCD_EP0_NOT_WITHDRAWN;
    }
    code = 0;
    if (XhciTrbSetTrDequeue(&trb, dev->SlotId, 1, pa, dcs) == XHCI_RING_OK) {
        code = hcdCommand(hc, &trb, &control);
    }
    if (XhciTolCmdVerdict(code)) {
        return HCD_EP0_KEEP_RESET;
    }
    if (code != XHCI_CC_SUCCESS) {
        /* Off the queue but not repositioned: the controller keeps the old
         * dequeue, which the recovery's HCRST settles. */
        return HCD_EP0_NOT_WITHDRAWN;
    }
    hc->DoorWithdrawn++;
    XhciLogNote(&hc->Hc, "door.ep0.withdrawn", dev->SlotId);
    return HCD_EP0_WITHDRAWN;
}

/*
 * The thread's stopped record taken off EP0 for good: off the
 * engine's queue if it is still there - the door's withdrawal may have
 * taken it off already and then failed at Set TR Dequeue, having moved the
 * software dequeue - and the controller's dequeue moved to the enqueue
 * position (Set TR Dequeue), so no later doorbell - a cancel's or an
 * abort's restart of survivors (hcdCfgCancelPipe), which reads neither the
 * pause nor Ep0Stuck - can run the TD again into the scratch. As
 * hcdEp0Withdraw does, but for a device behind a TT too: EP0 is not used
 * again, the device is going. The caller has EP0 Stopped or in Error,
 * where Set TR Dequeue is legal; any other record queued, or the command
 * failing, returns 0 and the caller keeps the reset. Thread only,
 * powered, EP0 paused.
 */
static ULONG hcdEp0Retire(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_TRB trb;
    XHCI_LOCK_WORD oldIrql;
    ULONG control;
    ULONG pa;
    ULONG dcs;
    ULONG ok;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (dev->Ep0Queue.Head == &dev->Ep0Xfer) {
        ok = dev->Ep0Xfer.Next == NULL &&
             XhciXferQueueRemove(&dev->Ep0Queue, &dev->Ep0Xfer) &&
             XhciRingSetDequeue(&dev->Ep0,
                                XhciRingTrbPA(&dev->Ep0, dev->Ep0.Enqueue)) ==
                 XHCI_RING_OK;
    } else {
        ok = dev->Ep0Queue.Count == 0;
    }
    pa = XhciRingDequeuePA(&dev->Ep0);
    dcs = XhciRingDequeueCycle(&dev->Ep0);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (!ok) {
        return 0;
    }
    return (XhciTrbSetTrDequeue(&trb, dev->SlotId, 1, pa, dcs) ==
                XHCI_RING_OK &&
            hcdCommand(hc, &trb, &control) == XHCI_CC_SUCCESS)
               ? 1UL
               : 0UL;
}

/*
 * A thread transfer past its deadline, before the controller reset is
 * requested for it. Under QEMU a transfer queued to a slot whose device was
 * just detached gets no event at all, and the reset that answered it spent
 * the recovery window on an ordinary unplug. EP0 is stopped first, so the
 * scratch is safe from the TD before the departure is read through it (a
 * hub port's GET_STATUS, HcdHubPathPresent); then XhciTolLateVerdict
 * decides in hcdCfgFault's order. A device found leaving has its record
 * retired from EP0 (hcdEp0Retire, XhciTolLateRetired) and, published, its
 * location cycled. Returns XHCI_TOL_LATE_DONE (it completed before the
 * stop), _RESET (the caller's recovery, as before, its reason in *why),
 * _LEFT or _CYCLE (no reset: EP0 Stopped, empty and paused, for the
 * teardown).
 *
 * A Stop answered aborted or left is the reset at once, before the
 * endpoint's state is read. Where the new handling applies a present device
 * that is not a hub fails alone (XhciTolLateAlone): marked FailedAlone once
 * its record is retired from EP0, then, published, cycled once
 * (HcdCfgCycleAlone); with no PDO yet its enumeration step fails. A hub's
 * own transfer keeps the reset, its reason HUB_UNANSWERED at every value.
 * Thread only, powered, EP0 paused, the thread's wait over (ThreadEp0Dev
 * cleared).
 */
static ULONG hcdEp0Late(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PULONG why)
{
    XHCI_TRB trb;
    XHCI_LOCK_WORD oldIrql;
    ULONG control;
    ULONG code;
    ULONG state;
    ULONG done;
    ULONG left;
    ULONG present;
    ULONG verdict;
    ULONG alone;

    *why = XHCI_WHY_EP0_LATE;
#if defined(XHCI_FLAVOUR_QEMU)
    /* The test build's hang faults: a deadline the device met of its own
     * accord arms fault 0x26 by behaviour. */
    XhciTestHangLate(hc, dev);
#endif
    code = XHCI_CC_SUCCESS;
    state = hcdEp0State(hc, dev);
    if (state == XHCI_EP_STATE_RUNNING) {
        code = 0;
        if (XhciTrbStopEndpoint(&trb, dev->SlotId, 1, 0) == XHCI_RING_OK) {
            code = hcdCommand(hc, &trb, &control);
        }
        if (XhciTolCmdVerdict(code)) {
            return XHCI_TOL_LATE_RESET;
        }
        state = hcdEp0State(hc, dev);
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    done = dev->Ep0Done;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    verdict = XhciTolLateStopped(code, state, done);
    if (verdict != XHCI_TOL_LATE_INERT) {
        return verdict;
    }
    left = (dev->Gone || dev->Location == 0 ||
            dev->Location > HCD_PORT_COUNT ||
            hc->Ports[dev->Location - 1].Device != dev) ? 1UL : 0UL;
    present = left ? 1UL
                   : HcdHubPathPresent(hc, &hc->Ports[dev->Location - 1]);
    verdict = XhciTolLateVerdict(left, present, dev->Hub != NULL ? 1UL : 0UL,
                                 (dev->Presented != 0 && dev->PdoGroup != 0)
                                     ? 1UL
                                     : 0UL,
                                 hc->IsolationApplies);
    if (verdict == XHCI_TOL_LATE_RESET) {
        if (dev->Hub != NULL) {
            *why = XHCI_WHY_HUB_UNANSWERED;
        }
        return verdict;
    }
    alone = XhciTolLateAlone(hc->IsolationApplies, left, present, verdict);
    verdict = XhciTolLateRetired(verdict, hcdEp0Retire(hc, dev));
    if (alone && verdict != XHCI_TOL_LATE_RESET) {
        (VOID)HcdEnumFailAlone(hc, dev, HCD_ALONE_CONTROL, verdict);
    }
    if (verdict == XHCI_TOL_LATE_CYCLE) {
        if (alone) {
            HcdCfgCycleAlone(hc, dev);
        } else {
            HcdCfgCycle(hc, dev);
        }
    }
    return verdict;
}

/* Context: work, the controller's thread; controller lock released. */
ULONG HcdEnumFailAlone(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG kind,
                       ULONG what)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG first;
    ULONG vidPid;
    ULONG count;
    ULONG now;

    /* Read outside the lock: the record's descriptor, the clock. */
    vidPid = HcdDeviceVidPid(dev);
    now = HcdTolNow(hc->Host);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    first = dev->FailedAlone ? 0UL : 1UL;
    dev->FailedAlone = 1;
    if (dev->Presented == 0 && dev->Location != 0 &&
        dev->Location <= HCD_PORT_COUNT &&
        hc->Ports[dev->Location - 1].Device == dev) {
        hc->Ports[dev->Location - 1].TolUnanswered = 1;
    }
    if (first) {
        hc->DevFailedAlone++;
        XhciLogNoteLocked(&hc->Hc, "dev.fail.alone",
                          ((dev->Port & 0xFFUL) << 24) |
                              ((dev->SlotId & 0xFFUL) << 16) |
                              ((kind & 0xFFUL) << 8) | (what & 0xFFUL));
        /* Section 4.15.6, "The spread of failures, recorded only": the
         * place, the hub it hangs from (root port and Route String; 0 at
         * a root port), its VID:PID where read and the tolerance clock.
         * Nothing acts on it. */
        count = XhciTolSpreadAdd(
            &hc->Hc.Why, dev->Location,
            dev->Route != 0 ? (((dev->Port & 0xFFUL) << 24) |
                               (dev->Route & 0xFFFFFUL))
                            : 0UL,
            vidPid, now);
        XhciLogNoteLocked(&hc->Hc, "tol.spread",
                          ((dev->Location & 0xFFFFUL) << 16) |
                              (count & 0xFFFFUL));
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return first;
}

/*
 * After CREATE_PDO succeeded: a late transfer during it that found a
 * device with no PDO yet leaving (hcdEp0Late's LEFT, Ep0Stuck and no reset)
 * relied on a failed step for its teardown, and not every read there
 * fails the creation - selective suspend's optional reads at the end of
 * the composite configuration (XhciSuspCfgExit) among them. So the device,
 * now published, is cycled as hcdEp0Late would have cycled it; a hub, or
 * a device with no PDO group to cycle by, gets the reset hcdCfgFault keeps
 * for them. Not for a reset already asked (hcdHalted) or a cycle's
 * abandon, whose own cycle is owed. Thread only.
 */
static VOID hcdCreateLate(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          ULONG created)
{
    if (!created || dev == NULL || !dev->Ep0Stuck || dev->CycleAbandon ||
        hcdHalted(hc)) {
        return;
    }
    if (dev->Hub == NULL && dev->Presented != 0 && dev->PdoGroup != 0) {
        HcdCfgCycle(hc, dev);
        return;
    }
    /* A hub's own late transfer is HUB_UNANSWERED at every value. */
    HcdSvcRequestResetWhy(&hc->Hc,
                          dev->Hub != NULL ? XHCI_WHY_HUB_UNANSWERED
                                           : XHCI_WHY_CREATE_LATE,
                          dev->SlotId, 0, 0);
}

/*
 * The records an unpowered root-hub detach left Abandoned - off their
 * ports, their slots still enabled - get their Disable Slot at the first
 * powered pass, so a restore that kept the slots does not strand them.
 * Deepest tier first, as every other teardown goes (hcdSubtreeGo), never by
 * slot ID: a hub may hold a higher or lower slot than the devices behind
 * it, and a device's Parent Hub Slot ID - a TT's, or a higher-rank
 * SuperSpeed hub's (xHCI Table 6-6) - must not name a slot already
 * disabled. A failure quarantines the record as a departing device's does,
 * and ends the sweep: the reset that failure requested invalidates every
 * slot left, so no hub is disabled under a child the controller still
 * holds. Thread only, powered.
 */
static VOID hcdSweepAbandoned(PXHCI_CORE hc)
{
    PHCD_USB_DEVICE dev;
    ULONG tier;
    ULONG at;
    ULONG i;

    hc->SlotSweep = 0;
    tier = XHCI_TOPO_MAX_TIER + 1UL;
    while (tier-- != 0) {
        for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
            if (hcdHalted(hc)) {
                return;
            }
            dev = hc->SlotDevice[i];
            if (dev == NULL || !dev->Abandoned) {
                continue;
            }
            at = dev->Tier < XHCI_TOPO_MAX_TIER ? dev->Tier
                                                : XHCI_TOPO_MAX_TIER;
            if (at != tier) {
                continue;
            }
            hcdDisableRecord(hc, dev);
            if (hc->SlotDevice[i] == dev) {
                /* Not confirmed: quarantined, and the reset it requested
                 * owns every slot left. */
                return;
            }
        }
    }
}

/* ----------------------------------------------------------------------- */
/* Address Device and Evaluate Context                                      */
/* ----------------------------------------------------------------------- */

static VOID hcdZeroCommon(PXHCI_EXTENSION ext, ULONG offset, ULONG bytes)
{
    volatile ULONG *w;
    ULONG i;

    w = XhciCommonAt(ext, offset);
    for (i = 0; i < bytes / 4UL; i++) {
        w[i] = 0;
    }
}

/* The input context for EP0 at `mps`, with the Slot Context too when
 * `withSlot` (Address Device) and EP0 alone otherwise (Evaluate Context). */
static ULONG hcdBuildEp0Input(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              ULONG mps, ULONG withSlot)
{
    PXHCI_EXTENSION ext;
    PXHCI_HC_LAYOUT layout;
    XHCI_SLOT_PARAMS sp;
    XHCI_EP_PARAMS ep;
    ULONG icc;
    ULONG isc;
    ULONG iep;

    /* A left command may still read the shared input context. */
    if (!HcdEnumLeftInputOk(hc)) {
        return 0;
    }
    ext = &hc->Hc;
    layout = &ext->Layout;
    if (XhciInputControlContextOffset(layout, &icc) != XHCI_LAYOUT_OK ||
        XhciInputSlotContextOffset(layout, &isc) != XHCI_LAYOUT_OK ||
        XhciInputEndpointContextOffset(layout, 1, &iep) != XHCI_LAYOUT_OK) {
        return 0;
    }
    hcdZeroCommon(ext, layout->InputContextOffset, layout->InputContextBytes);

    if (XhciBuildInputControlContext(
            XhciCommonAt(ext, icc),
            withSlot ? 0x3UL : 0x2UL, 0) != 0) {
        return 0;
    }
    if (withSlot) {
        /* Its place behind hubs too; never a hub's marking, which only a
         * Configure Endpoint may set (hcd_cfg.c). */
        HcdDeviceSlotParams(dev, 0, &sp);
        if (XhciBuildSlotContext(
                XhciCommonAt(ext, isc),
                &sp) != 0) {
            return 0;
        }
    }
    if (XhciBuildEp0Params(mps, dev->Ep0.BasePA, 1, &ep) != 0) {
        return 0;
    }
    if (XhciBuildEndpointContext(
            XhciCommonAt(ext, iep),
            &ep) != 0) {
        return 0;
    }
    return 1;
}

/* One speed class into one of a counter set (Super, High, Full, Low); any
 * other class counts in none, which the matrix reads as a wrong speed. */
static VOID hcdCountSpeed(ULONG speedClass, PULONG super, PULONG high,
                          PULONG full, PULONG low)
{
    if (speedClass == XHCI_SPEED_SUPER) {
        (*super)++;
    } else if (speedClass == XHCI_SPEED_HIGH) {
        (*high)++;
    } else if (speedClass == XHCI_SPEED_FULL) {
        (*full)++;
    } else if (speedClass == XHCI_SPEED_LOW) {
        (*low)++;
    }
}

/*
 * An enumeration's Address Device succeeded: the matrix's speed counters.
 * The port's speed is the PORTSC value the reset left, decoded; the slot's
 * is read back out of the Input Slot Context the command carried, decoded
 * the same way, so a builder that wrote another PSIV shows as a
 * disagreement rather than as the speed it was given.
 */
static VOID hcdCountAddressed(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PXHCI_EXTENSION ext;
    PXHCIHC_COUNTERS c;
    volatile ULONG *slot;
    ULONG portClass;
    ULONG slotClass;
    ULONG isc;

    ext = &hc->Hc;
    c = &hc->Counters;
    c->DevicesAddressed++;
    slotClass = XHCI_SPEED_UNKNOWN;
    /* By the device's provenance both: a default ID given
     * behind a hub reads as the class it was given for. */
    portClass = HcdDeviceSpeedClass(hc, dev);
    if (XhciInputSlotContextOffset(&ext->Layout, &isc) == XHCI_LAYOUT_OK) {
        slot = XhciCommonAt(ext, isc);
        slotClass = HcdDeviceSpeedClassOf(hc, dev,
                                          (slot[0] & XHCI_SLOT_SPEED_MASK) >>
                                              XHCI_SLOT_SPEED_SHIFT);
    }
    hcdCountSpeed(portClass, &c->PortSpeedSuper, &c->PortSpeedHigh,
                  &c->PortSpeedFull, &c->PortSpeedLow);
    hcdCountSpeed(slotClass, &c->SlotSpeedSuper, &c->SlotSpeedHigh,
                  &c->SlotSpeedFull, &c->SlotSpeedLow);
    if (portClass != slotClass || portClass == XHCI_SPEED_UNKNOWN) {
        c->SpeedDisagreements++;
    }
    /* The rate beside the class: a SuperSpeedPlus link is
     * accepted at its trained rate and counted by it. */
    dev->RateKbps = 0;
    dev->Plus = 0;
    (VOID)XhciPortRateFor(&ext->PortMap, dev->Port, dev->Speed,
                          dev->SpeedFallback, &dev->RateKbps, &dev->Plus);
    if (portClass == XHCI_SPEED_SUPER && dev->Plus) {
        c->PortSpeedSuperPlus++;
    }
    /* A root port device's own link rank, from that rate and the port's
     * PORTLI lane count, read now while CCS = 1 as RLC needs (Table 5-31,
     * p.385). What a SuperSpeed hub on this port is ranked by when a device
     * is placed behind it (HcdHubPlace, xHCI Table 6-6). A device behind a
     * hub was ranked when it was placed, and is not touched here. */
    if (dev->Tier == 0) {
        dev->SsLinkRank = XHCI_SS_RANK_UNKNOWN;
        if (portClass == XHCI_SPEED_SUPER &&
            XhciPortIsUsb3(&ext->PortMap, dev->Port)) {
            dev->SsLinkRank = XhciSsRootRank(
                dev->RateKbps, XhciReadOp(ext, XHCI_OP_PORTLI(dev->Port)));
            XHCI_DBG_VALUE("hcd: root port SS link rank, port/rank",
                           (dev->Port << 8) | dev->SsLinkRank);
        }
    }
}

/* Address Device with BSR = 0 for the slot the port just enabled: the EP0
 * ring at the slot's carved place, the device context in the DCBAA. */
static ULONG hcdAddress(PXHCI_CORE hc, PHCD_PORT p, ULONG mps)
{
    PXHCI_EXTENSION ext;
    PXHCI_HC_LAYOUT layout;
    PHCD_USB_DEVICE dev;
    volatile ULONG *dcbaa;
    ULONG ringOffset;
    ULONG ctxOffset;
    XHCI_TRB trb;
    ULONG control;
    ULONG code;

    ext = &hc->Hc;
    layout = &ext->Layout;
    dev = p->Device;

    if (XhciEp0RingOffset(layout, dev->SlotId, &ringOffset) !=
            XHCI_LAYOUT_OK ||
        XhciDeviceContextOffset(layout, dev->SlotId, &ctxOffset) !=
            XHCI_LAYOUT_OK) {
        return 0;
    }
    hcdZeroCommon(ext, ringOffset, layout->Ep0RingTrbs * XHCI_TRB_BYTES);
    if (XhciRingInit(&dev->Ep0, (volatile XHCI_TRB *)XhciCommonAt(ext,
                                                                  ringOffset),
                     XhciCommonPA(ext, ringOffset), layout->Ep0RingTrbs,
                     XHCI_RING_KIND_ENDPOINT) != XHCI_RING_OK) {
        return 0;
    }

    hcdZeroCommon(ext, ctxOffset, layout->DeviceContextBytes);
    dcbaa = XhciCommonAt(ext, layout->DcbaaOffset + dev->SlotId * 8UL);
    dcbaa[0] = XhciCommonPA(ext, ctxOffset);
    dcbaa[1] = 0;

    if (!hcdBuildEp0Input(hc, dev, mps, 1)) {
        return 0;
    }
    if (XhciTrbAddressDevice(&trb, dev->SlotId,
                             XhciCommonPA(ext, layout->InputContextOffset),
                             0) != XHCI_RING_OK) {
        return 0;
    }
    code = hcdCommand(hc, &trb, &control);
    if (code != XHCI_CC_SUCCESS) {
        if (XhciTolCmdVerdict(code)) {
            /* Aborted or left. Behind a TT its buffer is cleared
             * now, while the record still holds the routing the step's
             * Disable Slot frees; then the device fails alone and the
             * attempt's cause is UNANSWERED. */
            if (dev->TtSlot != 0) {
                HcdHubClearTt(hc, dev, 0, XHCI_HUB_TT_EP_CONTROL, 1);
            }
            (VOID)HcdEnumFailAlone(hc, dev, HCD_ALONE_ADDRESS,
                                   XHCI_TRB_TYPE_ADDRESS_DEVICE);
            return 0;
        }
        if (code == XHCI_CC_USB_TRANSACTION_ERROR) {
            /* Behind a TT, its buffer is cleared before the machine's
             * next attempt (xHCI p.102; section 10.2 step 7): the device
             * still answers at address 0, on its default control
             * endpoint. */
            HcdHubClearTt(hc, dev, 0, XHCI_HUB_TT_EP_CONTROL, 1);
        }
        return 0;
    }
    HcdSsHubAdoptSpeed(hc, p, dev);
    hcdCountAddressed(hc, dev);
    if (dev->Tier != 0) {
        hc->Counters.TopoBehindHubAddressed++;
    }
    if (dev->TtSlot != 0) {
        hc->Counters.TopoTtProgrammed++;
    }
    dev->Mps0 = mps;
    (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host, HCD_SETADDRESS_MS);
    return 1;
}

static ULONG hcdEvaluate(PXHCI_CORE hc, PHCD_PORT p, ULONG mps)
{
    PXHCI_EXTENSION ext;
    XHCI_TRB trb;
    ULONG control;
    ULONG code;

    ext = &hc->Hc;
    if (!hcdBuildEp0Input(hc, p->Device, mps, 0)) {
        return 0;
    }
    if (XhciTrbEvaluateContext(&trb, p->Device->SlotId,
                               XhciCommonPA(ext,
                                            ext->Layout.InputContextOffset)) !=
        XHCI_RING_OK) {
        return 0;
    }
    code = hcdCommand(hc, &trb, &control);
    if (code != XHCI_CC_SUCCESS) {
        if (XhciTolCmdVerdict(code)) {
            /* Aborted or left: the step fails, cause UNANSWERED. */
            (VOID)HcdEnumFailAlone(hc, p->Device, HCD_ALONE_COMMAND,
                                   XHCI_TRB_TYPE_EVALUATE_CONTEXT);
        }
        return 0;
    }
    p->Device->Mps0 = mps;
    return 1;
}

/* ----------------------------------------------------------------------- */
/* EP0 control transfers                                                    */
/* ----------------------------------------------------------------------- */

/*
 * One IN control transfer of `length` bytes into the scratch buffer,
 * through the transfer engine (xhci_xfer.c) on the device's EP0 queue: the
 * engine builds the TD group, publishes it whole or not at all, matches its
 * events by TRB address, and latches the bytes moved and the USBD status
 * (the enumeration and the URB path share one ring and one queue).
 * `requestType` is the SETUP bmRequestType: a nonzero `length` is an IN
 * data stage into the scratch (the thread sends no OUT data), a zero
 * `length` no data stage at all (SET_CONFIGURATION, CLEAR_FEATURE). Returns
 * 1 with *bytes the count received, 0 on any failure. Thread only.
 */
/*
 * Until EP0 carries no client transfer and is not Halted: each retired one
 * is waited for (the queue's count), a STALL recovered as it is found. The
 * caller has EP0's pipe paused, which hcdResetEp0's own pause and resume
 * nest inside. Returns 0 when a recovery command failed (EP0 then stays
 * paused for the reset it requested), EP0 is Disabled, or the wait ran
 * out. Thread only.
 */
static ULONG hcdEp0Quiet(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_DEADLINE deadline;
    XHCI_LOCK_WORD oldIrql;
    ULONG halted;
    ULONG marked;
    ULONG count;
    ULONG ok;

    /* An elapsed-time bound, not a count of 1 ms sleeps, whose length the
     * clock's resolution decides: a deadline on the clock, read at each
     * look. */
    XhciWaitArm(&deadline, HCD_TRANSFER_WAIT_MS, 1UL);
    ok = 0;
    for (;;) {
        /* Both under the lock the retirement and the halt are recorded
         * under, so the last client request's STALL cannot fall between
         * the two reads. */
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        halted = dev->Ep0Halted;
        count = dev->Ep0Queue.Count;
        marked = XhciTolMarkPending(&dev->CycleMark);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        /* A device marked for a cycle is not waited out: its
         * client transfer may never end, and the cycle ends it. */
        if (marked && hcdCycleResolve(hc, dev) != XHCI_TOL_CYCLE_NONE) {
            break;
        }
        if (!halted && count == 0) {
            ok = 1;
            break;
        }
        if ((!halted && XhciDeadlineDue(&deadline)) ||
            XhciWaitPollsSpent(&deadline, "ep0.quiet.poll.cap")) {
            hc->EnumTransfersTimedOut++;
            break;
        }
        if (halted) {
            if (!hcdResetEp0(hc, dev)) {
                break;
            }
            continue;
        }
        HcdIoWaitTick(hc->Host);
        HcdIoDeferred(hc->Host);
        hcdThreadWaitDrain(hc);
    }
    XhciDeadlineStop(&deadline);
    return ok;
}

static ULONG hcdThreadControlQuiet(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                   UCHAR requestType, UCHAR request,
                                   USHORT value, USHORT index, ULONG length,
                                   ULONG soft, RDCU_DEVADDR dataPa, ULONG probeMs,
                                   PULONG bytes);
static ULONG hcdThreadControlAny(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                 UCHAR requestType, UCHAR request,
                                 USHORT value, USHORT index, ULONG length,
                                 ULONG soft, ULONG privateConfig, PULONG bytes);

ULONG HcdThreadControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                       UCHAR requestType, UCHAR request, USHORT value,
                       USHORT index, ULONG length, PULONG bytes)
{
    ULONG stalled;

    return HcdThreadControlEx(hc, dev, requestType, request, value, index,
                              length, bytes, &stalled);
}

/* HcdThreadControl, and *stalled 1 only when the request reached the device
 * and the device answered it with a STALL - not when it never went out, or
 * failed any other way. Thread only. */
ULONG HcdThreadControlEx(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         UCHAR requestType, UCHAR request, USHORT value,
                         USHORT index, ULONG length, PULONG bytes,
                         PULONG stalled)
{
    ULONG outcome;

    outcome = HcdThreadControlOutcome(hc, dev, requestType, request, value,
                                      index, length, bytes);
    *stalled = outcome == HCD_CTL_STALLED;
    return outcome == HCD_CTL_DONE;
}

/* The same, saying what became of it (HCD_CTL_*): a request the device
 * refused - STALLED, or FAILED with another completion - apart from one
 * that never reached it (NOT_SENT: EP0 still busy with a client's transfer,
 * the device going, or a timeout), which says nothing about the device.
 * Thread only. */
ULONG HcdThreadControlOutcome(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              UCHAR requestType, UCHAR request,
                              USHORT value, USHORT index, ULONG length,
                              PULONG bytes)
{
    return hcdThreadControlAny(hc, dev, requestType, request, value, index,
                               length, 0, 0, bytes);
}

/* The door's GET_DESCRIPTOR: the same, and a transfer past its
 * deadline is withdrawn from EP0 (hcdEp0Withdraw) rather than recovered
 * with the controller, where that can be done; NOT_SENT either way. Thread
 * only. */
ULONG HcdThreadControlDoor(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           USHORT value, USHORT index, ULONG length,
                           PULONG bytes)
{
    return hcdThreadControlAny(hc, dev, 0x80, 6, value, index, length, 1,
                               0, bytes);
}

/* Any request in the door's form (design record 0071, section 3.8): a
 * transfer past its deadline withdrawn from EP0 where that can be done,
 * NOT_SENT either way, for the contract's withdraw policy. Thread only. */
ULONG HcdThreadControlSoft(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           UCHAR requestType, UCHAR request, USHORT value,
                           USHORT index, ULONG length, PULONG bytes)
{
    return hcdThreadControlAny(hc, dev, requestType, request, value, index,
                               length, 1, 0, bytes);
}

static ULONG hcdThreadControlAny(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                 UCHAR requestType, UCHAR request,
                                 USHORT value, USHORT index, ULONG length,
                                 ULONG soft, ULONG privateConfig, PULONG bytes)
{
    RDCU_DEVADDR dataPa = hc->ScratchPa;
    ULONG outcome;

    *bytes = 0;
    if (dev->CycleAbandon) {
        /* Given up for a cycle: nothing more goes to it. */
        return HCD_CTL_ABANDONED;
    }
    if (dev->Ep0Stuck || hc->ScratchHeld != 0 || HCD_DEV_FROZEN(dev)) {
        /* A timeout: its record may still be queued, and reusing it would
         * relink the engine's queue; or the device was found leaving and
         * its teardown is owed. Or another device's abandoned TD may
         * still write the scratch until that slot is taken back. Or it is
         * frozen: no further work until its teardown. */
        return HCD_CTL_NOT_SENT;
    }
    if (dev->Susp.State == XHCI_SUSP_SUSPENDED ||
        dev->Susp.State == XHCI_SUSP_RECOVERING ||
        dev->Susp.State == XHCI_SUSP_GONE) {
        /* No control traffic on a suspended link, on one whose state is
         * unknown, or on one the machine saw leave and whose cycle is
         * owed, whoever asks. */
        return HCD_CTL_NOT_SENT;
    }
    if (length != 0 && (requestType & 0x80) == 0) {
        return HCD_CTL_NOT_SENT;
    }
    if (length > HCD_SCRATCH_CONTROL_BYTES) {
        if (!privateConfig || requestType != 0x80 || request != 6 ||
            (value >> 8) != HCD_DESC_CONFIGURATION ||
            length >= HCD_CONFIG_DMA_BYTES || hc->ScratchTainted) {
            return HCD_CTL_NOT_SENT;
        }
        if (hc->ConfigDmaVa == NULL) {
            hc->ConfigDmaVa = RdcuSvcDmaAlloc((RDCU_HOST *)hc->Host,
                                             HCD_CONFIG_DMA_BYTES, HCD_CONFIG_DMA_BYTES,
                                             HCD_CONFIG_DMA_BYTES, &hc->ConfigDmaPa);
            if (hc->ConfigDmaVa == NULL) {
                XhciLogNote(&hc->Hc, "enum.config.nomem", (ULONG)RDCU_E_NOMEM);
                return HCD_CTL_NOT_SENT;
            }
        }
        dataPa = hc->ConfigDmaPa;
    }
    if (hcdCycleResolve(hc, dev) != XHCI_TOL_CYCLE_NONE) {
        /* Marked for a cycle: the cycle answers the device, so
         * no request is begun on it. */
        dev->CycleAbandon = 1;
        dev->Ep0Stuck = 1;
        return HCD_CTL_ABANDONED;
    }
    /*
     * EP0 to itself: client URBs are held at the pipe's gate, those already on
     * the ring are let finish, and a STALL among them is recovered here,
     * before this SETUP - a control transfer queued behind a Halted EP0 would
     * only time out into a controller reset. A client transfer that never ends
     * within the transfer wait fails this request instead, without a reset.
     */
    HcdIoPipePause(hc, &dev->Ep0Pipe);
    if (!hcdEp0Quiet(hc, dev)) {
        HcdIoPipeResume(hc, &dev->Ep0Pipe);
        if (hcdCycleResolve(hc, dev) != XHCI_TOL_CYCLE_NONE) {
            dev->CycleAbandon = 1;
            dev->Ep0Stuck = 1;
            return HCD_CTL_ABANDONED;
        }
        return HCD_CTL_NOT_SENT;
    }
    outcome = hcdThreadControlQuiet(hc, dev, requestType, request, value,
                                    index, length, soft, dataPa, 0, bytes);
    if (!dev->Ep0Stuck) {
        /* A timed-out one leaves EP0 paused for the reset it requested,
         * or for the teardown of a device found leaving. */
        HcdIoPipeResume(hc, &dev->Ep0Pipe);
    }
    return outcome;
}

/* Private configuration reads can outgrow the door's scratch. Thread only. */
static ULONG hcdGetConfig(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          ULONG length, PULONG bytes)
{
    return hcdThreadControlAny(hc, dev, 0x80, 6, HCD_DESC_CONFIGURATION << 8,
                               0, length, 0, 1, bytes) == HCD_CTL_DONE;
}

/* Context: powered work, with the probe owning idle EP0; no lock held.
 * The probe can leave a timed-out record in the slot for later departure. */
ULONG HcdBotProbeControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         UCHAR type, UCHAR request, USHORT value,
                         USHORT index, ULONG length, ULONG limit, PULONG bytes)
{
    *bytes = 0;
    if (!limit || hcdHalted(hc) || hc->ScratchHeld || dev->Ep0Halted ||
        dev->Ep0Stuck || HCD_DEV_FROZEN(dev) ||
        length > HCD_SCRATCH_CONTROL_BYTES ||
        (length && hc->ScratchPa > 0xFFFFFFFFUL - (length - 1UL))) {
        return HCD_CTL_NOT_SENT;
    }
    return hcdThreadControlQuiet(hc, dev, type, request, value, index, length,
                                  0, hc->ScratchPa, limit, bytes);
}

/* The transfer itself, on a quiet EP0; HCD_CTL_*. `soft`: a door transfer,
 * withdrawn at its deadline where it can be (hcdEp0Withdraw). Thread
 * only. */
static ULONG hcdThreadControlQuiet(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                   UCHAR requestType, UCHAR request,
                                   USHORT value, USHORT index, ULONG length,
                                   ULONG soft, RDCU_DEVADDR dataPa, ULONG probeMs,
                                   PULONG bytes)
{
    XHCI_CONTROL_REQUEST req;
    XHCI_TRB trbs[XHCI_XFER_MAX_CONTROL_TRBS];
    USBPORT_SCATTER_GATHER_LIST sg;
    XHCI_LOCK_WORD oldIrql;
    PUCHAR b;
    XHCI_DEADLINE deadline;
    XHCI_DEADLINE slices;
    ULONG sliceCap;
    ULONG answer;
    ULONG done;
    ULONG expired;
    ULONG marked;
    ULONG step;
    ULONG reason;
    ULONG abandoned;
    ULONG late;
    ULONG lateWhy;
    ULONG kept;
    ULONG padded;
    ULONG i;
    ULONG slice;
    ULONG started;

    b = (PUCHAR)&sg;
    for (i = 0; i < sizeof(sg); i++) {
        b[i] = 0;
    }
    sg.SgElementCount = (length != 0) ? 1 : 0;
    sg.SgElement[0].SgPhysicalAddressLo = dataPa;
    sg.SgElement[0].SgTransferLength = length;
    sg.SgElement[0].SgOffset = 0;

    b = (PUCHAR)&req;
    for (i = 0; i < sizeof(req); i++) {
        b[i] = 0;
    }
    req.Setup.bmRequestType = requestType;
    req.Setup.bRequest = request;
    req.Setup.wValue = value;
    req.Setup.wIndex = index;
    req.Setup.wLength = (USHORT)length;
    req.TransferLength = length;
    req.TransferFlagsIn = (requestType & 0x80) != 0;
    req.MaxPacketSize = dev->Mps0;
    req.SgList = &sg;
    req.TdSizeForm = XhciTdSizeFormOf(hc->Hc.HcInfo.HciVersion);

    /* The transfer's one deadline, HCD_TRANSFER_WAIT_MS, kept across every
     * wake (a stale mark costs its context read, not the wait): a deadline
     * on the clock, read at each look, as hcdEp0Quiet's. */
    if (probeMs > HCD_TRANSFER_WAIT_MS) {
        probeMs = HCD_TRANSFER_WAIT_MS;
    }
    started = RdcuSvcClockMs();
    XhciWaitArm(&deadline, probeMs ? probeMs : HCD_TRANSFER_WAIT_MS, 1UL);
    XhciWaitArm(&slices, probeMs ? probeMs : HCD_TRANSFER_WAIT_MS,
                HCD_WAIT_SLICE_MS);

    /* Published and rung under the lock, and never for a device being torn
     * down (Gone). In the same hold the thread registers as this device's
     * waiter and looks for a cycle mark: one made after hcdEp0Quiet's last
     * look and before this hold is read here, before anything goes out, and
     * one made after it finds the waiter registered (HcdTolCycleMark). */
    for (;;) {
        expired = XhciWaitSpent(&deadline, "ep0.submit.poll.cap");
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        marked = XhciTolMarkPending(&dev->CycleMark);
        answer = XHCI_XFER_BUSY;
        if (!marked && !expired && !dev->Gone) {
            dev->Ep0Done = 0;
            RdcuSvcEventReset((RDCU_HOST *)hc->Host, &hc->XferDoneEvent);
            /* The controller quirk that pads a control TD with a Link or
             * No Op TRB (HcdQuirkLinkNoOp). */
            answer = XhciXferSubmitControlEx(&dev->Ep0Queue, &dev->Ep0, &req,
                                             &dev->Ep0Xfer, dev, trbs,
                                             XHCI_XFER_MAX_CONTROL_TRBS,
                                             HcdQuirkLinkNoOp(hc, dev),
                                             &padded);
            HcdQuirkLinkPadded(&hc->Hc, padded);
            if (answer == XHCI_XFER_OK) {
#if defined(XHCI_FLAVOUR_QEMU)
                /* The test build's EP0 faults withhold this doorbell. */
                XhciTestEp0Doorbell(hc, dev);
#else
                XhciWriteDoorbell(&hc->Hc, dev->SlotId, 1);
#endif
                hc->ThreadEp0Dev = dev;
            }
        }
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (!marked) {
            break;
        }
        step = XhciTolWaitResolved(hcdCycleResolve(hc, dev), 0, expired);
        if (step == XHCI_TOL_WAIT_ABANDON) {
            /* Nothing went out: the record and the scratch are free. */
            XhciDeadlineStop(&deadline);
            dev->CycleAbandon = 1;
            dev->Ep0Stuck = 1;
            return HCD_CTL_ABANDONED;
        }
        if (step == XHCI_TOL_WAIT_TIMEOUT) {
            /* Stale marks past the deadline: nothing was sent. */
            XhciDeadlineStop(&deadline);
            return HCD_CTL_NOT_SENT;
        }
    }
    if (answer != XHCI_XFER_OK) {
        XhciDeadlineStop(&deadline);
        return HCD_CTL_NOT_SENT;
    }

    /*
     * A cycle mark for this device (HcdTolCycleMark) ends the
     * wait rather than letting it time out into the controller reset: the
     * mark's reason confirmed, the transfer is abandoned for the cycle. A
     * halt the context shows stale is no reason, and the wait goes on to
     * the same deadline. Each look (XhciTolWaitStep) is taken under the
     * lock the event path sets Ep0Done, the mark and the wake event under,
     * and the event is cleared only in a hold that saw neither, so no wake
     * is lost; a pending mark is read before a timeout is taken.
     */
    done = 0;
    abandoned = 0;
    sliceCap = 0;
    for (;;) {
#if defined(XHCI_FLAVOUR_QEMU)
        /* The test build's fault 25, its outcome 7, marks this wait's cycle
         * once its deadline has passed, before this look reads the mark. */
        XhciTestWaitLook(hc, dev);
#endif
        expired = sliceCap || XhciWaitSpent(&deadline, "ep0.transfer.poll.cap");
        if (expired && !sliceCap && probeMs == 0 &&
            XhciWaitHeld(&deadline, HCD_TRANSFER_WAIT_MS)) {
            expired = 0;
        }
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        step = XhciTolWaitStep(dev->Ep0Done,
                               XhciTolMarkPending(&dev->CycleMark), expired);
        if (step == XHCI_TOL_WAIT_SLEEP) {
            RdcuSvcEventReset((RDCU_HOST *)hc->Host, &hc->XferDoneEvent);
        }
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (step == XHCI_TOL_WAIT_DONE) {
            done = 1;
            break;
        }
        if (step == XHCI_TOL_WAIT_TIMEOUT) {
            break;
        }
        if (step == XHCI_TOL_WAIT_RESOLVE) {
            /* Decided with this look's deadline and a fresh look at the
             * completion: a stale mark at an expired deadline ends the wait
             * here, so marks installed one after another on another
             * processor cannot hold the thread past it. */
            reason = hcdCycleResolve(hc, dev);
            XhciControllerLockAcquire(&hc->Hc, &oldIrql);
            done = dev->Ep0Done;
            XhciControllerLockRelease(&hc->Hc, oldIrql);
            step = XhciTolWaitResolved(reason, done, expired);
            if (step == XHCI_TOL_WAIT_ABANDON) {
                abandoned = 1;
                done = 0;
                break;
            }
            if (step == XHCI_TOL_WAIT_DONE || step == XHCI_TOL_WAIT_TIMEOUT) {
                break;
            }
            continue;
        }
        slice = HCD_WAIT_SLICE_MS;
        if (probeMs) {
            i = RdcuSvcClockMs() - started;
            if (i >= probeMs) {
                break;
            }
            if (slice > probeMs - i) {
                slice = probeMs - i;
            }
        }
        if (XhciWaitPollsSpent(&slices, "ep0.slice.poll.cap")) {
            sliceCap = 1;
            continue;
        }
        if (!hcdWaitEvent(hc, &hc->XferDoneEvent, slice)) {
            hcdThreadWaitDrain(hc);
        }
    }
    XhciDeadlineStop(&deadline);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->ThreadEp0Dev = NULL;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (!done && probeMs) {
        hc->ScratchHeld = dev->SlotId;
        dev->Ep0Stuck = 1;
        dev->BotProbeFault = 1;
        return HCD_CTL_NOT_SENT;
    }
    if (abandoned) {
        /* The controller may still own the TD and write the scratch:
         * neither the record nor the scratch is used again until the
         * cycle's Disable Slot takes the slot back (hcdDeviceFree), and a
         * Disable Slot that fails taints the scratch (hcdDisableRecord). */
        dev->Ep0Abandoned = 1;
        dev->CycleAbandon = 1;
        dev->Ep0Stuck = 1;
        hc->ScratchHeld = dev->SlotId;
        XhciLogNote(&hc->Hc, "tol.cycle.wait", dev->SlotId);
        return HCD_CTL_ABANDONED;
    }
    kept = 0;
    if (!done && soft) {
        switch (hcdEp0Withdraw(hc, dev)) {
        case HCD_EP0_WITHDRAWN:
            return HCD_CTL_NOT_SENT;
        case HCD_EP0_COMPLETED:
            done = 1;
            break;
        case HCD_EP0_KEEP_RESET:
            kept = 1;
            break;
        default:
            break;
        }
    }
    lateWhy = XHCI_WHY_EP0_LATE;
    if (!done && !kept) {
        late = hcdEp0Late(hc, dev, &lateWhy);
        if (late == XHCI_TOL_LATE_DONE) {
            done = 1;
        } else if (late != XHCI_TOL_LATE_RESET) {
            /* The device has left: its teardown, or the cycle just asked
             * for, takes the stopped record and the slot. */
            hc->EnumTransfersTimedOut++;
            hc->EnumTransfersDeparted++;
            dev->Ep0Stuck = 1;
            XhciLogNote(&hc->Hc, "enum.xfer.gone",
                        (dev->SlotId << 8) | late);
            return HCD_CTL_NOT_SENT;
        }
    }
    if (!done) {
        /* The TD is still on the ring and may yet DMA into the scratch:
         * nothing reuses it until the recovery's HCRST has taken every slot.
         * The record stays on the queue; the invalidation frees the device
         * with it. */
        hc->EnumTransfersTimedOut++;
        hc->ScratchTainted = 1;
        dev->Ep0Stuck = 1;
        HcdSvcRequestResetWhy(&hc->Hc, lateWhy, dev->SlotId, 0, 0);
        return HCD_CTL_NOT_SENT;
    }
    if (dev->Ep0Xfer.UsbdStatus != XHCI_USBD_STATUS_SUCCESS) {
        return dev->Ep0Xfer.UsbdStatus == XHCI_USBD_STATUS_STALL_PID
                   ? HCD_CTL_STALLED
                   : HCD_CTL_FAILED;
    }
    *bytes = dev->Ep0Xfer.BytesTransferred;
    return HCD_CTL_DONE;
}

static ULONG hcdGetDescriptor(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              UCHAR type, ULONG length, PULONG bytes)
{
    return HcdThreadControl(hc, dev, 0x80, 6, (USHORT)((ULONG)type << 8), 0, length,
                        bytes);
}


/* ----------------------------------------------------------------------- */
/* Root ports                                                               */
/* ----------------------------------------------------------------------- */

/*
 * The SuperSpeed half of a root port reset: which reset the link's state
 * allows - hot from U0, warm from any state a hot one cannot start in, none
 * from a link with nothing trained or one held Disabled - written, and
 * counted. Returns the PORTSC value written, or 0 when no reset is owed; *wait
 * the time to give it.
 */
static ULONG hcdUsb3ResetWrite(PXHCI_CORE hc, PHCD_PORT p, ULONG portsc,
                               PULONG wait)
{
    XHCI_LINK_ACTION act;

    switch (XhciLinkDecide(&p->Link, portsc, XHCI_LINK_WANT_RESET, &act)) {
    case XHCI_LINK_ACT_HOT_RESET:
        *wait = HCD_RESET_WAIT_MS;
        return XhciPortscReset(portsc);
    case XHCI_LINK_ACT_WARM_RESET:
        /* A warm reset this driver's policy chose for a link not in U0;
         * the xHC's own conversions are counted from WRC (hcdResetPort). */
        hc->Counters.SsWarmResets++;
        XHCI_DBG_VALUE("hcd: warm reset, port/policy",
                       (p->PortId << 8) | act.Converted);
        *wait = HCD_WARM_RESET_WAIT_MS;
        return XhciPortscWarmReset(portsc);
    case XHCI_LINK_ACT_GIVE_UP:
        hc->Counters.SsLinksGivenUp++;
        XHCI_DBG_VALUE("hcd: SuperSpeed link given up, port", p->PortId);
        return 0;
    default:
        return 0;
    }
}

/* A reset already running on a root port when the enumeration comes to reset
 * it: the firmware's, left from the BIOS handoff. On the E7250 a
 * WinSetupFromUSB stick the BIOS was still reading through its own xHCI driver
 * showed PR set at text-mode Setup's first look; a reset decided then is
 * refused as "a reset already running" (XhciLinkDecide), so both attempts
 * failed inside one debounce and the boot stick was never presented - STOP
 * 0x7B. Wait for it to end, within the warm reset's budget, and acknowledge
 * its PRC and WRC so its end is not taken for the driver's own. Returns the
 * last PORTSC read, PR still set when it never ended, and *note the
 * enum.port.prwait value (XhciEnumNoteResetWait), which the caller logs inside
 * the port's charged burst (hcdNoteReset). Context: work, the controller's
 * thread. */
static ULONG hcdAwaitRunningReset(PXHCI_CORE hc, ULONG port, ULONG usb3,
                                  PULONG note)
{
    PXHCI_EXTENSION ext;
    ULONG portsc;
    ULONG waited;
    ULONG changes;

    ext = &hc->Hc;
    portsc = XhciReadPortsc(ext, port);
    waited = 0;
    while (waited < HCD_WARM_RESET_WAIT_MS && portsc != 0xFFFFFFFFUL &&
           (portsc & XHCI_PORTSC_PR) != 0) {
        (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host, HCD_POLL_STEP_MS);
        waited += HCD_POLL_STEP_MS;
        portsc = XhciReadPortsc(ext, port);
    }
    *note = XhciEnumNoteResetWait(port,
                                  portsc != 0xFFFFFFFFUL &&
                                      (portsc & XHCI_PORTSC_PR) == 0,
                                  waited);
    XHCI_DBG_VALUE("hcd: running reset waited out, prwait note", *note);
    if (portsc != 0xFFFFFFFFUL && (portsc & XHCI_PORTSC_PR) == 0) {
        changes = XHCI_PORTSC_PRC | (usb3 ? XHCI_PORTSC_WRC : 0);
        XhciWritePortsc(ext, port, XhciPortscClearChanges(portsc, changes));
        portsc = XhciReadPortsc(ext, port);
    }
    return portsc;
}

/* Reset a root port and wait for the xHC to finish it; the speed is read from
 * PORTSC once it has. A USB3 protocol port's reset is hot or warm by its
 * link's state (hcdUsb3ResetWrite), and completes with PRC - and WRC when warm
 * - and the link in U0. A reset already running is waited out first
 * (hcdAwaitRunningReset). Returns 1 when the port came back enabled; *after is
 * the last PORTSC read, for the port's note, and *prWait the running reset's
 * enum.port.prwait value, 0 when none was running. */
static ULONG hcdResetPort(PXHCI_CORE hc, PHCD_PORT p, PULONG speed,
                          PULONG after, PULONG prWait)
{
    PXHCI_EXTENSION ext;
    ULONG portsc;
    ULONG waited;
    ULONG wait;
    ULONG write;
    ULONG usb3;
    ULONG warm;
    ULONG ok;
    ULONG port;

    ext = &hc->Hc;
    port = p->PortId;
    usb3 = XhciPortIsUsb3(&ext->PortMap, port);
    *prWait = 0;
    portsc = XhciReadPortsc(ext, port);
    if (portsc != 0xFFFFFFFFUL && (portsc & XHCI_PORTSC_PR) != 0) {
        portsc = hcdAwaitRunningReset(hc, port, usb3, prWait);
    }
    *after = portsc;
    if (portsc == 0xFFFFFFFFUL || (portsc & XHCI_PORTSC_PR) != 0 ||
        (!usb3 && (portsc & XHCI_PORTSC_CCS) == 0)) {
        return 0;
    }
    wait = HCD_RESET_WAIT_MS;
    if (usb3) {
        write = hcdUsb3ResetWrite(hc, p, portsc, &wait);
        if (write == 0) {
            return 0;
        }
    } else {
        write = XhciPortscReset(portsc);
    }
    XhciWritePortsc(ext, port, write);
    for (waited = 0; waited < wait; waited += HCD_POLL_STEP_MS) {
        (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host, HCD_POLL_STEP_MS);
        portsc = XhciReadPortsc(ext, port);
        *after = portsc;
        if (portsc == 0xFFFFFFFFUL) {
            return 0;
        }
        if ((portsc & XHCI_PORTSC_PRC) != 0) {
            break;
        }
    }
    XhciWritePortsc(ext, port,
                    XhciPortscClearChanges(portsc, XHCI_PORTSC_PRC |
                                                       (usb3 ? XHCI_PORTSC_WRC
                                                             : 0)));
    if (usb3) {
        warm = 0;
        ok = XhciLinkResetDone(portsc, &warm);
        /* A hot reset asked for that the xHC carried out warm - after a failed
         * hot-reset handshake (4.19.5.1) - shows as WRC; counted from what was
         * observed, not from what was written, and whether or not the link
         * then trained: WRC has just been acknowledged, so this is the one
         * chance to see it. */
        if (warm && p->Link.LastReset == XHCI_LINK_ACT_HOT_RESET) {
            hc->Counters.SsResetsConverted++;
            XHCI_DBG_VALUE("hcd: hot reset converted to warm, port/ok",
                           (port << 8) | ok);
        }
        if (!ok) {
            XHCI_DBG_VALUE("hcd: SuperSpeed reset failed, PORTSC", portsc);
            return 0;
        }
    } else if ((portsc & XHCI_PORTSC_PRC) == 0 ||
               (portsc & XHCI_PORTSC_PED) == 0) {
        return 0;
    }
    *speed = (portsc & XHCI_PORTSC_SPEED_MASK) >> XHCI_PORTSC_SPEED_SHIFT;
    (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host, HCD_RESET_RECOVERY_MS);
    return 1;
}

static ULONG hcdPortConnected(PXHCI_CORE hc, PHCD_PORT p)
{
    ULONG portsc;
    ULONG status;
    ULONG change;

    if (p->Hub != NULL) {
        return HcdHubPortStatus(hc, p->Hub, p->Number, &status, &change) &&
               (status & XHCI_HUB_PORT_CONNECTION) != 0;
    }
    portsc = XhciReadPortsc(&hc->Hc, p->PortId);
    return portsc != 0xFFFFFFFFUL && (portsc & XHCI_PORTSC_CCS) != 0;
}

/* Reset the port the device is on - its root port, or its hub's port - and
 * read the speed class it came back at. */
static ULONG hcdPortReset(PXHCI_CORE hc, PHCD_PORT p,
                          PULONG speedClass)
{
    ULONG speed;
    ULONG after;
    ULONG prWait;

    if (p->Hub != NULL) {
        return HcdHubPortReset(hc, p->Hub, p->Number, speedClass);
    }
    speed = 0;
    *speedClass = XHCI_SPEED_UNKNOWN;
    /* No enumeration burst here to charge a note to: a running reset's wait
     * shows as the helper's debug trace only. */
    if (!hcdResetPort(hc, p, &speed, &after, &prWait)) {
        return 0;
    }
    (VOID)XhciPortSpeedClass(&hc->Hc.PortMap, p->PortId, speed, speedClass);
    return 1;
}

/*
 * A SuperSpeed device's link rank as the port's latest reset left it: on a
 * root port from PORTSC's speed, its PSI rate and PORTLI (XhciSsRootRank),
 * behind a SuperSpeed hub from the extended status that reset re-read
 * (XhciSsHubChildRank); XHCI_SS_RANK_UNKNOWN for a USB 2.0 device or path.
 * Thread only, powered.
 */
static ULONG hcdLinkRankNow(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PXHCI_EXTENSION ext;
    PHCD_PORT p;
    ULONG psiv;
    ULONG cls;
    ULONG kbps;
    ULONG plus;

    ext = &hc->Hc;
    if (dev->Location == 0 || dev->Location > HCD_PORT_COUNT) {
        return XHCI_SS_RANK_UNKNOWN;
    }
    p = &hc->Ports[dev->Location - 1];
    if (p->Hub != NULL) {
        if (!p->Hub->Usb3 || p->Hub->Device == NULL) {
            return XHCI_SS_RANK_UNKNOWN;
        }
        return XhciSsHubChildRank(p->Hub->Device->BosInfo.HasSuperSpeedPlus,
                                  &p->HubSsLink);
    }
    if (!XhciPortIsUsb3(&ext->PortMap, dev->Port)) {
        return XHCI_SS_RANK_UNKNOWN;
    }
    psiv = XHCI_PORTSC_GET_SPEED(XhciReadPortsc(ext, dev->Port));
    cls = XHCI_SPEED_UNKNOWN;
    kbps = 0;
    plus = 0;
    if (XhciPortSpeedClass(&ext->PortMap, dev->Port, psiv, &cls) !=
            XHCI_CAPS_OK ||
        cls != XHCI_SPEED_SUPER ||
        XhciPortRate(&ext->PortMap, dev->Port, psiv, &kbps, &plus) !=
            XHCI_CAPS_OK) {
        return XHCI_SS_RANK_UNKNOWN;
    }
    return XhciSsRootRank(kbps, XhciReadOp(ext, XHCI_OP_PORTLI(dev->Port)));
}

/*
 * RESET_PORT's hardware half (hcd_cfg.c), on a slot that is kept. The order is
 * the spec's: the Reset Device Command "is used by software to inform the xHC
 * that the USB Device associated with a Device Slot has been Reset (by ...
 * setting the Root Hub port PR flag ...)", and "Undefined behavior may occur
 * if this command is executed and the device associated with it is not
 * successfully reset" (xHCI 1.2 section 4.6.11; "Which Slot State each command
 * requires"). So the port reset comes first; Reset Device then takes the slot
 * from Addressed or Configured to Default, with USB address 0, Context Entries
 * 1 and every endpoint but EP0 Disabled; and Address Device with BSR = 0,
 * legal from Default (4.6.5), gives the device its address again on an EP0
 * ring started afresh. The Output Device Context and its DCBAA entry stay as
 * they are: unlike hcdAddress's slot, this one is the controller's already.
 * The caller has every endpoint at rest and its pipe paused ("Software should
 * stop all endpoint activity before issuing a Reset Device Command", 4.6.11),
 * EP0's queue empty. Returns 0 on any failure; a command that never answered
 * has requested the controller reset. Thread only, powered.
 */
ULONG HcdThreadReaddress(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         ULONG linkKeep)
{
    PXHCI_EXTENSION ext;
    PXHCI_HC_LAYOUT layout;
    XHCI_TRB trb;
    XHCI_LOCK_WORD oldIrql;
    PHCD_PORT p;
    ULONG ringOffset;
    ULONG control;
    ULONG portsc;
    ULONG speed;
    ULONG was;
    ULONG code;
    ULONG ok;

    ext = &hc->Hc;
    layout = &ext->Layout;
    speed = XHCI_SPEED_UNKNOWN;
    was = HcdDeviceSpeedClass(hc, dev);
    if (hcdHalted(hc) || dev->Ep0Stuck || dev->Location == 0 ||
        dev->Location > HCD_PORT_COUNT ||
        !hcdPortReset(hc, &hc->Ports[dev->Location - 1], &speed) ||
        speed != was) {
        XHCI_DBG_VALUE("hcd: reset port, port reset failed, speed", speed);
        return 0;
    }
    /* A SuperSpeed link can retrain to another rank on this reset - a warm one
     * above all - and the slot's Speed, Parent Hub Slot ID and Parent Port
     * Number (xHCI Table 6-6; HcdHubPlace) were placed for the old one.
     * Readdressing would carry them over stale, so a changed rank fails the
     * RESET_PORT, which drops the device to be enumerated afresh at the link
     * it now has. */
    if (was == XHCI_SPEED_SUPER) {
        speed = hcdLinkRankNow(hc, dev);
        if (speed != dev->SsLinkRank) {
            XHCI_DBG_VALUE("hcd: reset port, SS link rank changed, was/now",
                           (dev->SsLinkRank << 8) | speed);
            return 0;
        }
    }
    /* A root port's link recovered from SS.Inactive raised a connection change
     * of its own (CCS reads 0 there) with the reset's; acknowledged now, the
     * port connected and enabled in U0, so the final check sees only a change
     * after this. A hub port's warm reset clears its own
     * (XhciSsHubResetClears). */
    p = &hc->Ports[dev->Location - 1];
    if (linkKeep && p->Hub == NULL) {
        portsc = XhciReadPortsc(ext, p->PortId);
        if (portsc == 0xFFFFFFFFUL || (portsc & XHCI_PORTSC_CCS) == 0 ||
            (portsc & XHCI_PORTSC_PED) == 0 ||
            XHCI_PORTSC_GET_PLS(portsc) != XHCI_PLS_U0) {
            XHCI_DBG_VALUE("hcd: link keep, port not up after its reset",
                           portsc);
            return 0;
        }
        if ((portsc & XHCI_PORTSC_CHANGE_MASK) != 0) {
            XhciWritePortsc(ext, p->PortId,
                            XhciPortscClearChanges(
                                portsc, portsc & XHCI_PORTSC_CHANGE_MASK));
        }
    }
    code = 0;
    if (XhciTrbResetDevice(&trb, dev->SlotId) == XHCI_RING_OK) {
        code = hcdCommand(hc, &trb, &control);
    }
    if (code != XHCI_CC_SUCCESS) {
        XHCI_DBG_VALUE("hcd: reset port, Reset Device code", code);
        return 0;
    }
    if (XhciEp0RingOffset(layout, dev->SlotId, &ringOffset) !=
        XHCI_LAYOUT_OK) {
        return 0;
    }
    hcdZeroCommon(ext, ringOffset, layout->Ep0RingTrbs * XHCI_TRB_BYTES);
    /* Under the lock the event DPC reads EP0's ring and halt flag under;
     * the queue is empty, so no event of the old ring is still owed. */
    XhciControllerLockAcquire(ext, &oldIrql);
    ok = XhciRingInit(&dev->Ep0,
                      (volatile XHCI_TRB *)XhciCommonAt(ext, ringOffset),
                      XhciCommonPA(ext, ringOffset), layout->Ep0RingTrbs,
                      XHCI_RING_KIND_ENDPOINT) == XHCI_RING_OK &&
         dev->Ep0Queue.Count == 0;
    dev->Ep0Halted = 0;
    XhciControllerLockRelease(ext, oldIrql);
    if (!ok || !hcdBuildEp0Input(hc, dev, dev->Mps0, 1) ||
        XhciTrbAddressDevice(&trb, dev->SlotId,
                             XhciCommonPA(ext, layout->InputContextOffset),
                             0) != XHCI_RING_OK) {
        return 0;
    }
    code = hcdCommand(hc, &trb, &control);
    if (code == XHCI_CC_COMMAND_ABORTED) {
        /* EP0's rebuilt ring is the command's until the device's Disable Slot,
         * and the shared input context built for it is held until then (a left
         * one is held by its debt). The RESET_PORT fails; its fallback removes
         * the device, and no replay follows. */
        XhciControllerLockAcquire(ext, &oldIrql);
        hc->InputHeldSlot = dev->SlotId;
        XhciLogNoteLocked(ext, "cfg.input.held", dev->SlotId);
        XhciControllerLockRelease(ext, oldIrql);
    }
    if (code != XHCI_CC_SUCCESS) {
        XHCI_DBG_VALUE("hcd: reset port, Address Device code", code);
        return 0;
    }
    (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host, HCD_SETADDRESS_MS);
    return 1;
}

/*
 * CYCLE_PORT, or a RESET_PORT that failed: ask the thread to drop the device
 * on `port` - what an unplug does - if it is still the one PDO `serial` stands
 * for, so a request that arrives after the device has already gone and come
 * back does not drop its successor. Context: deferred or work.
 */
VOID HcdEnumCycle(PXHCI_CORE hc, ULONG port, ULONG serial)
{
    XHCI_LOCK_WORD oldIrql;

    if (port == 0 || port > HCD_PORT_COUNT || serial == 0) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->PortCycle[(port - 1) / 32UL] |= 1UL << ((port - 1) % 32UL);
    hc->PortCycleSerial[port - 1] = serial;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
}

/* hcd.h: CYCLE_PORT's request shape, taken by hcdRepresentService. Context:
 * deferred or work. */
VOID HcdEnumRepresent(PXHCI_CORE hc, ULONG port, ULONG serial)
{
    XHCI_LOCK_WORD oldIrql;

    if (port == 0 || port > HCD_PORT_COUNT || serial == 0) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->PortRepresent[(port - 1) / 32UL] |= 1UL << ((port - 1) % 32UL);
    hc->PortRepresentSerial[port - 1] = serial;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
}

/* hcd.h. The generation is read here, under the lock its writer takes
 * (hcdConnectGen), so the thread can tell a mark made for this device at
 * this location from one that outlived a connect or a disconnect. */
VOID HcdTolCycleMark(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG reason,
                     ULONG dci)
{
    ULONG gen;

    if (dev == NULL || !hc->Hc.Tol.Stats.Tolerance) {
        return;
    }
    gen = (dev->Location != 0 && dev->Location <= HCD_PORT_COUNT)
              ? hc->Ports[dev->Location - 1].ConnectGen
              : 0;
    if (XhciTolMarkSet(&dev->CycleMark, reason, dci, gen)) {
        XhciLogNoteLocked(&hc->Hc, "tol.cycle.mark",
                          (dev->SlotId << 16) | (dci << 8) | reason);
    }
    if (hc->ThreadEp0Dev == dev) {
        RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->XferDoneEvent);
    }
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
}

/* A connect or a disconnect fed at the location: its connect generation moves,
 * under the lock the cycle mark reads it under. An accepted departure or a new
 * enumeration also ends a deferred enumeration's obligation there; a raw
 * change the machine does not accept never comes here. Thread only. */
static VOID hcdConnectGen(PXHCI_CORE hc, PHCD_PORT p)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    p->ConnectGen++;
    p->ResumeDevice = NULL;
    hcdDeferDropLocked(hc, p);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/*
 * The thread's reading of a device's cycle mark: a halt with no TD confirmed
 * only by the endpoint's context read Halted or Error - one read per endpoint
 * named, counted, a stale one clearing the mark - and a refused code taken as
 * it stands. Returns the reason the device is to be cycled for,
 * XHCI_TOL_CYCLE_NONE for none; the mark is left for the cycle to take. The
 * context is in the common buffer, read under the lock the mark is set under.
 * Thread only.
 */
static ULONG hcdCycleResolve(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PXHCI_EXTENSION ext;
    PHCD_PIPE stream;
    XHCI_LOCK_WORD oldIrql;
    ULONG halted;
    ULONG reason;
    ULONG retryHead;
    ULONG token;
    ULONG dci;
    ULONG sid;

    ext = &hc->Hc;
    XhciControllerLockAcquire(ext, &oldIrql);
    if (!XhciTolMarkPending(&dev->CycleMark)) {
        XhciControllerLockRelease(ext, oldIrql);
        return XHCI_TOL_CYCLE_NONE;
    }
    halted = 0;
    for (dci = 1; dci < 32; dci++) {
        if ((dev->CycleMark.HaltDcis & (1UL << dci)) == 0) {
            continue;
        }
        ext->Tol.Stats.HaltReads++;
        /* Halted beside a live soft retry whose deferred TD is still the head
         * is that TD's Transaction Error, the retry's to recover; Error, or a
         * retry request that outlived its TD, is not (XhciTolHaltOwner). With
         * streams open, a live retry on any stream of the endpoint. */
        retryHead = 0;
        if (dci >= 2 && dev->Pipes[dci] != NULL &&
            XhciXferRetryPending(dev->Pipes[dci]->Queue, &token, NULL)) {
            retryHead = XhciXferRetryHeadIs(dev->Pipes[dci]->Queue, token);
        }
        for (sid = 1; dci >= 2 && dev->Pipes[dci] != NULL &&
                      dev->Pipes[dci]->Streams != NULL &&
                      sid <= dev->Pipes[dci]->Streams->Count && !retryHead;
             sid++) {
            stream = dev->Pipes[dci]->Streams->Pipe[sid];
            if (XhciXferRetryPending(stream->Queue, &token, NULL)) {
                retryHead = XhciXferRetryHeadIs(stream->Queue, token);
            }
        }
        if (XhciTolHaltOwner(hcdEpState(hc, dev, dci), retryHead) ==
            XHCI_TOL_HALT_CONFIRMED) {
            halted |= 1UL << dci;
        } else {
            ext->Tol.Stats.HaltStale++;
        }
    }
    reason = XhciTolMarkResolve(&dev->CycleMark, halted);
    XhciControllerLockRelease(ext, oldIrql);
    return reason;
}

/* hcd.h: the soft retry's service reads the mark through the same rule. */
ULONG HcdTolCycleResolve(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    return hcdCycleResolve(hc, dev);
}

/* The mark taken off the device as its cycle begins: the reason, the
 * generation it was made at; the mark cleared. Thread only. */
static ULONG hcdCycleTake(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          PULONG gen)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG reason;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    reason = XhciTolMarkResolve(&dev->CycleMark, 0);
    *gen = dev->CycleMark.Gen;
    XhciTolMarkInit(&dev->CycleMark);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return reason;
}

/* Whether the device on the port is still the one that PDO group stands
 * for (a lone device PDO's group is its serial). Thread only (dev->Host->Pdo's
 * writer). */
static ULONG hcdCycleOwns(PHCD_PORT p, ULONG serial)
{
    return p->Device != NULL && p->Device->Presented != 0 &&
           p->Device->PdoGroup == serial;
}

/* ----------------------------------------------------------------------- */
/* The executor                                                             */
/* ----------------------------------------------------------------------- */

/* A decoded class as the machine's speed: its default ID (xhci_enum.h).
 * 0 for a class the machine does not take, which fails the reset as a
 * speed failure. */
static ULONG hcdEnumSpeedOf(ULONG speedClass)
{
    switch (speedClass) {
    case XHCI_SPEED_LOW:
        return XHCI_ENUM_SPEED_LOW;
    case XHCI_SPEED_FULL:
        return XHCI_ENUM_SPEED_FULL;
    case XHCI_SPEED_HIGH:
        return XHCI_ENUM_SPEED_HIGH;
    case XHCI_SPEED_SUPER:
        return XHCI_ENUM_SPEED_SUPER;
    default:
        return 0;
    }
}

/* ----------------------------------------------------------------------- */
/* The hold of a send-back to USB 2.0: lookups and the identity read        */
/* ----------------------------------------------------------------------- */

/* The active hold on a SuperSpeed root port, or NULL. A Pending one is not
 * active yet: its port is served until the thread acts on it. Thread. */
static PHCD_HOLD hcdHoldOf(PXHCI_CORE hc, ULONG port)
{
    ULONG i;

    for (i = 0; i < HCD_MAX_HOLDS; i++) {
        if (hc->Holds[i].Used && !hc->Holds[i].Pending &&
            hc->Holds[i].Port == port) {
            return &hc->Holds[i];
        }
    }
    return NULL;
}

/* The active hold whose USB 2.0 companion is `port`, or NULL. Thread. */
static PHCD_HOLD hcdHoldCompanionOf(PXHCI_CORE hc, ULONG port)
{
    ULONG i;

    for (i = 0; i < HCD_MAX_HOLDS; i++) {
        if (hc->Holds[i].Used && !hc->Holds[i].Pending &&
            hc->Holds[i].Hold.Kind != XHCI_HOLD_NONE &&
            hc->Holds[i].Hold.Companion == port) {
            return &hc->Holds[i];
        }
    }
    return NULL;
}

/* ----------------------------------------------------------------------- */
/* The send-back's time-out                                                 */
/* ----------------------------------------------------------------------- */

/* The send-back's watch restarted: its companion was seen other than idle,
 * or the controller's power epoch moved. Thread. */
static VOID hcdHoldQuietStamp(PXHCI_CORE hc, PHCD_HOLD h)
{
    h->QuietAt = HcdTolNow(hc->Host);
    h->QuietEpoch = *(volatile ULONG *)&hc->PowerEpoch;
}

/* A device's serial as its PDO creation read it (HcdDeviceReadSerial), in the
 * form a refusal record compares (XHCI_HOLD_TO_SER_*, 10.7.4 item 5):
 * returned, with an ID's key in *key (0 for the other forms). A serial string
 * that is no instance id and one never read are both OTHER - an iSerialNumber
 * whose text is not known (a malformed reply is REFUSED as well). Reads the
 * device record only: deferred or work context (HcdHoldRequestUsb2 and
 * HcdHoldToRefuse call it under spin locks). */
static ULONG hcdHoldSerialForm(PHCD_USB_DEVICE dev, PULONG key)
{
    *key = 0;
    switch (dev->SerialState) {
    case HCD_SERIAL_OK:
        *key = XhciHoldToSerialKey(dev->SerialId, sizeof(dev->SerialId));
        return XHCI_HOLD_TO_SER_ID;
    case HCD_SERIAL_NONE:
        return XHCI_HOLD_TO_SER_NONE;
    case HCD_SERIAL_REFUSED:
    case HCD_SERIAL_FAILED:
        return XHCI_HOLD_TO_SER_OTHER;
    default:
        return XHCI_HOLD_TO_SER_UNKNOWN;
    }
}

/* Root port p's refusal record, or NULL for a port object that is no root
 * port. Thread. */
static PHCD_HOLD_TO hcdHoldToOf(PXHCI_CORE hc, PHCD_PORT p)
{
    if (p->Hub != NULL || p->PortId < 1 || p->PortId > XHCI_MAX_ROOT_PORTS) {
        return NULL;
    }
    return &hc->HoldTo[p->PortId - 1];
}

/* Root port p read physically empty or reported a connection change: a
 * LATCHED record is cleared (XhciHoldToDepart). Thread. */
static VOID hcdHoldToDepart(PXHCI_CORE hc, PHCD_PORT p)
{
    PHCD_HOLD_TO t;

    t = hcdHoldToOf(hc, p);
    if (t != NULL && t->State == XHCI_HOLD_TO_LATCHED) {
        t->State = XhciHoldToDepart(t->State);
        XhciLogNote(&hc->Hc, "hold.timeout.gone", p->PortId);
    }
}

/* A connect about to be fed to root port p's machine: an ARMED record
 * latches to it (XhciHoldToConnect). Thread. */
static VOID hcdHoldToConnect(PXHCI_CORE hc, PHCD_PORT p)
{
    PHCD_HOLD_TO t;

    t = hcdHoldToOf(hc, p);
    if (t != NULL && t->State == XHCI_HOLD_TO_ARMED) {
        t->State = XhciHoldToConnect(t->State);
        XhciLogNote(&hc->Hc, "hold.timeout.latched", p->PortId);
    }
}

ULONG HcdHoldToRefuse(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PHCD_HOLD_TO t;
    ULONG vidPid;
    ULONG refuse;
    ULONG match;
    ULONG form;
    ULONG key;

    if (dev == NULL || dev->Route != 0 || dev->Port < 1 ||
        dev->Port > XHCI_MAX_ROOT_PORTS) {
        return 0;
    }
    t = &hc->HoldTo[dev->Port - 1];
    if (t->State == XHCI_HOLD_TO_NONE) {
        return 0;
    }
    vidPid = (ULONG)dev->DeviceDesc[8] | ((ULONG)dev->DeviceDesc[9] << 8) |
             ((ULONG)dev->DeviceDesc[10] << 16) |
             ((ULONG)dev->DeviceDesc[11] << 24);
    form = hcdHoldSerialForm(dev, &key);
    match = XhciHoldToMatch(t->VidPid, t->SerialForm, t->SerialKey, vidPid,
                            form, key);
    if (match == XHCI_HOLD_TO_OTHER_UNIT && t->State == XHCI_HOLD_TO_LATCHED) {
        /* Another unit of the held model, its serial proving it (10.7.4
         * item 5): not the drive whose send-back timed out - the record
         * goes, and it is asked to the hold as any drive. */
        XhciLogNote(&hc->Hc, "hold.timeout.other",
                    (dev->Port << 8) | (t->SerialForm << 4) | form);
    }
    t->State = XhciHoldToCreate(t->State,
                                match == XHCI_HOLD_TO_MATCH ? 1UL : 0UL,
                                &refuse);
    XhciLogNote(&hc->Hc, "hold.timeout.create",
                (dev->Port << 8) | (refuse << 4) | t->State);
    return refuse;
}

/* A device whose 18-byte device descriptor was just read at any port of
 * the controller, root or hub: below SuperSpeed, one with the vendor and
 * product id a UAS send-back holds is that drive, or one of its model,
 * running at USB 2.0 elsewhere (a board that pairs its ports otherwise),
 * and that hold never times out. Thread. */
static VOID hcdHoldSeenElsewhere(PXHCI_CORE hc, PHCD_PORT p)
{
    PHCD_HOLD h;
    ULONG speed;
    ULONG vendor;
    ULONG product;
    ULONG i;

    if (p->Device == NULL) {
        return;
    }
    speed = HcdDeviceSpeedClass(hc, p->Device);
    if (speed != XHCI_SPEED_LOW && speed != XHCI_SPEED_FULL &&
        speed != XHCI_SPEED_HIGH) {
        return;
    }
    vendor = (ULONG)p->Device->DeviceDesc[8] |
             ((ULONG)p->Device->DeviceDesc[9] << 8);
    product = (ULONG)p->Device->DeviceDesc[10] |
              ((ULONG)p->Device->DeviceDesc[11] << 8);
    for (i = 0; i < HCD_MAX_HOLDS; i++) {
        h = &hc->Holds[i];
        if (!h->Used || h->Pending || h->Hold.Kind == XHCI_HOLD_NONE ||
            h->Reason != HCD_HOLD_REASON_UAS_NO_STREAMS ||
            h->SeenElsewhere || h->Hold.Held.Vendor != vendor ||
            h->Hold.Held.Product != product) {
            continue;
        }
        h->SeenElsewhere = 1;
        XhciLogNote(&hc->Hc, "hold.elsewhere",
                    (h->Port << 16) | (p->PortId & 0xFFFFUL));
    }
}

/*
 * A device's identity for a send-back to USB 2.0 (xhci_link.h): vendor and
 * product id from the device descriptor the enumeration kept, and the serial
 * string, read with the first language id string descriptor 0 lists (0409h
 * when that read fails). No serial index is a valid identity with no serial -
 * an unidentified hold; a failed serial read is an invalid one - likewise. The
 * reads are the thread's control transfers on the device's EP0 into the
 * scratch, which the caller has done with. Thread only, powered.
 */
static VOID hcdReadIdentity(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                            PXHCI_LINK_IDENTITY id)
{
    PUCHAR s;
    ULONG langid;
    ULONG bytes;
    ULONG index;
    ULONG n;
    ULONG i;

    id->Valid = 0;
    id->Vendor = 0;
    id->Product = 0;
    id->SerialLength = 0;
    for (i = 0; i < XHCI_LINK_SERIAL_CHARS; i++) {
        id->Serial[i] = 0;
    }
    if (dev == NULL) {
        return;
    }
    id->Vendor = (ULONG)dev->DeviceDesc[8] | ((ULONG)dev->DeviceDesc[9] << 8);
    id->Product = (ULONG)dev->DeviceDesc[10] |
                  ((ULONG)dev->DeviceDesc[11] << 8);
    index = (ULONG)dev->DeviceDesc[16];
    if (index == 0) {
        id->Valid = 1;
        return;
    }
    s = (PUCHAR)hc->ScratchVa;
    langid = 0x0409UL;
    bytes = 0;
    if (HcdThreadControl(hc, dev, 0x80, 6, (USHORT)0x0300, 0, 4, &bytes) &&
        bytes >= 4 && s[1] == 3 && s[0] >= 4) {
        langid = (ULONG)s[2] | ((ULONG)s[3] << 8);
    }
    bytes = 0;
    if (!HcdThreadControl(hc, dev, 0x80, 6, (USHORT)(0x0300UL | index),
                          (USHORT)langid, 255, &bytes) ||
        bytes < 2 || s[1] != 3 || (ULONG)s[0] > bytes || s[0] < 2) {
        return;
    }
    n = ((ULONG)s[0] - 2UL) / 2UL;
    id->SerialLength = n;
    for (i = 0; i < n && i < XHCI_LINK_SERIAL_CHARS; i++) {
        id->Serial[i] = (USHORT)((ULONG)s[2 + i * 2] |
                                 ((ULONG)s[3 + i * 2] << 8));
    }
    id->Valid = 1;
}

/*
 * The serial number string as an instance id, once per enumeration, before the
 * device's first PDO is built: dev->SerialState and dev->SerialId. No
 * iSerialNumber is NONE, with no request sent. Otherwise each try reads string
 * descriptor 0 for the first language id (0409h when the device STALLs it or
 * lists none) and then the serial string; a serial string that arrives is OK
 * when XhciFuncSerialId takes it and REFUSED when it does not - both the
 * device's own answer, the same at every plug. A try that does not get the
 * string (a STALL, an error, a request not sent) is made again,
 * HCD_SERIAL_READ_TRIES in all, 100 ms and then 400 ms after the try before,
 * and only when every try failed is the device FAILED - counted and traced,
 * never silent - and named by its location unless its root port remembers its
 * serial form, when HcdDeviceSerialDefer reads again: a device whose read
 * fails at one plug and not at the next changes devnode, and three fails in a
 * row is what it takes. A controller halted during a wait returns 0, as a
 * timeout. (The other way is a duplicate: a serial id a present PDO already
 * carries leaves the newcomer on the location form, hcd_pdo.c.) A timeout is
 * not retried: it set dev->Ep0Stuck and either requested the controller reset
 * or found the device leaving, and the reset or the departure takes the
 * device; 0 is returned and no PDO is made from it, so no location id is ever
 * given for want of a read the reset will repeat. Every other return is 1. The
 * reads use the scratch, which the caller has done with. Thread only, powered.
 */
#define HCD_SERIAL_READ_TRIES 3UL
#define HCD_SERIAL_READ_GAP1_MS 100UL
#define HCD_SERIAL_READ_GAP2_MS 400UL

ULONG HcdDeviceReadSerial(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PUCHAR s;
    ULONG langid;
    ULONG outcome;
    ULONG bytes;
    ULONG index;
    ULONG tries;

    if (dev->SerialState != HCD_SERIAL_UNREAD) {
        return 1;
    }
    dev->SerialId[0] = 0;
    index = (ULONG)dev->DeviceDesc[16];
    if (index == 0) {
        dev->SerialState = HCD_SERIAL_NONE;
        return 1;
    }
    s = (PUCHAR)hc->ScratchVa;
    for (tries = 0; tries < HCD_SERIAL_READ_TRIES; tries++) {
        if (tries != 0) {
            /* A try that did not bring the string is not repeated at once - a
             * device busy just after its reset gets the time; a halted
             * controller ends the read as a timeout does, with no PDO made
             * from it. */
            (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host,
                               tries == 1 ? HCD_SERIAL_READ_GAP1_MS
                                          : HCD_SERIAL_READ_GAP2_MS);
            if (hcdHalted(hc)) {
                return 0;
            }
        }
        langid = 0x0409UL;
        bytes = 0;
        outcome = HcdThreadControlOutcome(hc, dev, 0x80, 6, (USHORT)0x0300,
                                          0, 4, &bytes);
        if (dev->Ep0Stuck) {
            return 0;
        }
        if (outcome == HCD_CTL_DONE) {
            if (bytes >= 4 && s[1] == 3 && s[0] >= 4) {
                langid = (ULONG)s[2] | ((ULONG)s[3] << 8);
            }
        } else if (outcome != HCD_CTL_STALLED) {
            continue;
        }
        bytes = 0;
        outcome = HcdThreadControlOutcome(hc, dev, 0x80, 6,
                                          (USHORT)(0x0300UL | index),
                                          (USHORT)langid, 255, &bytes);
        if (dev->Ep0Stuck) {
            return 0;
        }
        if (outcome != HCD_CTL_DONE) {
            continue;
        }
        if (XhciFuncSerialId(s, bytes, dev->SerialId,
                             sizeof(dev->SerialId)) == XHCI_FUNC_OK) {
            dev->SerialState = HCD_SERIAL_OK;
            dev->SerialLang = langid;
            hc->SerialIdsTaken++;
        } else {
            dev->SerialId[0] = 0;
            dev->SerialState = HCD_SERIAL_REFUSED;
            hc->SerialIdsRefused++;
            XHCI_DBG_VALUE("hcd: serial string is no instance id, port",
                           dev->Port);
        }
        return 1;
    }
    dev->SerialState = HCD_SERIAL_FAILED;
    hc->SerialReadsFailed++;
    XHCI_DBG_VALUE("hcd: serial string not read, location id, port",
                   dev->Port);
    return 1;
}

/* hcd.h. Context: any. */
ULONG HcdDeviceVidPid(PHCD_USB_DEVICE dev)
{
    return ((ULONG)dev->DeviceDesc[8] << 16) |
           ((ULONG)dev->DeviceDesc[9] << 24) |
           (ULONG)dev->DeviceDesc[10] | ((ULONG)dev->DeviceDesc[11] << 8);
}

/* hcd.h. */
PXHCI_ID_PLACE HcdIdPlace(PXHCI_CORE hc, PHCD_PORT p, ULONG take)
{
    XHCI_TOPO_CHILD child;
    ULONG key;

    if (p == NULL) {
        return NULL;
    }
    if (p->Hub == NULL) {
        return &p->Id;
    }
    if (p->Hub->Device == NULL ||
        !XhciTopoChildOf(&hc->Hc.Topology, p->Hub->SlotId, p->Number,
                         &child) ||
        child.TooDeep) {
        return NULL;
    }
    key = XhciHubInstanceKey(child.RootPort, child.Route);
    return take ? XhciFuncIdPlaceTake(hc->IdPlaces, HCD_ID_PLACES, key,
                                      &hc->IdPlaceClock)
                : XhciFuncIdPlaceFind(hc->IdPlaces, HCD_ID_PLACES, key);
}

/* Whether a deferred arrival is to be given up rather than read again: the
 * controller halted, its thread stopping or its root hub gone, or the device's
 * path no longer holding the same connection. Each hub port above it, its own
 * first, read with GET_STATUS: no answer, not connected, not enabled, or a
 * connection change (XhciHubPortGone, which HcdHubPathPresent shares), or its
 * hub departing (Draining, or no device) - C_PORT_ENABLE alone is not taken: a
 * hub raises it when an error disabled the port (USB 2.0 11.24.2.7.2), which
 * PORT_ENABLE clear already says, and QEMU's hub model raises it at every port
 * reset as well, with the port enabled; then the root port the path starts at:
 * unreadable, not connected, not enabled, or a connection change. No change
 * bit is cleared: each is its port's own inspection's. An ancestor's departure
 * shows here though its teardown cannot run while this thread creates the
 * child. Thread only, powered. */
static ULONG hcdSerialDeferGone(PXHCI_CORE hc, PHCD_PORT p)
{
    PHCD_HUB hub;
    ULONG status;
    ULONG change;
    ULONG portsc;
    ULONG hops;

    if (hcdHalted(hc) || hc->ThreadStop || !hc->RootHubStarted) {
        return 1;
    }
    for (hops = 0; p != NULL && p->Hub != NULL; hops++) {
        hub = p->Hub;
        if (hops > XHCI_TOPO_MAX_TIER || hub->Draining ||
            hub->Device == NULL || hcdHalted(hc) ||
            !HcdHubPortStatus(hc, hub, p->Number, &status, &change) ||
            XhciHubPortGone(status, change)) {
            return 1;
        }
        p = hub->Upstream;
    }
    if (p == NULL) {
        return 1;
    }
    portsc = XhciReadPortsc(&hc->Hc, p->PortId);
    return portsc == 0xFFFFFFFFUL || (portsc & XHCI_PORTSC_CCS) == 0 ||
           (portsc & XHCI_PORTSC_PED) == 0 ||
           (portsc & XHCI_PORTSC_CSC) != 0;
}

/*
 * Identity across a re-enumeration, right after HcdDeviceReadSerial and before
 * anything of the device is configured: a non-hub device attached directly to
 * a root port or to a hub's port, with an iSerialNumber, whose read gave no
 * usable serial while its place (HcdIdPlace) remembers a group of its ids
 * answering the serial form, is read again in place - up to
 * HCD_SERIAL_DEFER_TRIES fresh reader runs, each after
 * HCD_SERIAL_DEFER_WAIT_MS, none started past HCD_SERIAL_DEFER_SPAN_MS from
 * the first wait, the connection and the controller checked again after every
 * wait and every run. XhciFuncSerialDefer decides; the port's latch makes a
 * failed arrival's own retry fail at once and lets the next connection be
 * published. HCD_SDEFER_GO: go on with dev->SerialState as it is now.
 * HCD_SDEFER_FAIL: every run spent, or the failure already latched for this
 * connection - no PDO. HCD_SDEFER_CANCEL: the connection or the controller
 * went meanwhile, or a reader returned 0 - no PDO, nothing latched or counted
 * as spent. Thread only, powered.
 */
#define HCD_SERIAL_DEFER_TRIES   3UL
#define HCD_SERIAL_DEFER_WAIT_MS 1000UL
#define HCD_SERIAL_DEFER_SPAN_MS 6000UL

ULONG HcdDeviceSerialDefer(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PXHCI_ID_PLACE place;
    PHCD_PORT p;
    ULONG covered;
    ULONG failed;
    ULONG vidPid;
    ULONG where;
    ULONG start;
    ULONG run;

    if (dev->Location == 0 || dev->Location > HCD_PORT_COUNT) {
        return HCD_SDEFER_GO;
    }
    p = &hc->Ports[dev->Location - 1];
    place = (p->Device == dev) ? HcdIdPlace(hc, p, 0) : NULL;
    if (place == NULL) {
        return HCD_SDEFER_GO;
    }
    covered = (dev->DeviceDesc[4] != XHCI_HUB_CLASS &&
               dev->DeviceDesc[16] != 0) ? 1UL : 0UL;
    failed = (dev->SerialState == HCD_SERIAL_FAILED ||
              dev->SerialState == HCD_SERIAL_REFUSED) ? 1UL : 0UL;
    vidPid = HcdDeviceVidPid(dev);
    where = dev->Location << 16;
    switch (XhciFuncSerialDefer(covered, failed, vidPid, place->VidPid,
                                place->Serial, place->Latch)) {
    case XHCI_FUNC_DEFER_YES:
        break;
    case XHCI_FUNC_DEFER_FAIL:
        XhciLogNote(&hc->Hc, "serial.defer.latched", where);
        XHCI_DBG_VALUE("hcd: serial deferral latched, no PDO, location",
                       dev->Location);
        return HCD_SDEFER_FAIL;
    default:
        return HCD_SDEFER_GO;
    }
    hc->SerialDeferrals++;
    place->Deferrals++;
    XhciLogNote(&hc->Hc, "serial.defer", where | dev->SerialState);
    XHCI_DBG_VALUE("hcd: serial read failed where its serial form was, "
                   "read again, location", dev->Location);
    start = HcdTolNow(hc->Host);
    for (run = 1; run <= HCD_SERIAL_DEFER_TRIES; run++) {
        (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host, HCD_SERIAL_DEFER_WAIT_MS);
        if (hcdSerialDeferGone(hc, p)) {
            XhciLogNote(&hc->Hc, "serial.defer.cancel", where | run);
            return HCD_SDEFER_CANCEL;
        }
        if (HcdTolNow(hc->Host) - start >
            HCD_SERIAL_DEFER_SPAN_MS / XHCI_TOL_TICK_MS) {
            break;
        }
        dev->SerialState = HCD_SERIAL_UNREAD;
        if (!HcdDeviceReadSerial(hc, dev) || hcdSerialDeferGone(hc, p)) {
            XhciLogNote(&hc->Hc, "serial.defer.cancel", where | run);
            return HCD_SDEFER_CANCEL;
        }
        XhciLogNote(&hc->Hc, "serial.defer",
                    where | (run << 8) | dev->SerialState);
        if (dev->SerialState == HCD_SERIAL_OK) {
            hc->SerialDeferOk++;
            XHCI_DBG_VALUE("hcd: serial read again, its own id, location",
                           dev->Location);
            return HCD_SDEFER_GO;
        }
    }
    if (hcdSerialDeferGone(hc, p)) {
        XhciLogNote(&hc->Hc, "serial.defer.cancel", where | run);
        return HCD_SDEFER_CANCEL;
    }
    hc->SerialDeferFailed++;
    place->Fails++;
    place->Latch = XHCI_FUNC_LATCH_FAILED;
    XhciLogNote(&hc->Hc, "serial.defer.fail", where | run);
    XHCI_DBG_VALUE("hcd: serial deferral spent, no PDO, location",
                   dev->Location);
    return HCD_SDEFER_FAIL;
}

/*
 * A PDO's device text into `out` (XHCI_TEXT_WCHARS): the first of the `count`
 * string indexes (XhciFuncTextIndexes) whose string XhciFuncText takes, in the
 * device's first language id, as the serial read takes it (0409h when string
 * descriptor 0 STALLs, lists none or is not read); `out` empty when none does,
 * which is "USB Device". A name is not worth a slow enumeration: a STALL or a
 * string with nothing to show is final, any other failure is tried
 * HCD_TEXT_READ_TRIES times in all, and an index that gave nothing is not
 * asked again for the device's other PDOs (`state`, zeroed by the caller once
 * per enumeration). A timeout returns 0, as the serial read's does: the reset
 * it requested takes the device. Every other return is 1. The reads use the
 * scratch. Thread only, powered.
 */
#define HCD_TEXT_READ_TRIES 2UL

ULONG HcdDeviceReadText(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                        const ULONG *indexes, ULONG count, ULONG flags,
                        PHCD_TEXT_READ state, WCHAR *out)
{
    PUCHAR s;
    ULONG outcome;
    ULONG answer;
    ULONG bytes;
    ULONG chars;
    ULONG index;
    ULONG tries;
    ULONG k;

    out[0] = 0;
    s = (PUCHAR)hc->ScratchVa;
    for (k = 0; k < count; k++) {
        index = indexes[k];
        if (index == 0 || index > 0xFFUL ||
            (state->Failed[index >> 5] & (1UL << (index & 31UL))) != 0) {
            continue;
        }
        if (!state->LangidRead) {
            state->Langid = 0x0409UL;
            for (tries = 0; tries < HCD_TEXT_READ_TRIES; tries++) {
                bytes = 0;
                outcome = HcdThreadControlOutcome(hc, dev, 0x80, 6,
                                                  (USHORT)0x0300, 0, 4,
                                                  &bytes);
                if (dev->Ep0Stuck) {
                    return 0;
                }
                if (outcome == HCD_CTL_STALLED) {
                    break;
                }
                if (outcome != HCD_CTL_DONE || bytes < 2 || s[1] != 3 ||
                    s[0] < 2) {
                    continue;
                }
                /* An empty list is the device's answer; a first id that
                 * did not arrive is a failed read and tried again. */
                if (s[0] < 4) {
                    break;
                }
                if (bytes >= 4) {
                    state->Langid = (ULONG)s[2] | ((ULONG)s[3] << 8);
                    break;
                }
            }
            state->LangidRead = 1;
        }
        for (tries = 0; tries < HCD_TEXT_READ_TRIES; tries++) {
            bytes = 0;
            outcome = HcdThreadControlOutcome(hc, dev, 0x80, 6,
                                              (USHORT)(0x0300UL | index),
                                              (USHORT)state->Langid, 255,
                                              &bytes);
            if (dev->Ep0Stuck) {
                return 0;
            }
            if (outcome == HCD_CTL_STALLED) {
                break;
            }
            if (outcome != HCD_CTL_DONE) {
                continue;
            }
            /* A descriptor that did not arrive whole is a failed read and
             * tried again; one with nothing to show is the device's own
             * answer. */
            answer = XhciFuncText(s, bytes, flags, out, XHCI_TEXT_WCHARS,
                                  &chars);
            if (answer == XHCI_FUNC_OK) {
                return 1;
            }
            if (answer != XHCI_FUNC_MALFORMED) {
                break;
            }
        }
        state->Failed[index >> 5] |= 1UL << (index & 31UL);
        XHCI_DBG_VALUE("hcd: no device text from string, port/index",
                       (dev->Port << 16) | index);
    }
    return 1;
}

/*
 * A device enumerating on the USB 2.0 companion of a held port, its device
 * descriptor just read: told to the hold, which matches it against the held
 * identity. Only an identified hold that has seen a companion connect asks,
 * and only a device with the held vendor and product id costs a serial read
 * - the one extra request on the USB 2.0 path, made only while such a hold
 * exists. The held device itself is the passive fallback to USB 2.0 seen from
 * the USB 2.0 side, counted as SsDevicesOnUsb2, which a BOS probe counted
 * before. Thread.
 */
static VOID hcdHoldCompanionSaw(PXHCI_CORE hc, PHCD_PORT p)
{
    XHCI_LINK_IDENTITY id;
    PHCD_HOLD h;
    ULONG others;
    ULONG i;

    if (p->Hub != NULL || p->Device == NULL) {
        return;
    }
    h = hcdHoldCompanionOf(hc, p->PortId);
    if (h == NULL || h->Hold.Kind != XHCI_HOLD_PAIRED ||
        !h->Hold.ConnectSeen || h->Hold.MatchSeen) {
        return;
    }
    id.Valid = 1;
    id.Vendor = (ULONG)p->Device->DeviceDesc[8] |
                ((ULONG)p->Device->DeviceDesc[9] << 8);
    id.Product = (ULONG)p->Device->DeviceDesc[10] |
                 ((ULONG)p->Device->DeviceDesc[11] << 8);
    id.SerialLength = 0;
    for (i = 0; i < XHCI_LINK_SERIAL_CHARS; i++) {
        id.Serial[i] = 0;
    }
    if (id.Vendor == h->Hold.Held.Vendor &&
        id.Product == h->Hold.Held.Product) {
        hcdReadIdentity(hc, p->Device, &id);
    }
    others = h->Hold.OthersSeen;
    XhciHoldCompanionIdentity(&h->Hold, &id);
    if (h->Hold.OthersSeen != others) {
        hc->Counters.HoldCompanionOthers++;
        XHCI_DBG_VALUE("hcd: hold, another device on the companion, port",
                       p->PortId);
    }
    if (h->Hold.MatchSeen) {
        hc->Counters.SsDevicesOnUsb2++;
        XHCI_DBG_VALUE("hcd: hold, the held device on its USB 2.0 path, port",
                       p->PortId);
    }
}

static VOID hcdEventInit(PXHCI_ENUM_EVENT e, ULONG kind, ULONG ok)
{
    e->Kind = kind;
    e->Ok = ok;
    e->Speed = 0;
    e->SlotId = 0;
    e->Bytes = 0;
    e->Value = 0;
}

/* ----------------------------------------------------------------------- */
/* A root port's enumeration notes (xhci_enum.h has the labels,             */
/* their packing and the budget). Each is called for a root port only.      */
/* Thread.                                                                  */
/* ----------------------------------------------------------------------- */

static VOID hcdNoteQuiet(PXHCI_CORE hc, PHCD_PORT p, ULONG charged)
{
    if (charged == XHCI_ENUM_NOTE_QUIET) {
        XhciLogNote(&hc->Hc, "enum.port.quiet", XhciEnumNoteQuiet(p->PortId));
    }
}

static VOID hcdNoteLook(PXHCI_CORE hc, PHCD_PORT p, ULONG value)
{
    ULONG charged;
    ULONG before;

    before = p->Notes.Suppressed;
    charged = XhciEnumNoteCharge(&p->Notes);
    /* a burst the budget refused, counted for the controller (design
     * record 0072, section 8) */
    hc->Counters.PortNotesSuppressed += p->Notes.Suppressed - before;
    if (charged == XHCI_ENUM_NOTE_YES) {
        XhciLogNote(&hc->Hc, "enum.port.look", value);
    }
    hcdNoteQuiet(hc, p, charged);
}

/* A reset's result, and on success the raw speed ID, its class, where its
 * meaning came from and its rate: what 35.0's dump could not say. */
static VOID hcdNoteReset(PXHCI_CORE hc, PHCD_PORT p, ULONG ok,
                         ULONG portsc, ULONG speedClass, ULONG prWait)
{
    PXHCI_EXTENSION ext;
    ULONG kbps;
    ULONG plus;
    ULONG before;

    ext = &hc->Hc;
    before = p->Notes.Suppressed;
    hcdNoteQuiet(hc, p, XhciEnumNoteBegin(&p->Notes));
    hc->Counters.PortNotesSuppressed += p->Notes.Suppressed - before;
    if (!XhciEnumNoteOn(&p->Notes)) {
        return;
    }
    if (prWait != 0) {
        XhciLogNote(ext, "enum.port.prwait", prWait);
    }
    XhciLogNote(ext, "enum.port.reset",
                XhciEnumNoteReset(p->PortId, ok, p->Enum.Retries, portsc));
    if (!ok) {
        return;
    }
    XhciLogNote(ext, "enum.port.speed",
                XhciEnumNoteSpeed(p->PortId, p->LinkPsiv, speedClass,
                                  XhciPortSpeedSource(&ext->PortMap,
                                                      p->PortId,
                                                      p->LinkPsiv)));
    kbps = 0;
    plus = 0;
    (VOID)XhciPortRate(&ext->PortMap, p->PortId, p->LinkPsiv, &kbps, &plus);
    XhciLogNote(ext, "enum.port.rate",
                XhciEnumNoteRate(p->PortId, kbps, plus));
}

static VOID hcdNoteFail(PXHCI_CORE hc, PHCD_PORT p, ULONG cause,
                        ULONG attempt, ULONG final)
{
    if (p->Hub == NULL && XhciEnumNoteOn(&p->Notes)) {
        XhciLogNote(&hc->Hc, "enum.port.fail",
                    XhciEnumNoteFail(p->PortId, cause, attempt, final));
    }
}

/* idVendor and idProduct of a device descriptor, as one word. */
static ULONG hcdVidPid(const UCHAR *d)
{
    return ((ULONG)d[9] << 24) | ((ULONG)d[8] << 16) | ((ULONG)d[11] << 8) |
           (ULONG)d[10];
}

/* The run stops at a controller halt; an attempt that made the High or Full
 * Speed BOS read is not made with it again this start. */
static VOID hcdBosHalt(PXHCI_CORE hc, PHCD_PORT p)
{
    if (XhciEnumBosHaltMemo(&p->Enum)) {
        XhciEnumBosMemoAdd(&hc->Usb2BosMemo, p->Usb2BosVidPid);
    }
}

/*
 * Carry out one action and describe its outcome as the next event.
 * Returns 0 when the action has no outcome to feed back.
 */
static ULONG hcdPerform(PXHCI_CORE hc, PHCD_PORT p,
                        const XHCI_ENUM_ACTION *act, PXHCI_ENUM_EVENT next)
{
    XHCI_ENUM_ACTION none;
    XHCI_TRB trb;
    ULONG control;
    ULONG code;
    ULONG speed;
    ULONG speedClass;
    ULONG bytes;
    ULONG after;
    ULONG prWait;
    ULONG ok;
    ULONG outcome;
    PUCHAR s;
    XHCI_LOCK_WORD oldIrql;

    s = (PUCHAR)hc->ScratchVa;
    switch (act->Kind) {
    case XHCI_ENUM_ACT_DEBOUNCE:
        if (p->Hub != NULL) {
            hcdEventInit(next, XHCI_ENUM_EV_DEBOUNCED,
                         HcdHubPortDebounce(hc, p->Hub, p->Number));
            return 1;
        }
        (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host, HCD_DEBOUNCE_MS);
        hcdEventInit(next, XHCI_ENUM_EV_DEBOUNCED, hcdPortConnected(hc, p));
        return 1;

    case XHCI_ENUM_ACT_RESET:
        /* A reset's end is a Port Status Change Event with no doorbell before
         * it: the poller is brought to its active period. */
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        HcdPollPromoteLocked(hc, 0);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        speed = 0;
        if (p->Hub != NULL) {
            /* The machine takes the default ID of the class the hub
             * reported; the slot's own ID is the root port protocol's,
             * looked up at Enable Slot (HcdHubPlace). */
            ok = HcdHubPortReset(hc, p->Hub, p->Number, &p->HubSpeedClass);
            speed = ok ? XhciHubEnumSpeed(p->HubSpeedClass) : 0;
        } else {
            /* The raw PSIV is kept for the Slot Context; the machine is
             * given the class the controller's PSI table decodes it to. */
            after = 0;
            prWait = 0;
            ok = hcdResetPort(hc, p, &speed, &after, &prWait);
            p->LinkPsiv = ok ? speed : 0;
            speedClass = XHCI_SPEED_UNKNOWN;
            if (ok) {
                (VOID)XhciPortSpeedClass(&hc->Hc.PortMap, p->PortId, speed,
                                         &speedClass);
            }
            hcdNoteReset(hc, p, ok, after, speedClass, prWait);
            speed = hcdEnumSpeedOf(speedClass);
        }
        hcdEventInit(next, XHCI_ENUM_EV_RESET_DONE, ok);
        next->Speed = speed;
        XHCI_DBG_VALUE("hcd: port reset, location/ok/speed",
                       (p->PortId << 16) | (ok << 8) | speed);
        return 1;

    case XHCI_ENUM_ACT_ENABLE_SLOT:
        hcdEventInit(next, XHCI_ENUM_EV_COMMAND_DONE, 0);
        if (XhciTrbEnableSlot(&trb, 0) != XHCI_RING_OK) {
            return 1;
        }
        code = hcdCommand(hc, &trb, &control);
        if (p->Hub == NULL && XhciEnumNoteOn(&p->Notes)) {
            /* The controller's answer, before this driver's own checks of
             * it: a slot refused below shows as the fail note's cause. */
            XhciLogNote(&hc->Hc, "enum.port.slot",
                        XhciEnumNoteSlot(p->PortId, code, p->Enum.Retries,
                                         code == XHCI_CC_SUCCESS
                                             ? XHCI_TRB_GET_SLOT_ID(control)
                                             : 0UL));
        }
        if (code == HCD_CMD_NOT_ADMITTED) {
            /* Refused at admission, nothing submitted - deferred, not
             * failed. */
            next->Value = XHCI_ENUM_SLOT_NOT_ADMITTED;
            XHCI_DBG_VALUE("hcd: enable slot not admitted, deferred, location",
                           p->PortId);
            return 1;
        }
        if (code == XHCI_CC_SUCCESS) {
            next->SlotId = XHCI_TRB_GET_SLOT_ID(control);
            if (next->SlotId == 0 || next->SlotId > XHCI_MAX_SLOTS ||
                hc->SlotDevice[next->SlotId] != NULL) {
                /* A slot id no record can take, or one a quarantined
                 * record still holds: the controller and this driver
                 * disagree, which only its reset settles. */
                next->SlotId = 0;
                HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_SLOT_ID, 0, p->PortId,
                                      1);
                return 1;
            }
            if (hcdDeviceNew(hc, p, next->SlotId,
                             p->Hub == NULL ? p->LinkPsiv : p->Enum.Speed) ==
                NULL) {
                /* The slot is enabled but unowned: give it back here, the
                 * machine never learns of it. */
                (VOID)hcdDisableSlotId(hc, next->SlotId);
                next->SlotId = 0;
                return 1;
            }
            p->Device = hc->SlotDevice[next->SlotId];
            if (p->Hub != NULL &&
                !HcdHubPlace(hc, p, p->HubSpeedClass, p->Device)) {
                /* No place to address it at: the slot goes back, and the
                 * machine fails as for no slot. */
                (VOID)hcdSubtreeGo(hc, p, HCD_GO_UNPLUG, 1);
                next->SlotId = 0;
                return 1;
            }
            hc->Counters.SlotsEnabled++;
            next->Ok = 1;
        }
        XHCI_DBG_VALUE("hcd: enable slot, code/slot", (code << 8) |
                                                          next->SlotId);
        return 1;

    case XHCI_ENUM_ACT_ADDRESS:
        ok = hcdAddress(hc, p, act->Mps0);
        hcdEventInit(next, XHCI_ENUM_EV_COMMAND_DONE, ok);
        XHCI_DBG_VALUE("hcd: address device, ok", ok);
        return 1;

    case XHCI_ENUM_ACT_EVALUATE:
        ok = hcdEvaluate(hc, p, act->Mps0);
        hcdEventInit(next, XHCI_ENUM_EV_COMMAND_DONE, ok);
        return 1;

    case XHCI_ENUM_ACT_GET_DEVICE:
        bytes = 0;
        ok = hcdGetDescriptor(hc, p->Device, HCD_DESC_DEVICE, act->Length,
                              &bytes);
        hcdEventInit(next, XHCI_ENUM_EV_TRANSFER_DONE, ok);
        next->Bytes = bytes;
        if (ok && bytes >= 8) {
            next->Value = s[7];
        }
#if defined(XHCI_FLAVOUR_QEMU)
        /* The test build's fault 20: a bad bMaxPacketSize0 at a root port. */
        if (ok && act->Length == 8UL && p->Hub == NULL &&
            XhciTestEnumDesc(hc, p->PortId)) {
            next->Value = 0;
        }
#endif
        if (ok && act->Length == XHCI_ENUM_DEVICE_DESC_BYTES &&
            bytes == XHCI_ENUM_DEVICE_DESC_BYTES) {
            /* bcdUSB, for the BOS decision. */
            next->Value = (ULONG)s[2] | ((ULONG)s[3] << 8);
        }
        /* Not behind a TT, whose EP0 cannot be withdrawn at a deadline
         * (hcdEp0Withdraw), and not a device whose read did not end cleanly
         * before (the memo). */
        p->Enum.Usb2Bos = hc->Usb2Bos && p->Device->TtSlot == 0 &&
                          !(ok && bytes == XHCI_ENUM_DEVICE_DESC_BYTES &&
                            XhciEnumBosMemoHas(&hc->Usb2BosMemo,
                                               hcdVidPid(s)));
        if (ok && bytes == XHCI_ENUM_DEVICE_DESC_BYTES) {
            hcdCopy(p->Device->DeviceDesc, s,
                         XHCI_ENUM_DEVICE_DESC_BYTES);
            XHCI_DBG_VALUE("hcd: device descriptor, idVendor/idProduct",
                           ((ULONG)s[9] << 24) | ((ULONG)s[8] << 16) |
                               ((ULONG)s[11] << 8) | (ULONG)s[10]);
            hcdHoldCompanionSaw(hc, p);
            hcdHoldSeenElsewhere(hc, p);
        }
        return 1;

    case XHCI_ENUM_ACT_GET_CONFIG:
    {
        ULONG capacity = act->Length;
        PUCHAR config = NULL;
        ULONG header = p->Enum.State == XHCI_ENUM_CONFIG9;

        if (!header) {
            config = (PUCHAR)RdcuSvcMemAlloc(capacity);
            if (config == NULL) {
                XhciLogNote(&hc->Hc, "enum.config.nomem", (ULONG)RDCU_E_NOMEM);
                hcdEventInit(next, XHCI_ENUM_EV_TRANSFER_DONE, 0);
                return 1;
            }
        }
        bytes = 0;
        ok = hcdGetConfig(hc, p->Device, capacity, &bytes);
        if (capacity > HCD_SCRATCH_CONTROL_BYTES) {
            s = (PUCHAR)hc->ConfigDmaVa;
        }
        hcdEventInit(next, XHCI_ENUM_EV_TRANSFER_DONE, ok);
        next->Bytes = bytes;
        if (ok && !header && bytes < capacity) {
            XhciLogNote(&hc->Hc, "enum.config.short", (capacity << 16) | bytes);
        }
        if (!ok || bytes < XHCI_ENUM_CONFIG_HEAD_BYTES || bytes > capacity ||
            s[0] < XHCI_ENUM_CONFIG_HEAD_BYTES || s[1] != HCD_DESC_CONFIGURATION) {
            XhciMemFree(config);
            next->Ok = 0;
            return 1;
        }
        if (header) {
            next->Value = (ULONG)s[2] | ((ULONG)s[3] << 8);
            if (next->Value > capacity) {
                return 1;
            }
            config = (PUCHAR)RdcuSvcMemAlloc(capacity);
            if (config == NULL) {
                XhciLogNote(&hc->Hc, "enum.config.nomem", (ULONG)RDCU_E_NOMEM);
                next->Ok = 0;
                return 1;
            }
        }
        XhciMemFree(p->Device->Config);
        p->Device->Config = config;
        hcdCopy(config, s, bytes);
        p->Device->ConfigLength = bytes;
        XHCI_DBG_VALUE("hcd: configuration descriptor, bytes", bytes);
        /* The Power tab cannot show a SuperSpeed device's current above
         * 510 mA, so the snapshot's log carries the exact one, after the
         * device's ids. */
        speedClass = HcdDeviceSpeedClass(hc, p->Device);
        if (speedClass == XHCI_SPEED_SUPER &&
            bytes > XHCI_DESC_OFF_MAX_POWER) {
            XhciLogNote(&hc->Hc, "dev.ss.vidpid",
                        ((ULONG)p->Device->DeviceDesc[9] << 24) |
                            ((ULONG)p->Device->DeviceDesc[8] << 16) |
                            ((ULONG)p->Device->DeviceDesc[11] << 8) |
                            (ULONG)p->Device->DeviceDesc[10]);
            XhciLogNote(&hc->Hc, "dev.ss.maxpower.ma",
                        XhciDescMaxPowerMa(s[XHCI_DESC_OFF_MAX_POWER],
                                           speedClass));
        }
        return 1;
    }

    case XHCI_ENUM_ACT_GET_BOS:
        /* SuperSpeed: the head for wTotalLength, then the whole, kept with
         * what XhciPipeParseBos made of it. A failure of either read is
         * counted and the machine goes on without it. At High and Full Speed
         * the read is the door's: a device that never answers is withdrawn
         * from EP0 at the deadline rather than reset with the controller, and
         * a failure leaves a log note, not the SuperSpeed counter. */
        bytes = 0;
        if (p->Enum.Speed == XHCI_ENUM_SPEED_SUPER) {
            ok = hcdGetDescriptor(hc, p->Device, HCD_DESC_BOS, act->Length,
                                  &bytes);
            outcome = ok ? HCD_CTL_DONE : HCD_CTL_FAILED;
        } else {
            p->Usb2BosVidPid = hcdVidPid(p->Device->DeviceDesc);
            outcome = HcdThreadControlDoor(hc, p->Device,
                                           (USHORT)(HCD_DESC_BOS << 8), 0,
                                           act->Length, &bytes);
            ok = outcome == HCD_CTL_DONE;
        }
        hcdEventInit(next, XHCI_ENUM_EV_TRANSFER_DONE, ok);
        next->Bytes = bytes;
        if (ok && act->Length == XHCI_ENUM_BOS_HEAD_BYTES && bytes >= 4) {
            next->Value = (ULONG)s[2] | ((ULONG)s[3] << 8);
        }
        if (p->Enum.Speed != XHCI_ENUM_SPEED_SUPER) {
            XhciLogNote(&hc->Hc, "enum.bos.usb2", (bytes << 8) | outcome);
            if (outcome != HCD_CTL_DONE && outcome != HCD_CTL_STALLED &&
                outcome != HCD_CTL_ABANDONED) {
                XhciEnumBosMemoAdd(&hc->Usb2BosMemo, p->Usb2BosVidPid);
            }
        }
        if (act->Length == XHCI_ENUM_BOS_HEAD_BYTES) {
            if ((!ok || bytes < XHCI_ENUM_BOS_HEAD_BYTES ||
                 next->Value < XHCI_ENUM_BOS_HEAD_BYTES) &&
                p->Enum.Speed == XHCI_ENUM_SPEED_SUPER) {
                hc->Counters.SsBosMissing++;
            }
            return 1;
        }
        if (!ok || bytes != act->Length ||
            XhciPipeParseBos(s, bytes, &p->Device->BosInfo) !=
                XHCI_PIPE_OK) {
            if (p->Enum.Speed == XHCI_ENUM_SPEED_SUPER) {
                hc->Counters.SsBosMissing++;
            }
            return 1;
        }
        XhciMemFree(p->Device->Bos);
        p->Device->Bos = (PUCHAR)RdcuSvcMemAlloc(bytes);
        p->Device->BosLength = 0;
        if (p->Device->Bos != NULL) {
            hcdCopy(p->Device->Bos, s, bytes);
            p->Device->BosLength = bytes;
        }
        XHCI_DBG_VALUE("hcd: BOS, bytes/capabilities",
                       (bytes << 8) | p->Device->BosInfo.Capabilities);
        return 1;

    case XHCI_ENUM_ACT_CREATE_PDO:
        if (p->Device->DeviceDesc[4] == XHCI_HUB_CLASS) {
            /* A hub is the bus's: brought up here, it is Present with nothing
             * PnP must start before the bus serves it, so the machine is told
             * its PDO exists and has started at once. A SuperSpeed hub is one
             * too; its USB 2.0 half is a separate hub on the companion port.
             * Each half is also presented as a devnode, a PDO bound to this
             * driver as a hub FDO, created now - after the hub's own bring-up
             * and before any port of it is looked at, so every device behind
             * it names it as its parent. A PDO that cannot be created costs
             * only the presentation: the devices behind it are presented under
             * the next hub up. */
            ok = HcdHubStart(hc, p, p->Device);
            hcdEventInit(next, XHCI_ENUM_EV_PDO_CREATED, ok);
            if (!ok) {
                return 1;
            }
            if (HcdDevicePdoCreate(hc->Host, p->Device) < 0) {
                XHCI_DBG_VALUE("hcd: hub PDO not created, location",
                               p->PortId);
            }
            hcdCreateLate(hc, p->Device, 1);
            /* The port enumerated: a later give-up of it starts its re-arm
             * waits from the first (hcd_hub.c). */
            p->HubSsRearms = 0;
            XhciEnumNoteRefill(&p->Notes);
            (VOID)XhciEnumStep(&p->Enum, next, &none);
            hcdEventInit(next, XHCI_ENUM_EV_PDO_STARTED, 1);
            XHCI_DBG_VALUE("hcd: hub enumerated at location", p->PortId);
            return 1;
        }
        hcdEventInit(next, XHCI_ENUM_EV_PDO_CREATED,
                     HcdDevicePdoCreate(hc->Host, p->Device) >= 0);
        hcdCreateLate(hc, p->Device, next->Ok);
        XHCI_DBG_VALUE("hcd: device enumerated at location", p->PortId);
        if (next->Ok) {
            p->HubSsRearms = 0;
            /* An enumerated port's notes have their budget back (meaningless
             * on a hub's port, which writes none). */
            XhciEnumNoteRefill(&p->Notes);
        }
        /* A device the UAS path asked to send back to USB 2.0 (hcd_pdo.c,
         * HoldAsked) has no PDO yet: the machine waits in Present for the hold
         * service - whose disconnect takes it as an unplug, or whose refusal
         * creates its PDOs and so starts the real handshake
         * (hcdHoldResolve). */
        return 1;

    case XHCI_ENUM_ACT_DISABLE_SLOT:
        (VOID)hcdSubtreeGo(hc, p, HCD_GO_UNPLUG, 1);
        return 0;

    case XHCI_ENUM_ACT_REPORT_GONE:
        /* The machine waits in Gone for that PDO's deletion (AwaitSerial,
         * checked on PortPdoRemoved or by the Gone-ticket sweep) and for
         * a departed hub's subtree (AwaitHub), unless both went at once. */
        p->AwaitSerial = hcdSubtreeGo(hc, p, HCD_GO_UNPLUG, 1);
        if (p->AwaitSerial != 0 || p->AwaitHub != NULL) {
            return 0;
        }
        hcdEventInit(next, XHCI_ENUM_EV_PDO_REMOVED, 1);
        return 1;

    default:
        return 0;
    }
}

static VOID hcdPortInspectAgain(PXHCI_CORE hc, PHCD_PORT p);
/* hcdLinkKeep's outcomes: not attempted (the inspection goes on as before),
 * restored, or failed with the device's cycle asked; ASK is the root
 * inspection's own mark that L1's sample allows one. */
#define HCD_LKEEP_NONE      0UL
#define HCD_LKEEP_KEPT      1UL
#define HCD_LKEEP_FAILED    2UL
#define HCD_LKEEP_ASK       3UL
static ULONG hcdLinkKeep(PXHCI_CORE hc, PHCD_PORT p);
static ULONG hcdTimerFired(PXHCI_DEADLINE t);

/* A hub port deferred for the first answer, remembered by its physical path -
 * the hub's root port and Route String and the port's number - so the recovery
 * a halt brings, which frees the hub object and builds it again, keeps it
 * deferred (HcdHubStart). A full table defers nothing more by path. Thread
 * only. */
static VOID hcdSettleRememberHubPort(PXHCI_CORE hc, PHCD_PORT p)
{
    PHCD_USB_DEVICE hubDev;
    ULONG i;

    if (p->Hub == NULL || p->Hub->Device == NULL) {
        return;
    }
    hubDev = p->Hub->Device;
    if (HcdEnumSettleDeferredAt(hc, hubDev->Port, hubDev->Route, p->Number)) {
        return;
    }
    for (i = 0; i < HCD_SETTLE_DEFER_HUB; i++) {
        if (hc->SettleDeferHub[i].RootPort == 0) {
            hc->SettleDeferHub[i].RootPort = hubDev->Port;
            hc->SettleDeferHub[i].Route = hubDev->Route;
            hc->SettleDeferHub[i].Number = p->Number;
            return;
        }
    }
    /* The table is full: every hub port a rebuild numbers is taken as
     * deferred until the settle, rather than this one forgotten. */
    hc->SettleDeferHubFull = 1;
}

/* Whether the hub port at that path is deferred for the first answer. A
 * hub's bring-up asks it of each port it numbers (HcdHubStart). Thread
 * only. */
ULONG HcdEnumSettleDeferredAt(PXHCI_CORE hc, ULONG rootPort, ULONG route,
                              ULONG number)
{
    ULONG i;

    if (hc->SettleDeferHubFull) {
        return 1;
    }
    for (i = 0; i < HCD_SETTLE_DEFER_HUB; i++) {
        if (hc->SettleDeferHub[i].RootPort != 0 &&
            hc->SettleDeferHub[i].RootPort == rootPort &&
            hc->SettleDeferHub[i].Route == route &&
            hc->SettleDeferHub[i].Number == number) {
            return 1;
        }
    }
    return 0;
}
/* Whether a first answer waits for the settle: a generation asked for and not
 * yet settled. Context: deferred or work, controller lock released. */
static ULONG hcdSettleOutstanding(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG outstanding;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    outstanding = !XhciEnumSettleReached(hc->SettleDone, hc->SettleAsked);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return outstanding;
}

/* Run the machine from one event until it asks for nothing, retrying from
 * Reset after a failure while the port still reads connected - once on a
 * root port, and on a hub's port until XHCI_HUB_PORT_ATTEMPTS attempts have
 * failed, when the port is disabled at the hub and left so until its next
 * connect change (section 10.2 step 7). A halted controller (hcdHalted)
 * ends the run where it stands; the invalidation that follows the recovery
 * settles the port from any state.
 *
 * An attempt abandoned for a device cycle - a control transfer that returned
 * HCD_CTL_ABANDONED, seen as the device's CycleAbandon before it has a PDO, or
 * the run fed XHCI_ENUM_EV_ABANDONED by the cycle service - is not a failure:
 * the outcome is replaced by XHCI_ENUM_EV_ABANDONED, so no continuation and no
 * retry follows, and the slot goes back by the subtree teardown the machine's
 * DISABLE_SLOT runs. Then, once per run - the run is the attempt, and
 * `abandoned` its done-once mark - the pre-PDO cycle's handler
 * (hcdCycleAfter): the location charged once and, when the budget allows and
 * the location still reads connected, 1 returned for the caller to feed a
 * CONNECT to the now-Empty machine. 0 otherwise.
 */
static ULONG hcdCycleAfter(PXHCI_CORE hc, PHCD_PORT p);

/* The device the port's attempt holds gave its control transfers up for a
 * cycle before it had a PDO. Thread only. */
static ULONG hcdRunAbandoned(PHCD_PORT p)
{
    return p->Device != NULL && p->Device->CycleAbandon &&
           p->Device->Presented == 0;
}

static VOID hcdUnansweredHold(PXHCI_CORE hc, PHCD_PORT p);

static ULONG hcdRun(PXHCI_CORE hc, PHCD_PORT p, XHCI_ENUM_EVENT event)
{
    XHCI_ENUM_ACTION act;
    ULONG retries;
    XHCI_DEADLINE budget;
    ULONG guard;
    ULONG armed;
    ULONG deferring;
    ULONG cause;
    ULONG attempt;
    ULONG abandoned;
    ULONG reconnect;
    ULONG gen;
    PXHCI_ID_PLACE idPlace;

    retries = (p->Hub != NULL) ? XHCI_HUB_PORT_ATTEMPTS - 1UL
                               : XHCI_ENUM_RETRIES;
    abandoned = (event.Kind == XHCI_ENUM_EV_ABANDONED) ? 1UL : 0UL;
    p->TolUnanswered = 0;
    /* The per-port budget: a relative timer, as the answer's deadline,
     * unaffected by a change of the system time. */
    armed = 0;
    if (hc->SettlePortMs != 0) {
        XhciDeadlineInit(&budget);
        (VOID)XhciDeadlineArm(&budget, hc->SettlePortMs);
        armed = 1;
    }
    deferring = 0;

    for (guard = 0; guard < 64; guard++) {
        /* An outcome is always fed back before the run can stop: a halt is
         * looked for only between the machine's step and the next action, so a
         * PDO just created is recorded (PdoExists) and the invalidation that
         * follows takes the port to Gone, not Empty. */
        (VOID)XhciEnumStep(&p->Enum, &event, &act);
        if (act.Kind != XHCI_ENUM_ACT_NONE && hcdHalted(hc)) {
            hcdBosHalt(hc, p);
            break;
        }
        if (!deferring && act.Kind != XHCI_ENUM_ACT_NONE &&
            act.Kind != XHCI_ENUM_ACT_CREATE_PDO &&
            act.Kind != XHCI_ENUM_ACT_DISABLE_SLOT &&
            act.Kind != XHCI_ENUM_ACT_REPORT_GONE &&
            armed && hcdTimerFired(&budget) && hcdSettleOutstanding(hc)) {
            /* Past its budget while a first answer waits: the attempt is given
             * up as an unplug gives it up - the slot back, the machine to
             * Empty - and the port looked at again once no first answer waits.
             * Checked between steps only, so one step's own timeout can carry
             * a port past it. */
            XHCI_DBG_VALUE("hcd: settle, port over its budget, location",
                           p->PortId);
            deferring = 1;
            hcdEventInit(&event, XHCI_ENUM_EV_DISCONNECT, 1);
            continue;
        }
        if (act.Kind == XHCI_ENUM_ACT_NONE ||
            !hcdPerform(hc, p, &act, &event)) {
            if (p->Enum.State != XHCI_ENUM_FAILED) {
                break;
            }
            /* An attempt its device left unanswered fails with that cause,
             * retried once from a port reset at most. */
            if (p->TolUnanswered) {
                p->TolUnanswered = 0;
                (VOID)XhciEnumUnanswered(&p->Enum);
            }
            cause = p->Enum.FailCause;
            attempt = p->Enum.Retries;
            if (hcdHalted(hc) || !hcdPortConnected(hc, p)) {
                if (hcdHalted(hc)) {
                    hcdBosHalt(hc, p);
                }
                hcdNoteFail(hc, p, cause, attempt, 1);
                break;
            }
            /* A creation its serial deferral failed is not retried on this
             * connection; the port waits in Failed for a new one, which
             * hcdFeed lets through - a hub's port left enabled, not given up,
             * so a SuperSpeed hub port's re-arm cannot bring one with no
             * replug. */
            idPlace = (cause == XHCI_ENUM_FAIL_PDO) ? HcdIdPlace(hc, p, 0)
                                                    : NULL;
            if (idPlace != NULL &&
                idPlace->Latch == XHCI_FUNC_LATCH_FAILED) {
                hcdNoteFail(hc, p, cause, attempt, 1);
                XHCI_DBG_VALUE("hcd: enumeration failed, port/cause",
                               (p->PortId << 16) | cause);
                break;
            }
            (VOID)XhciEnumRetryUpTo(&p->Enum,
                                    XhciEnumRetriesFor(cause, retries), &act);
            hcdNoteFail(hc, p, cause, attempt,
                        act.Kind == XHCI_ENUM_ACT_NONE);
            if (act.Kind == XHCI_ENUM_ACT_NONE) {
                XHCI_DBG_VALUE("hcd: enumeration failed, port/cause",
                               (p->PortId << 16) | p->Enum.FailCause);
                if (cause == XHCI_ENUM_FAIL_DEFERRED) {
                    /* No retry and no give-up - a hub's port stays enabled -
                     * but an obligation to look again once admission opens
                     * (hcdDeferService). */
                    hcdDeferTake(hc, p);
                    break;
                }
                if (cause == XHCI_ENUM_FAIL_UNANSWERED) {
                    hcdUnansweredHold(hc, p);
                }
                if (p->Hub == NULL && p->HoldRecoverFails != 0) {
                    /* Refused in place after a failed recreation and now
                     * failed for good: the same give-up (hcdHoldResolve). */
                    hc->HoldRecoverGiveUps++;
                }
                if (p->Hub != NULL && !p->Hub->Draining &&
                    p->Hub->Device != NULL) {
                    (VOID)HcdHubPortDisable(hc, p->Hub, p->Number);
                }
                break;
            }
            if (!hcdPerform(hc, p, &act, &event)) {
                break;
            }
        }
        if (!abandoned && hcdRunAbandoned(p)) {
            /* The outcome just produced is not fed: the attempt was
             * abandoned for a cycle, and the mark is the cycle's now. */
            abandoned = 1;
            p->CycleReason = hcdCycleTake(hc, p->Device, &gen);
            hcdEventInit(&event, XHCI_ENUM_EV_ABANDONED, 1);
        }
    }
    reconnect = 0;
    if (abandoned) {
        reconnect = hcdCycleAfter(hc, p);
    }
    if (deferring || (hcdHalted(hc) && !p->SettleDeferred &&
                      hcdSettleOutstanding(hc))) {
        /* Fairness for the first answer: a port past its budget, or one whose
         * command or transfer never completed - a 5 s wait and a recovery
         * already, which looked at first again after the rescan would cost
         * them again before any port after it - waits until no first answer
         * does (HcdEnumService). Its look is owed meanwhile: a root port's in
         * PortChange (the recovery's invalidation owes every one), a hub
         * port's in its hub's Changed. */
        if (deferring) {
            if (p->Hub == NULL) {
                hcdPortInspectAgain(hc, p);
            } else {
                p->Hub->Changed |= 1UL << p->Number;
            }
        }
        hcdSettleRememberHubPort(hc, p);
        p->SettleDeferred = 1;
        hc->SettleDeferredNow = 1;
        hc->SettleDeferrals++;
        XHCI_DBG_VALUE("hcd: settle, port deferred, location", p->PortId);
    }
    if (armed) {
        XhciDeadlineStop(&budget);
    }
    if (p->Hub == NULL) {
        if (XhciEnumNoteOn(&p->Notes)) {
            XhciLogNote(&hc->Hc, "enum.port.end",
                        XhciEnumNoteEnd(p->PortId, p->Enum.State,
                                        p->Enum.FailCause, p->Enum.Retries));
        }
        XhciEnumNoteFinish(&p->Notes);
    }
    return reconnect;
}

/* Feed the port's machine one event and run it. A disconnect, a cycle's
 * abandonment, and a connect that starts an enumeration (from Empty or Failed;
 * one the machine ignores leaves its device as it was), move the location's
 * connect generation. A pre-PDO cycle's CONNECT is fed here, after the run
 * that cycled, so no run nests in another; each one was charged to the
 * location's budget, which bounds them before the guard does. */
static VOID hcdFeed(PXHCI_CORE hc, PHCD_PORT p, ULONG kind)
{
    XHCI_ENUM_EVENT event;
    PXHCI_ID_PLACE idPlace;
    ULONG guard;

    if (kind == XHCI_ENUM_EV_DISCONNECT || kind == XHCI_ENUM_EV_ABANDONED ||
        (kind == XHCI_ENUM_EV_CONNECT &&
         (p->Enum.State == XHCI_ENUM_EMPTY ||
          p->Enum.State == XHCI_ENUM_FAILED))) {
        hcdConnectGen(hc, p);
    }
    /* A connection that starts an enumeration after a spent serial deferral -
     * a replug, or a recovery's re-enumeration - is published whatever its
     * read gives; the machine's own retry of the failed connection never comes
     * here. */
    idPlace = (kind == XHCI_ENUM_EV_CONNECT &&
               (p->Enum.State == XHCI_ENUM_EMPTY ||
                p->Enum.State == XHCI_ENUM_FAILED))
                  ? HcdIdPlace(hc, p, 0)
                  : NULL;
    if (idPlace != NULL && idPlace->Latch == XHCI_FUNC_LATCH_FAILED) {
        idPlace->Latch = XHCI_FUNC_LATCH_BYPASS;
        XhciLogNote(&hc->Hc, "serial.defer.bypass", p->PortId << 16);
    }
    hcdEventInit(&event, kind, 1);
    for (guard = 0; hcdRun(hc, p, event) && guard < XHCI_TOL_REENUMS;
         guard++) {
        XHCI_DBG_VALUE("hcd: pre-PDO cycle, connect fed again, location",
                       p->PortId);
        hcdConnectGen(hc, p);
        hcdEventInit(&event, XHCI_ENUM_EV_CONNECT, 1);
    }
}

/*
 * The pre-PDO cycle's handler, once per attempt (hcdRun), after
 * XHCI_ENUM_EV_ABANDONED's teardown - the slot disabled, the device record and
 * its DCBAA entry freed, as an ordinary failure's teardown does - left the
 * location's own machine Empty with its slot and device cleared (or Gone, for
 * a hub whose devnode exists): the location charged once, counted by the
 * mark's reason, and 1 returned when a CONNECT is to be fed - the charge
 * allowed, the machine Empty and the location still reading connected as
 * hcdPortConnected reads it (CCS at a root port, the hub's port status at a
 * hub's), with no over-current episode or send-back hold at a root port. A
 * refused charge holds the location: the device stays gone. Thread only.
 */
static ULONG hcdCycleAfter(PXHCI_CORE hc, PHCD_PORT p)
{
    PXHCI_EXTENSION ext;
    ULONG reason;
    ULONG charged;
    ULONG connected;
    ULONG empty;

    ext = &hc->Hc;
    reason = p->CycleReason;
    p->CycleReason = XHCI_TOL_CYCLE_NONE;
    if (reason >= XHCI_TOL_CYCLE_REASONS) {
        reason = XHCI_TOL_CYCLE_NONE;
    }
    charged = HcdTolLocCharge(hc, p, XHCI_TOL_CHARGE_REENUM);
    if (charged) {
        ext->Tol.Stats.Cycles[reason]++;
        ext->Tol.Stats.CyclesPrePdo++;
    } else {
        ext->Tol.Stats.CyclesRefused++;
    }
    XhciLogNote(ext, "tol.cycle.prepdo",
                (p->PortId << 16) | (charged << 8) | reason);
    empty = (p->Enum.State == XHCI_ENUM_EMPTY && p->Device == NULL) ? 1UL
                                                                    : 0UL;
    connected = 0;
    if (charged && empty && !hcdHalted(hc) &&
        (p->Hub != NULL ||
         (p->TolOc.Phase == XHCI_TOL_OC_NONE &&
          hcdHoldOf(hc, p->PortId) == NULL))) {
        connected = hcdPortConnected(hc, p);
    }
    return XhciTolCycleReconnect(charged, empty, connected);
}

static VOID hcdHoldResolve(PXHCI_CORE hc, PHCD_PORT p, ULONG portsc);

/* Root port p owed an inspection at the next pass (its PortChange bit),
 * whatever raised it. Thread. */
static VOID hcdPortInspectAgain(PXHCI_CORE hc, PHCD_PORT p)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->PortChange[(p->PortId - 1) / 32UL] |= 1UL << ((p->PortId - 1) % 32UL);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/*
 * An inspection of root port p that read PORTSC as all ones, at any of its
 * reads. Unreadable says nothing: whatever the inspection was owed - a change,
 * a refused send-back to settle, a re-inspection asked for - is owed again at
 * the next pass, until an inspection completes on readable reads; a port that
 * stays unreadable hands the controller to recovery, whose invalidation
 * settles every port. An unreadable PORTSC never drops pending port work.
 * Thread.
 */
static VOID hcdPortUnreadable(PXHCI_CORE hc, PHCD_PORT p)
{
    if (++p->Unreadable == HCD_PORT_UNREADABLE_PASSES) {
        XHCI_DBG_VALUE("hcd: PORTSC unreadable, recovery, port", p->PortId);
        HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_PORTSC_DEAD, 0, p->PortId, 1);
    }
    hcdPortInspectAgain(hc, p);
}

/*
 * A hold released: the SuperSpeed port re-armed with PLS = RxDetect and LWS -
 * the Disabled state's exit to Disconnected - and never a warm reset, which
 * does not act on a Disabled port, nor a power cycle. Its link trains again if
 * the device comes back to it, and that arrives as an ordinary change. An
 * unreadable PORTSC re-arms nothing and ends nothing: the entry stays, its
 * pure hold already ended, so the port stays held and unserved, and the read
 * counts as the port's unreadable one (hcdPortUnreadable), which owes its
 * inspection again; that inspection tries the release once more
 * (hcdPortChanged), and reads that stay unreadable hand the controller to
 * recovery, whose reset forgets the hold. Thread only, powered.
 */
static VOID hcdHoldReleaseAt(PXHCI_CORE hc, PHCD_HOLD h, ULONG portsc);

static VOID hcdHoldRelease(PXHCI_CORE hc, PHCD_HOLD h)
{
    ULONG portsc;

    portsc = XhciReadPortsc(&hc->Hc, h->Port);
    if (portsc == 0xFFFFFFFFUL) {
        h->Hold.Kind = XHCI_HOLD_NONE;
        hcdPortUnreadable(hc, &hc->Ports[h->Port - 1]);
        return;
    }
    hcdHoldReleaseAt(hc, h, portsc);
}

/* The release's readable half, on the PORTSC `portsc` just read (not all
 * ones): the hold always ends here, whether the link needed the RxDetect write
 * or was found in another readable state (the send-back's time-out, which
 * never leaves a release owed, calls it directly). Thread only, powered. */
static VOID hcdHoldReleaseAt(PXHCI_CORE hc, PHCD_HOLD h, ULONG portsc)
{
    XHCI_LINK_ACTION act;
    PHCD_PORT q;

    q = &hc->Ports[h->Port - 1];
    q->Unreadable = 0;
    if (XhciLinkDecide(&q->Link, portsc, XHCI_LINK_WANT_RELEASE, &act) ==
            XHCI_LINK_ACT_RX_DETECT) {
        XhciWritePortsc(&hc->Hc, h->Port, XhciPortscRxDetect(portsc));
    }
    hc->Counters.HoldsReleased++;
    XHCI_DBG_VALUE("hcd: hold released, port/PLS",
                   (h->Port << 8) | XHCI_PORTSC_GET_PLS(portsc));
    if (h->Reason == HCD_HOLD_REASON_LINK_FLAP) {
        /* The connector's next device starts afresh. */
        XhciLogNote(&hc->Hc, "link.flap",
                    (h->Port << 24) | (4UL << 16) | q->Flap.Count);
        XhciLinkFlapInit(&q->Flap);
    }
    h->Hold.Kind = XHCI_HOLD_NONE;
    h->Used = 0;
}

/* ----------------------------------------------------------------------- */
/* The location the controller gave up on                                  */
/* ----------------------------------------------------------------------- */

/* The extension's hub-port budgets are one per hub port object. */
typedef char hcdTolHubLocs[XHCI_TOL_HUB_LOCS ==
                           HCD_MAX_HUBS * HCD_HUB_MAX_PORTS ? 1 : -1];

/*
 * A location's budget, in the extension, where the snapshot and the dump read
 * it: a root port's by its number, a hub port's by its port object. NULL for a
 * port object that is neither. Thread only.
 */
static PXHCI_TOL_LOC hcdTolLoc(PXHCI_CORE hc, PHCD_PORT p)
{
    if (p->Hub == NULL) {
        if (p->PortId < 1 || p->PortId > XHCI_MAX_ROOT_PORTS) {
            return NULL;
        }
        return &hc->Hc.Tol.RootLoc[p->PortId - 1];
    }
    if (p->PortId <= XHCI_MAX_ROOT_PORTS ||
        p->PortId > XHCI_MAX_ROOT_PORTS + XHCI_TOL_HUB_LOCS) {
        return NULL;
    }
    return &hc->Hc.Tol.HubLoc[p->PortId - XHCI_MAX_ROOT_PORTS - 1];
}

/* Thread only. */
ULONG HcdTolHeldUnanswered(PXHCI_CORE hc, PHCD_PORT p)
{
    PXHCI_TOL_LOC loc;

    loc = hcdTolLoc(hc, p);
    if (loc == NULL || loc->Hold != XHCI_TOL_HOLD_UNANSWERED) {
        return 0;
    }
    hc->Hc.Tol.Stats.HeldLinkSkips++;
    return 1;
}

/* The location newly held, or its hold changed: counted once and recorded
 * in the note ring, location and reason, beside the hold the dump shows.
 * Thread only. */
static VOID hcdTolHeld(PXHCI_CORE hc, PHCD_PORT p, ULONG was,
                       const XHCI_TOL_LOC *loc)
{
    if (loc->Hold == was) {
        return;
    }
    if (was == XHCI_TOL_HOLD_NONE || was == XHCI_TOL_HOLD_USB2_LOOP) {
        hc->Hc.Tol.Stats.Holds++;
    }
    XHCI_DBG_VALUE("hcd: location held, location/reason",
                   (p->PortId << 8) | loc->Hold);
    XhciLogNote(&hc->Hc, "tol.loc.hold", (p->PortId << 8) | loc->Hold);
}

/* Hold the location for reason. Thread only. */
static VOID hcdTolHold(PXHCI_CORE hc, PHCD_PORT p, PXHCI_TOL_LOC loc,
                       ULONG reason)
{
    ULONG was;

    was = loc->Hold;
    XhciTolLocHold(loc, reason);
    hcdTolHeld(hc, p, was, loc);
}

/*
 * The place whose device stopped answering, on the attempt's last failure,
 * held with reason 4 (powered; released as REENUMS is). A USB 2.0 root port is
 * disabled (PED written 1): its Disabled state keeps CCS, so the unplug that
 * releases the hold is still seen (4.19.1.1.2), and the device, with no SOF,
 * suspends. A USB 3 root port is not (its Disabled state would hide the
 * unplug); a hub's port is disabled by the give-up already. Thread only.
 */
static VOID hcdUnansweredHold(PXHCI_CORE hc, PHCD_PORT p)
{
    PXHCI_EXTENSION ext;
    PXHCI_TOL_LOC loc;
    ULONG portsc;

    ext = &hc->Hc;
    loc = hcdTolLoc(hc, p);
    if (loc != NULL) {
        hcdTolHold(hc, p, loc, XHCI_TOL_HOLD_UNANSWERED);
    }
    if (p->Hub == NULL && !XhciPortIsUsb3(&ext->PortMap, p->PortId)) {
        portsc = XhciReadPortsc(ext, p->PortId);
        if (portsc != 0xFFFFFFFFUL && (portsc & XHCI_PORTSC_PED) != 0) {
            XhciWritePortsc(ext, p->PortId, XhciPortscDisable(portsc));
        }
    }
}

/* HcdTolLocCharge, or with always set the charge made at RdcUsbTolerance 0
 * too: a slot-fatal teardown's re-enumeration, bounded at every value
 * (hcdSlotFatalService). Thread only. */
static ULONG hcdTolLocCharge(PXHCI_CORE hc, PHCD_PORT p, ULONG kind,
                             ULONG always)
{
    PXHCI_TOL_LOC loc;
    ULONG was;

    loc = hcdTolLoc(hc, p);
    if ((!hc->Hc.Tol.Stats.Tolerance && !always) || loc == NULL) {
        return 1;
    }
    was = loc->Hold;
    /* A re-enumeration is charged once per pending cycle, whichever
     * producers asked for it (XhciTolCycleCharge). */
    if (kind == XHCI_TOL_CHARGE_REENUM
            ? XhciTolCycleCharge(&p->CycleCharge, loc, p->ConnectGen,
                                 HcdTolNow(hc->Host))
            : XhciTolLocCharge(loc, kind, HcdTolNow(hc->Host))) {
        /* Completions before the charge are not progress after it. */
        p->TolCompletionsSeen = *(volatile ULONG *)&p->TolCompletions;
        return 1;
    }
    hcdTolHeld(hc, p, was, loc);
    return 0;
}

/* Thread only. */
ULONG HcdTolLocCharge(PXHCI_CORE hc, PHCD_PORT p, ULONG kind)
{
    return hcdTolLocCharge(hc, p, kind, 0);
}

/*
 * One look at the location's port: connected and powered as the port reads
 * them (CCS and PP, or the hub's port status), and changed when a connection
 * change was seen since the last (CSC, or C_PORT_CONNECTION). Only a location
 * with something to re-arm, release or finish is timed, so a location never
 * charged costs nothing. A root port is in a fault the driver's own recovery
 * causes while an over-current episode runs, while its link is in the warm
 * reset an inspection began, and while it is held for the send-back to USB
 * 2.0. At RdcUsbTolerance 0 only a location a slot-fatal teardown charged is
 * looked at (XhciTolLocActive), so its hold re-arms by a stable disconnect as
 * at any other value. Thread only.
 */
VOID HcdTolLocObserve(PXHCI_CORE hc, PHCD_PORT p, ULONG connected,
                      ULONG powered, ULONG changed)
{
    PXHCI_TOL_LOC loc;
    ULONG fault;
    ULONG was;

    loc = hcdTolLoc(hc, p);
    if (!XhciTolLocActive(hc->Hc.Tol.Stats.Tolerance, loc) ||
        (!loc->Charged && loc->Hold == XHCI_TOL_HOLD_NONE &&
         !loc->RecoveryDisc)) {
        return;
    }
    fault = (p->Hub == NULL &&
             (p->TolOc.Phase != XHCI_TOL_OC_NONE || p->LinkRecovering != 0 ||
              hcdHoldOf(hc, p->PortId) != NULL))
                ? 1UL
                : 0UL;
    was = loc->Hold;
    if (XhciTolLocObserveChange(loc, connected, powered, fault, changed,
                                HcdTolNow(hc->Host))) {
        XhciLogNote(&hc->Hc, "tol.loc.rearm", (p->PortId << 8) | was);
    }
}

/* A recovery of the driver's own is about to take the location's
 * connection away (an over-current, a warm reset): neither that disconnect
 * nor the reconnect after it is evidence. Thread only. */
VOID HcdTolLocRecovery(PXHCI_CORE hc, PHCD_PORT p)
{
    PXHCI_TOL_LOC loc;

    loc = hcdTolLoc(hc, p);
    if (XhciTolLocActive(hc->Hc.Tol.Stats.Tolerance, loc)) {
        XhciTolLocRecovery(loc);
    }
}

/* The location's stable progress: its device's completions since the last
 * pass, while it is bound and the location charged and not held. Thread
 * only. */
static VOID hcdTolProgress(PXHCI_CORE hc, PHCD_PORT p, PXHCI_TOL_LOC loc,
                           ULONG now)
{
    ULONG seen;

    seen = *(volatile ULONG *)&p->TolCompletions;
    if (seen == p->TolCompletionsSeen) {
        return;
    }
    p->TolCompletionsSeen = seen;
    if (!loc->Charged || loc->Hold != XHCI_TOL_HOLD_NONE ||
        p->Enum.State != XHCI_ENUM_BOUND) {
        return;
    }
    if (XhciTolLocProgress(loc, now)) {
        XhciLogNote(&hc->Hc, "tol.loc.rearm", p->PortId << 8);
    }
}

/* A root port held unpowered: PP taken off if the port has power control
 * and it still reads set, so the hold is what the dump says. Never from an
 * unreadable PORTSC, whose bits mean nothing. Thread only. */
static VOID hcdTolUnpower(PXHCI_CORE hc, PHCD_PORT p, ULONG portsc)
{
    if (hc->Hc.HcInfo.Ppc && portsc != 0xFFFFFFFFUL &&
        (portsc & XHCI_PORTSC_PP) != 0) {
        XhciWritePortsc(&hc->Hc, p->PortId, XhciPortscPower(portsc, 0));
    }
}

/*
 * One pass of a root port's over-current episode: OCA read; once it has read
 * clear for the settle interval the repower is charged and PP set, and once
 * the power-on interval has passed the port is inspected afresh, where a
 * connection is looked for. An OCA that does not clear within the over-current
 * wait, or a repower the budget refuses, holds the port unpowered until a
 * controller start. Thread only, powered.
 */
static VOID hcdTolOcPass(PXHCI_CORE hc, PHCD_PORT p, PXHCI_TOL_LOC loc,
                         ULONG now)
{
    PXHCI_EXTENSION ext;
    ULONG portsc;
    ULONG oca;

    ext = &hc->Hc;
    portsc = XhciReadPortsc(ext, p->PortId);
    if (portsc == 0xFFFFFFFFUL) {
        /* Unreadable says nothing, least of all that OCA is clear: it
         * restarts the settle, the episode's wait still runs to its end,
         * and the read goes to the bounded escalation every inspection's
         * unreadable PORTSC goes to. */
        hcdPortUnreadable(hc, p);
        oca = 1;
    } else {
        oca = (portsc & XHCI_PORTSC_OCA) != 0;
    }
    switch (XhciTolOcStep(&p->TolOc, oca, now)) {
    case XHCI_TOL_OC_ACT_REPOWER:
        if (HcdTolLocCharge(hc, p, XHCI_TOL_CHARGE_REPOWER)) {
            ext->Tol.Stats.Repowers++;
            XHCI_DBG_VALUE("hcd: over-current settled, repower, port",
                           p->PortId);
            XhciWritePortsc(ext, p->PortId, XhciPortscPower(portsc, 1));
            break;
        }
        XhciTolOcInit(&p->TolOc);
        /* A powered hold the over-current found is unpowered now. */
        hcdTolHold(hc, p, loc, XHCI_TOL_HOLD_REPOWERS);
        hcdTolUnpower(hc, p, portsc);
        break;
    case XHCI_TOL_OC_ACT_GIVE_UP:
        hcdTolHold(hc, p, loc, XHCI_TOL_HOLD_OC_WAIT);
        hcdTolUnpower(hc, p, portsc);
        break;
    case XHCI_TOL_OC_ACT_INSPECT:
        hcdPortInspectAgain(hc, p);
        break;
    default:
        break;
    }
}

/*
 * What a root port's inspection feeds, under the location tolerance, from what
 * XhciLinkPortFeed decided and the PORTSC it read:
 *
 *   over-current  OCC, or PP clear while the driver's own state says it
 *                 powered the port: the episode starts, the device is fed
 *                 a disconnect, and no connect until the episode's own
 *                 inspection;
 *   PED cleared   a USB 2.0 port with PEC set, PED clear and CCS set under
 *                 a device: the re-enumeration is charged and the device
 *                 fed a disconnect; the inspection the teardown's end
 *                 brings (the PDO's removal, or the one asked for here)
 *                 reads PORTSC afresh and feeds the connect. Charged or
 *                 refused, the device goes: a refusal holds the location;
 *   held          the bus enumerates nothing at the location, and nothing
 *                 at a port whose PP reads clear.
 *
 * At RdcUsbTolerance 0 the feed is returned as it came, but for a location a
 * slot-fatal teardown held. The sample's stable-disconnect observation is not
 * made here: hcdPortChanged makes it once, before hold 4 is read, so the holds
 * read below are the ones the sample left. Thread only.
 */
static ULONG hcdTolPortFeed(PXHCI_CORE hc, PHCD_PORT p, ULONG portsc,
                            ULONG feed, ULONG usb2Guard)
{
    PXHCI_EXTENSION ext;
    PXHCI_TOL_LOC loc;
    ULONG tol;
    ULONG now;
    ULONG powered;
    ULONG pedEvidence;

    ext = &hc->Hc;
    tol = ext->Tol.Stats.Tolerance;
    loc = hcdTolLoc(hc, p);
    if (loc == NULL) {
        return feed;
    }
    /* A reconnect reporting PEC and CSC together is not a PED-only fault. */
    pedEvidence = !usb2Guard ||
        ((portsc & XHCI_PORTSC_CSC) == 0 &&
         !hc->Usb2Flap[p->PortId - 1].Disconnected &&
         !hc->Usb2Flap[p->PortId - 1].Held);
    if (!tol) {
        /* Off, nothing acts, but a dump taken for the comparison still counts
         * what was seen. OCC and PEC are change bits, and a power loss counts
         * once until PP returns. */
        ext->Tol.Stats.OcFaults +=
            XhciTolOffOcCount((portsc & XHCI_PORTSC_OCC) != 0,
                              (portsc & XHCI_PORTSC_PP) != 0,
                              &p->TolOffPpLost);
        if (pedEvidence &&
            XhciTolPedFault(1, !XhciPortIsUsb3(&ext->PortMap, p->PortId),
                            (portsc & XHCI_PORTSC_PEC) != 0,
                            (portsc & XHCI_PORTSC_PED) != 0,
                            (portsc & XHCI_PORTSC_CCS) != 0,
                            p->Device != NULL &&
                                (p->Enum.State == XHCI_ENUM_PRESENT ||
                                 p->Enum.State == XHCI_ENUM_BOUND))) {
            ext->Tol.Stats.PedFaults++;
        }
        /* A location a slot-fatal teardown charged is still observed
         * (hcdPortChanged) and its hold still enforced
         * (hcdSlotFatalService). */
        if (loc->Hold != XHCI_TOL_HOLD_USB2_LOOP &&
            XhciTolLocHeld(tol, loc)) {
            feed &= ~XHCI_LINK_FEED_CONNECT;
        }
        return feed;
    }
    now = HcdTolNow(hc->Host);
    /* Not while a repower's PP may still be on its way: the power-on
     * interval's own inspection reads it. */
    powered = !XhciTolLocUnpowered(loc) &&
              p->TolOc.Phase == XHCI_TOL_OC_NONE;
    if (XhciTolOcFault(tol, (portsc & XHCI_PORTSC_OCC) != 0,
                       (portsc & XHCI_PORTSC_PP) != 0, powered)) {
        ext->Tol.Stats.OcFaults++;
        XHCI_DBG_VALUE("hcd: root port over-current, port/PORTSC low",
                       (p->PortId << 16) | (portsc & 0xFFFFUL));
        XhciLogNote(ext, "tol.port.oc", p->PortId);
        XhciTolOcBegin(&p->TolOc, now);
        /* The power it lost, and the device's absence until it is back,
         * are the recovery's, never an unplug. */
        XhciTolLocRecovery(loc);
        feed |= XHCI_LINK_FEED_DISCONNECT;
    }
    if (pedEvidence &&
        XhciTolPedFault(tol, !XhciPortIsUsb3(&ext->PortMap, p->PortId),
                        (portsc & XHCI_PORTSC_PEC) != 0,
                        (portsc & XHCI_PORTSC_PED) != 0,
                        (portsc & XHCI_PORTSC_CCS) != 0,
                        p->Device != NULL &&
                            (p->Enum.State == XHCI_ENUM_PRESENT ||
                             p->Enum.State == XHCI_ENUM_BOUND)) &&
        p->TolOc.Phase == XHCI_TOL_OC_NONE) {
        ext->Tol.Stats.PedFaults++;
        XHCI_DBG_VALUE("hcd: root port disabled under its device, port",
                       p->PortId);
        XhciLogNote(ext, "tol.port.ped", p->PortId);
        if (HcdTolLocCharge(hc, p, XHCI_TOL_CHARGE_REENUM)) {
            ext->Tol.Stats.Cycles[XHCI_TOL_CYCLE_PED]++;
        } else {
            ext->Tol.Stats.CyclesRefused++;
        }
        feed |= XHCI_LINK_FEED_DISCONNECT;
        hcdPortInspectAgain(hc, p);
    }
    if (p->TolOc.Phase != XHCI_TOL_OC_NONE ||
        (loc->Hold != XHCI_TOL_HOLD_NONE &&
         loc->Hold != XHCI_TOL_HOLD_USB2_LOOP) ||
        (portsc & XHCI_PORTSC_PP) == 0) {
        feed &= ~XHCI_LINK_FEED_CONNECT;
    }
    return feed;
}

/*
 * Root port p's inspection is about to write the ordinary warm reset for its
 * link, read in SS.Inactive or Compliance Mode. The failure is counted; the
 * first XHCI_LINK_FLAP_LIMIT of a window keep the warm reset (*act unchanged).
 * Past them the link is sent to USB 2.0: a hold entry is claimed for the port
 * in one controller-lock section - none owning the port already, a free entry,
 * a companion - and *act becomes XHCI_LINK_ACT_DISABLE, which the caller
 * writes as PED once the disconnect it owed is fed. The entry owns the port
 * from here, so a disable that lands late lands on a held port. With no hold
 * to be had, or RdcUsbSsFlapFallback 0, the record stops and *act becomes the
 * the give-up, as every later failure's does until a fresh attach. A
 * pending warm reset's charge is taken back. An exhausted consecutive
 * budget also qualifies for a send. Thread only, powered.
 */
static VOID hcdLinkFlap(PXHCI_CORE hc, PHCD_PORT p,
                        PXHCI_LINK_ACTION act)
{
    PXHCI_PORT_MAP map;
    PHCD_HOLD slot;
    XHCI_LOCK_WORD oldIrql;
    ULONG companion;
    ULONG verdict;
    ULONG taken;
    ULONG i;

    map = &hc->Hc.PortMap;
    verdict = XhciLinkFlapFailure(&p->Flap, HcdTolNow(hc->Host));
    if (act->Kind == XHCI_LINK_ACT_GIVE_UP) {
        if (verdict != XHCI_FLAP_STOPPED) {
            verdict = XHCI_FLAP_SEND;
        }
    } else {
        if (verdict == XHCI_FLAP_WARM) {
            XhciLogNote(&hc->Hc, "link.flap",
                        (p->PortId << 24) | (1UL << 16) | p->Flap.Count);
            return;
        }
        XhciLinkRefund(&p->Link);
    }
    /* F8: RdcUsbSsFlapFallback 0 keeps the warm resets 3.4.x made, bounded:
     * the failure past the limit is given up instead of sent. */
    companion = (ULONG)map->Companion[p->PortId - 1];
    verdict = XhciLinkFlapDecide(verdict, hc->SsFlapFallback,
                                 companion != XHCI_PORT_NO_COMPANION);
    if (verdict == XHCI_FLAP_SEND && !hcdHalted(hc)) {
        slot = NULL;
        taken = 0;
        if (companion != XHCI_PORT_NO_COMPANION) {
            XhciControllerLockAcquire(&hc->Hc, &oldIrql);
            for (i = 0; i < HCD_MAX_HOLDS; i++) {
                if (hc->Holds[i].Used && hc->Holds[i].Port == p->PortId) {
                    taken = 1;
                } else if (!hc->Holds[i].Used && slot == NULL) {
                    slot = &hc->Holds[i];
                }
            }
            if (!taken && slot != NULL) {
                slot->Used = 1;
                slot->Pending = 0;
                slot->Reason = HCD_HOLD_REASON_LINK_FLAP;
                slot->Port = p->PortId;
                slot->Unreadable = 0;
                slot->SettleGen = hc->SettleAsked;
                (VOID)XhciHoldBeginFlap(&slot->Hold, p->PortId, companion);
            }
            XhciControllerLockRelease(&hc->Hc, oldIrql);
        }
        if (!taken && slot != NULL) {
            hc->Counters.HoldsUnidentified++;
            act->Kind = XHCI_LINK_ACT_DISABLE;
            act->Converted = 0;
            XhciLogNote(&hc->Hc, "link.flap",
                        (p->PortId << 24) | (2UL << 16) | p->Flap.Count);
            return;
        }
    }
    if (XhciLinkFlapStop(&p->Flap)) {
        XhciLogNote(&hc->Hc, "link.flap",
                    (p->PortId << 24) | (3UL << 16) | p->Flap.Count);
    }
    act->Kind = XHCI_LINK_ACT_GIVE_UP;
    act->Converted = 0;
}

/* Clear the guard without disturbing an independent tolerance hold.
 * Context: serialized work, controller lock not held. */
static VOID hcdU2FlapClear(PXHCI_CORE hc, ULONG index)
{
    XhciU2FlapInit(&hc->Usb2Flap[index]);
    if (hc->Hc.Tol.RootLoc[index].Hold == XHCI_TOL_HOLD_USB2_LOOP) {
        hc->Hc.Tol.RootLoc[index].Hold = XHCI_TOL_HOLD_NONE;
    }
}

/* The guard suppresses the disconnect evidence that would re-arm the
 * location for a new device. Context: serialized work, lock not held. */
static VOID hcdU2FlapReleaseLocation(PXHCI_TOL_LOC loc)
{
    if (loc->Hold == XHCI_TOL_HOLD_USB2_LOOP) {
        XhciTolLocInit(loc);
    }
}

/* The tolerance clock cannot measure time in D3. Give still-connected
 * ports a fresh inspection. Context: exclusive resume work, no lock held. */
VOID HcdEnumUsb2FlapResume(PXHCI_CORE hc)
{
    ULONG i;

    if (!hc->Usb2FlapGuard) {
        return;
    }
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        if (XhciU2FlapHeld(&hc->Usb2Flap[i], NULL)) {
            hcdU2FlapReleaseLocation(&hc->Hc.Tol.RootLoc[i]);
            XhciLogNote(&hc->Hc, "usb2.flap.release",
                        ((i + 1) << 8) | XHCI_U2_FLAP_RELEASED_RESUME);
            /* A prior failed attempt may still be waiting for CSC, which
             * was acknowledged when the guard suppressed the new device. */
            if (hc->Ports[i].Enum.State == XHCI_ENUM_FAILED) {
                XhciEnumReset(&hc->Ports[i].Enum);
            }
            hcdPortInspectAgain(hc, &hc->Ports[i]);
        }
        hcdU2FlapClear(hc, i);
    }
}

/* Context: serialized work, controller lock not held. */
static VOID hcdU2FlapEngaged(PXHCI_CORE hc, ULONG port, ULONG count)
{
    static const char form[] =
        "usb2.flap.guard window.ms=00000000 backoff.ms=00000000 port.count";
    char label[sizeof(form)];
    ULONG i;

    hc->Counters.Usb2FlapEngagements++;
    /* One ring record retains the full settings and the packed port/count. */
    for (i = 0; i < sizeof(form); i++) {
        label[i] = form[i];
    }
    XhciLogHex32((UCHAR *)label + sizeof("usb2.flap.guard window.ms=") - 1,
                 hc->Usb2FlapWindowMs);
    XhciLogHex32((UCHAR *)label +
                     sizeof("usb2.flap.guard window.ms=00000000 backoff.ms=") - 1,
                 hc->Usb2FlapBackoffMs);
    XhciLogNote(&hc->Hc, label, (port << 8) | count);
}

/* Context: powered serialized work, controller lock not held. */
static ULONG hcdU2FlapBackoffDue(const XHCI_U2_FLAP *flap, ULONG now)
{
    return flap->Held && now - flap->HeldAt >= flap->BackoffTicks;
}

/* A physical arrival or a still-connected port outlasting its hold enters
 * the window. Other inspections do not count as another arrival.
 * Context: powered serialized work, controller lock not held. */
static ULONG hcdU2FlapFeed(PXHCI_CORE hc, PHCD_PORT p, ULONG portsc,
                          ULONG feed)
{
    PXHCI_U2_FLAP flap;
    PXHCI_TOL_LOC loc;
    ULONG now;
    ULONG due;
    ULONG verdict;

    flap = &hc->Usb2Flap[p->PortId - 1];
    loc = &hc->Hc.Tol.RootLoc[p->PortId - 1];
    now = HcdTolNow(hc->Host);
    due = hcdU2FlapBackoffDue(flap, now);
    if (due && (portsc & XHCI_PORTSC_CCS) == 0) {
        hcdU2FlapReleaseLocation(loc);
        hcdU2FlapClear(hc, p->PortId - 1);
    } else if ((portsc & XHCI_PORTSC_PP) != 0 &&
               p->TolOc.Phase == XHCI_TOL_OC_NONE) {
        if ((portsc & XHCI_PORTSC_CCS) == 0) {
            /* CSC on another empty sample breaks evidence of a continuous
             * gap: a whole connection may have occurred between samples. */
            if ((portsc & XHCI_PORTSC_CSC) != 0) {
                flap->Disconnected = 0;
            }
            XhciU2FlapDisconnect(flap, now);
        } else if (due ||
                   (((feed & XHCI_LINK_FEED_CONNECT) != 0 || flap->Held) &&
                    ((portsc & XHCI_PORTSC_CSC) != 0 ||
                     flap->Disconnected || flap->Count == 0))) {
            if (due && (portsc & XHCI_PORTSC_CSC) == 0) {
                /* This inspection was owed by the deadline, not a replug. */
                flap->Disconnected = 0;
            }
            verdict = XhciU2FlapConnect(flap, now, hc->Usb2FlapCount,
                (hc->Usb2FlapWindowMs + XHCI_TOL_TICK_MS - 1) / XHCI_TOL_TICK_MS,
                (hc->Usb2FlapBackoffMs + XHCI_TOL_TICK_MS - 1) / XHCI_TOL_TICK_MS);
            if (verdict == XHCI_U2_FLAP_ENGAGE) {
                loc->Hold = XHCI_TOL_HOLD_USB2_LOOP;
                loc->DiscArmed = 0;
                loc->DiscSeen = 0;
                loc->ProgArmed = 0;
                hcdU2FlapEngaged(hc, p->PortId, flap->Count);
            } else if (verdict == XHCI_U2_FLAP_RELEASED_REPLUG ||
                       verdict == XHCI_U2_FLAP_RELEASED_BACKOFF) {
                hcdU2FlapReleaseLocation(loc);
                if (loc->Hold == XHCI_TOL_HOLD_NONE) {
                    feed |= XHCI_LINK_FEED_CONNECT;
                }
                XhciLogNote(&hc->Hc, "usb2.flap.release",
                            (p->PortId << 8) | verdict);
            }
        }
    } else {
        /* An over-current or loss of power cannot prove a physical gap. */
        flap->Disconnected = 0;
    }
    return flap->Held ? feed & ~XHCI_LINK_FEED_CONNECT : feed;
}

/*
 * One root port marked changed: read it, acknowledge the change bits this read
 * saw - only those, so a change arriving after the read stays for the next
 * pass - and feed its machine what XhciLinkPortFeed decides (xhci_link.c),
 * which is the connect rule for a USB 2.0 port and a usable USB3 link:
 *
 *   CSC set     the device left, or left and came back: whatever the port
 *               held goes (DISCONNECT), and a connection now is a new device
 *               (CONNECT);
 *   CSC clear   a change of another kind (the reset's own PRC among them):
 *               a port that reads disconnected goes, and an Empty one that
 *               reads connected starts - a Failed port waits for a new
 *               connection rather than retrying for ever.
 *
 * A USB3 link in SS.Inactive, Compliance Mode or Cold Attach is fed a
 * disconnect from any state that holds something, Failed included, and is
 * warm-reset within its budget or given up; the trained link's reset
 * completion then finds the machine Empty and starts it.
 */
static VOID hcdPortChanged(PXHCI_CORE hc, PHCD_PORT p)
{
    PXHCI_EXTENSION ext;
    XHCI_LINK_ACTION act;
    PHCD_HOLD h;
    ULONG portsc;
    ULONG changes;
    ULONG feed;
    ULONG stuck;
    ULONG lk;
    ULONG usb2Guard;
    ULONG usb2Held;

    ext = &hc->Hc;
    portsc = XhciReadPortsc(ext, p->PortId);
    if (portsc == 0xFFFFFFFFUL) {
        hcdPortUnreadable(hc, p);
        return;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* The place's disconnect ends fault 0x26. */
    if ((portsc & XHCI_PORTSC_CCS) == 0) {
        XhciTestHangPortGone(hc, p->PortId);
    }
#endif
    /* A warm reset this driver began is in flight while the port still reads
     * it in progress: the inspection is owed again and nothing is acknowledged
     * or fed until it reads otherwise, so neither a first answer nor the
     * machine takes a link still training for settled. A reset still in
     * progress past twice its own wait (HCD_WARM_RESET_WAIT_MS, by a relative
     * timer, and by passes as a fallback) is the controller's failure, as an
     * unreadable port is: its recovery is asked for once and the inspection
     * stays owed - never an ordinary inspection of a port still in reset. */
    if (p->LinkRecovering != 0 && (portsc & XHCI_PORTSC_PR) != 0) {
        if (p->LinkRecovering != HCD_LINK_RECOVERY_FAILED) {
            p->LinkRecovering++;
            if (XhciDeadlineDue(&hc->LinkRecoverTimer) ||
                p->LinkRecovering >= HCD_LINK_RECOVERY_PASSES) {
                p->LinkRecovering = HCD_LINK_RECOVERY_FAILED;
                XHCI_DBG_VALUE("hcd: warm reset never ended, recovery, port",
                               p->PortId);
                HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_WARM_RESET, 0,
                                      p->PortId, 0);
            }
        }
        hcdPortInspectAgain(hc, p);
        return;
    }    p->LinkRecovering = 0;
    changes = portsc & XHCI_PORTSC_CHANGE_MASK;
    if (changes != 0) {
        XhciWritePortsc(ext, p->PortId,
                        XhciPortscClearChanges(portsc, changes));
    }
    /* The whole sample to selective suspend's machine for a device it holds;
     * connection processing below is unchanged. */
    XhciSuspRootSample(hc, p, portsc, changes);
    if ((portsc & XHCI_PORTSC_CCS) == 0 ||
        (changes & XHCI_PORTSC_CSC) != 0) {
        /* Physically empty, or a connection change the hardware reported
         * - a device that may not be the one before: the next device's refused
         * send-back gets its own recreation budget (hcdHoldResolve). The
         * resolver's own disconnect is software only, raises no CSC and keeps
         * the count. */
        p->HoldRecoverFails = 0;
        /* And the connection a timed-out send-back's refusal was latched to is
         * over; an ARMED record waits for its arrival, whose own change this
         * may be. */
        hcdHoldToDepart(hc, p);
    }
    /* A held SuperSpeed port is not served: its link is Disabled and stays so
     * until the hold is released. */
    h = hcdHoldOf(hc, p->PortId);
    if (h != NULL) {
        /* A held port is never touched by RdcUsbXhciStuckLinkReset; its
         * post-resume reading is this one. */
        p->Link.StuckCheck = 0;
        /* A release an unreadable PORTSC left owed (hcdHoldRelease), whose
         * unreadable reads count on toward the recovery until one
         * succeeds. */
        if (h->Hold.Kind == XHCI_HOLD_NONE) {
            hcdHoldRelease(hc, h);
        } else {
            p->Unreadable = 0;
        }
        return;
    }
    /* The companion of a held port: its departures and arrivals are the
     * hold's before they are the enumeration's, so the arrival is recorded
     * before the device's descriptor is read. */
    h = hcdHoldCompanionOf(hc, p->PortId);
    if (h != NULL && changes != 0) {
        /* Any change the companion reports restarts the send-back's watch,
         * whatever it means for the hold. */
        hcdHoldQuietStamp(hc, h);
    }
    if (h != NULL &&
        XhciHoldCompanionPortsc(&h->Hold, portsc) == XHCI_HOLD_RELEASE) {
        hcdHoldRelease(hc, h);
    }
    /* RdcUsbXhciStuckLinkReset: whether this is the armed post-resume reading
     * of a port stuck in Polling, for its count; XhciLinkPortFeed decides and
     * disarms. */
    stuck = (p->Link.StuckCheck && XhciLinkStuckPolling(portsc)) ? 1UL : 0UL;
    feed = XhciLinkPortFeed(&p->Link, XhciPortIsUsb3(&ext->PortMap, p->PortId),
                            portsc, p->Enum.State, &act);
    /* The sample's one stable-disconnect observation (the location tolerance's
     * evidence), made before any hold is read: the reconnect that completes
     * the evidence releases the hold here, so its own connect is not
     * suppressed below and is fed once, as on any port. It is not made again
     * in hcdTolPortFeed. */
    HcdTolLocObserve(hc, p, (portsc & XHCI_PORTSC_CCS) != 0,
                     (portsc & XHCI_PORTSC_PP) != 0,
                     (portsc & XHCI_PORTSC_CSC) != 0);
    /* A place still held because its device stopped answering takes no link
     * action, starts no warm reset and feeds no connect. */
    if (hcdTolLoc(hc, p) != NULL &&
        hcdTolLoc(hc, p)->Hold == XHCI_TOL_HOLD_UNANSWERED) {
        if (act.Kind != XHCI_LINK_ACT_NONE) {
            ext->Tol.Stats.HeldLinkSkips++;
            act.Kind = XHCI_LINK_ACT_NONE;
        }
        feed &= ~XHCI_LINK_FEED_CONNECT;
    }
    if (stuck && act.Kind == XHCI_LINK_ACT_WARM_RESET) {
        ext->Quirk.StuckLinkResets++;
        XhciQuirkOutcome(&ext->Quirk, XHCI_QK_STUCK_LINK, XHCI_QK_OUT_DONE,
                         XHCI_QK_WHY_NONE);
        XhciLogNote(ext, "quirk.stucklink.port", p->PortId);
    }
    /* A link that fell to SS.Inactive or Compliance Mode under a device -
     * nothing else in the sample, the location tolerance leaving the
     * disconnect as it was - may be restored in place instead of the
     * disconnect and warm reset below. */
    XhciLinkFlapSample(&p->Flap, portsc);
    lk = HCD_LKEEP_NONE;
    if (act.Kind == XHCI_LINK_ACT_WARM_RESET && !stuck &&
        (feed & XHCI_LINK_FEED_DISCONNECT) != 0 && p->Device != NULL &&
        (portsc & XHCI_PORTSC_PP) != 0 && (portsc & XHCI_PORTSC_OCC) == 0 &&
        (XhciLinkClassify(portsc) == XHCI_LINK_ERROR ||
         XhciLinkClassify(portsc) == XHCI_LINK_COMPLIANCE)) {
        lk = HCD_LKEEP_ASK;
    }
    usb2Guard = hc->Usb2FlapGuard &&
                !XhciPortIsUsb3(&ext->PortMap, p->PortId);
    feed = hcdTolPortFeed(hc, p, portsc, feed, usb2Guard);
    usb2Held = 0;
    if (usb2Guard) {
        usb2Held = XhciU2FlapHeld(&hc->Usb2Flap[p->PortId - 1], NULL);
        feed = hcdU2FlapFeed(hc, p, portsc, feed);
        /* An empty port's expiring hold should clear without a look note. */
        if ((portsc & XHCI_PORTSC_CCS) != 0) {
            usb2Held = XhciU2FlapHeld(&hc->Usb2Flap[p->PortId - 1], NULL);
        }
    }
    if (lk == HCD_LKEEP_ASK && (feed & XHCI_LINK_FEED_DISCONNECT) != 0 &&
        !hcdHalted(hc)) {
        lk = hcdLinkKeep(hc, p);
        if (lk != HCD_LKEEP_NONE) {
            /* Restored, or its cycle asked (L4): the inspection's own
             * disconnect and warm reset are not carried out; a failed
             * restore's port is looked at again after the drop. */
            if (lk == HCD_LKEEP_FAILED) {
                hcdPortInspectAgain(hc, p);
            }
            p->Unreadable = 0;
            return;
        }
    }
    /* Either budget can send a failed link to USB 2.0. The consecutive
     * budget's give-up is already final when there is no fallback path. */
    if ((act.Kind == XHCI_LINK_ACT_WARM_RESET ||
         (act.Kind == XHCI_LINK_ACT_GIVE_UP && hc->SsFlapFallback &&
          ext->PortMap.Companion[p->PortId - 1] != XHCI_PORT_NO_COMPANION)) &&
        !stuck &&
        XhciPortIsUsb3(&ext->PortMap, p->PortId) &&
        (XhciLinkClassify(portsc) == XHCI_LINK_ERROR ||
         XhciLinkClassify(portsc) == XHCI_LINK_COMPLIANCE)) {
        hcdLinkFlap(hc, p, &act);
    }
    if (!usb2Held && XhciEnumNoteWantLook(&p->Notes, p->Enum.State, feed,
                             act.Kind == XHCI_LINK_ACT_WARM_RESET ||
                                 act.Kind == XHCI_LINK_ACT_GIVE_UP ||
                                 act.Kind == XHCI_LINK_ACT_DISABLE)) {
        hcdNoteLook(hc, p,
                    XhciEnumNoteLook(p->PortId, p->Enum.State, act.Kind,
                                     feed, portsc));
    }
    if ((feed & XHCI_LINK_FEED_DISCONNECT) != 0) {
        hcdFeed(hc, p, XHCI_ENUM_EV_DISCONNECT);
    }
    /* The disconnect may have torn a subtree down and had a Stop Endpoint
     * fail, which hands the controller to recovery: no link action on its old
     * slots' port then, as the hub-port path decides. */
    if (hcdHalted(hc)) {
        return;
    }
    /* Its outcome is read at the next inspection, which the reset's own change
     * brings; until then the first answer counts it in flight. */
    p->LinkRecovering = (act.Kind == XHCI_LINK_ACT_WARM_RESET) ? 1UL : 0UL;
    if (p->LinkRecovering) {
        /* The link's absence through its warm reset is the driver's. */
        HcdTolLocRecovery(hc, p);
        /* One deadline for every root link in recovery, re-armed by each
         * warm reset (a later one extends the others' bound), armed only
         * here and stopped when the thread leaves (hcd_ctl.c): the core's,
         * on its clock (rdc-usb-core's xhci_core.h, record 0050's pair
         * 1). */
        (VOID)XhciDeadlineArm(&hc->LinkRecoverTimer,
                              2UL * HCD_WARM_RESET_WAIT_MS);
    }
    switch (act.Kind) {
    case XHCI_LINK_ACT_WARM_RESET:
        hc->Counters.SsWarmResets++;
        XHCI_DBG_VALUE("hcd: SuperSpeed link recovery, port/PLS",
                       (p->PortId << 8) | XHCI_PORTSC_GET_PLS(portsc));
        XhciWritePortsc(ext, p->PortId, XhciPortscWarmReset(portsc));
        break;
    case XHCI_LINK_ACT_GIVE_UP:
        hc->Counters.SsLinksGivenUp++;
        XHCI_DBG_VALUE("hcd: SuperSpeed link given up, port", p->PortId);
        break;
    case XHCI_LINK_ACT_DISABLE:
        /* The hold claimed in hcdLinkFlap owns the port; PED takes it from
         * SS.Inactive or Compliance Mode to Disabled (xHCI 1.2c 4.19.1.2.1,
         * p.279), which withdraws its terminations. */
        XHCI_DBG_VALUE("hcd: failing link sent to USB 2.0, port/PLS",
                       (p->PortId << 8) | XHCI_PORTSC_GET_PLS(portsc));
        XhciWritePortsc(ext, p->PortId, XhciPortscDisable(portsc));
        break;
    default:
        break;
    }
    if ((feed & XHCI_LINK_FEED_CONNECT) != 0 && !hcdHalted(hc)) {
        /* The connection that follows a timed-out send-back's re-arm is
         * latched before its enumeration begins. */
        hcdHoldToConnect(hc, p);
        hcdFeed(hc, p, XHCI_ENUM_EV_CONNECT);
    }
    /* The resolver reads the port as it is now, through the same rule: an
     * unreadable read owes the whole inspection again, and the budget is
     * charged until an inspection completes. */
    portsc = XhciReadPortsc(ext, p->PortId);
    if (portsc == 0xFFFFFFFFUL) {
        hcdPortUnreadable(hc, p);
        return;
    }
    p->Unreadable = 0;
    hcdHoldResolve(hc, p, portsc);
}

/* ----------------------------------------------------------------------- */
/* The send-back to USB 2.0                                                 */
/* ----------------------------------------------------------------------- */

BOOLEAN HcdHoldRequestUsb2(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           ULONG reason)
{
    PXHCI_PORT_MAP map;
    XHCI_LOCK_WORD oldIrql;
    PHCD_HOLD slot;
    ULONG port;
    ULONG taken;
    ULONG form;
    ULONG key;
    ULONG i;

    map = &hc->Hc.PortMap;
    port = (dev != NULL) ? dev->Location : 0;
    if (dev == NULL || port == 0 || port > XHCI_MAX_ROOT_PORTS ||
        dev->Port != port || !XhciPortIsUsb3(map, port) ||
        map->Companion[port - 1] == XHCI_PORT_NO_COMPANION) {
        (VOID)RdcuSvcAtomicAdd(
            (volatile RDCU_U32 *)&hc->Counters.HoldRequestsRefused, 1);
        return FALSE;
    }
    form = hcdHoldSerialForm(dev, &key);
    slot = NULL;
    taken = 0;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    for (i = 0; i < HCD_MAX_HOLDS; i++) {
        if (hc->Holds[i].Used && hc->Holds[i].Port == port) {
            taken = 1;
        } else if (!hc->Holds[i].Used && slot == NULL) {
            slot = &hc->Holds[i];
        }
    }
    if (!taken && slot != NULL) {
        slot->Used = 1;
        slot->Pending = 1;
        slot->Reason = reason;
        slot->Port = port;
        slot->Unreadable = 0;
        slot->Hold.Kind = XHCI_HOLD_NONE;
        slot->SettleGen = hc->SettleAsked;
        /* The serial a time-out's record will keep. */
        slot->SerialForm = form;
        slot->SerialKey = key;
        /* The request is this device's: the service acts only while the
         * port still holds it (hcdHoldService). */
        dev->HoldAsked = 1;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (taken || slot == NULL) {
        (VOID)RdcuSvcAtomicAdd(
            (volatile RDCU_U32 *)&hc->Counters.HoldRequestsRefused, 1);
        return FALSE;
    }
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    return TRUE;
}

/* Whether a send-back for root port `port` is queued and not yet acted on.
 * Thread. */
static ULONG hcdHoldPendingOn(PXHCI_CORE hc, ULONG port)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG pending;
    ULONG i;

    pending = 0;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    for (i = 0; i < HCD_MAX_HOLDS; i++) {
        if (hc->Holds[i].Used && hc->Holds[i].Pending &&
            hc->Holds[i].Port == port) {
            pending = 1;
        }
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return pending;
}

/*
 * The one way out of Present-with-no-PDO on a root port: a device whose PDO
 * creation listed nothing because a send-back was accepted for it (hcd_pdo.c),
 * once no send-back is pending for its port any more - the service refused it,
 * or it was forgotten. Called with a readable PORTSC: by the hold service on a
 * refusal, and by every inspection of the root port (hcdPortChanged), so no
 * other path can leave it stuck. A device still connected is refused in place:
 * HoldAsked cleared, HoldRefused set so its PDO creation does not ask again,
 * and its PDOs created now - the real start handshake (PortPdoStarted) then
 * takes it to Bound. One that reads disconnected is fed the disconnect, the
 * ordinary departure. A PDO creation that fails is the port's failure: a
 * disconnect, and the port marked changed so a device still there is
 * enumerated afresh - within the port's HCD_HOLD_RECOVER_TRIES
 * (HoldRecoverFails). Thread only, powered.
 */
static VOID hcdHoldResolve(PXHCI_CORE hc, PHCD_PORT p, ULONG portsc)
{
    PHCD_USB_DEVICE dev;

    dev = p->Device;
    if (p->Hub != NULL || dev == NULL || dev->Presented != 0 ||
        dev->Hub != NULL || p->Enum.State != XHCI_ENUM_PRESENT ||
        portsc == 0xFFFFFFFFUL || hcdHalted(hc) ||
        p->HoldRecoverFails >= HCD_HOLD_RECOVER_TRIES ||
        hcdHoldPendingOn(hc, p->PortId)) {
        return;
    }
    dev->HoldAsked = 0;
    dev->HoldRefused = 1;
    if ((portsc & XHCI_PORTSC_CCS) == 0) {
        XHCI_DBG_VALUE("hcd: hold refused, device gone, port", p->PortId);
        hcdFeed(hc, p, XHCI_ENUM_EV_DISCONNECT);
        return;
    }
    XHCI_DBG_VALUE("hcd: hold refused, refused in place, port", p->PortId);
    if (HcdDevicePdoCreate(hc->Host, dev) >= 0 && dev->Presented != 0) {
        return;
    }
    /* A failed recreation is counted on the port, across the disconnect below
     * and the re-enumeration it brings, which asks for no send-back while the
     * count is nonzero (hcd_pdo.c); after HCD_HOLD_RECOVER_TRIES the device is
     * left refused, with no PDO and nothing more tried, until the port reads
     * physically disconnected. */
    if (++p->HoldRecoverFails >= HCD_HOLD_RECOVER_TRIES) {
        hc->HoldRecoverGiveUps++;
        XHCI_DBG_VALUE("hcd: hold refused, PDOs not created, left, port",
                       p->PortId);
        return;
    }
    hcdFeed(hc, p, XHCI_ENUM_EV_DISCONNECT);
    hcdPortInspectAgain(hc, p);
}

/*
 * The send-backs asked for since the last pass, each in order: the link must
 * still be trained (else the request is refused, counted); the device's
 * identity is read on the SuperSpeed port while it is there to answer; PORTSC
 * is read again and, readable, PED is written, which takes the link to
 * SS.Disabled and withdraws its terminations, so the device looks for its USB
 * 2.0 path; only then does the hold begin, counted by kind; and the port's
 * machine is fed a disconnect, which reports the PDOs missing and disables the
 * slot as an unplug does. From then on the port is not served (hcdPortChanged)
 * until a release. An unreadable PORTSC at either read keeps the request
 * pending, and a controller failure leaves it to the recovery. Thread only,
 * powered.
 */
static VOID hcdHoldService(PXHCI_CORE hc)
{
    XHCI_LINK_IDENTITY id;
    XHCI_LINK_ACTION act;
    PHCD_HOLD h;
    PHCD_PORT p;
    XHCI_LOCK_WORD oldIrql;
    ULONG pending;
    ULONG portsc;
    ULONG kind;
    ULONG i;

    for (i = 0; i < HCD_MAX_HOLDS && !hcdHalted(hc); i++) {
        h = &hc->Holds[i];
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        pending = h->Used && h->Pending;
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (!pending) {
            continue;
        }
        p = &hc->Ports[h->Port - 1];
        portsc = XhciReadPortsc(&hc->Hc, h->Port);
        if (portsc == 0xFFFFFFFFUL && p->Device != NULL &&
            p->Device->HoldAsked) {
            /* Unreadable says nothing about the device: the request stays
             * pending and is looked at again next pass, and a port that stays
             * unreadable hands the controller to recovery, whose invalidation
             * drops the device and forgets the hold. */
            if (++h->Unreadable >= HCD_HOLD_UNREADABLE_PASSES) {
                XHCI_DBG_VALUE("hcd: hold, PORTSC unreadable, recovery, port",
                               h->Port);
                HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_PORTSC_DEAD, 0, h->Port,
                                      2);
            }
            continue;
        }
        if (p->Device == NULL || !p->Device->HoldAsked ||
            portsc == 0xFFFFFFFFUL ||
            XhciLinkDecide(&p->Link, portsc, XHCI_LINK_WANT_HOLD, &act) !=
                XHCI_LINK_ACT_DISABLE) {
            /* The device that asked left - its disconnect took it as an
             * unplug - or its link is no longer trained: nothing to send
             * back, and the request ends here (hcdHoldResolve). */
            hc->Counters.HoldRequestsRefused++;
            XHCI_DBG_VALUE("hcd: hold refused, link not trained, port",
                           h->Port);
            XhciControllerLockAcquire(&hc->Hc, &oldIrql);
            h->Used = 0;
            h->Pending = 0;
            XhciControllerLockRelease(&hc->Hc, oldIrql);
            hcdHoldResolve(hc, p, portsc);
            hcdPortInspectAgain(hc, p);
            continue;
        }
        hcdReadIdentity(hc, p->Device, &id);
        /* The identity transfers may have met a controller failure: the
         * request stays pending and the recovery's invalidation forgets it
         * with the device. */
        if (hcdHalted(hc)) {
            break;
        }
        /* They may also have taken a while: the PED write is made on what
         * the port says now, through the same neutral base - and only on a
         * readable PORTSC. An unreadable one leaves the request pending,
         * on the same budget as the first read, and nothing is committed:
         * no active hold, no disconnect. */
        portsc = XhciReadPortsc(&hc->Hc, h->Port);
        if (portsc == 0xFFFFFFFFUL) {
            if (++h->Unreadable >= HCD_HOLD_UNREADABLE_PASSES) {
                XHCI_DBG_VALUE("hcd: hold, PORTSC unreadable, recovery, port",
                               h->Port);
                HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_PORTSC_DEAD, 0, h->Port,
                                      3);
            }
            continue;
        }
        /* And the device must still be the one the identity was read from, on
         * a link the hold can disable: connected, no connection change since
         * (a CSC may be a replacement), the requester still on the port, and
         * the fresh status still one XhciLinkDecide would disable. Otherwise
         * the request ends, never as an active hold: the port is marked
         * changed and this pass's ordinary inspection (hcdPortChanged) feeds
         * the departure or the new connection and settles the device
         * (hcdHoldResolve). */
        if ((portsc & XHCI_PORTSC_CCS) == 0 ||
            (portsc & XHCI_PORTSC_CSC) != 0 || p->Device == NULL ||
            !p->Device->HoldAsked ||
            XhciLinkDecide(&p->Link, portsc, XHCI_LINK_WANT_HOLD, &act) !=
                XHCI_LINK_ACT_DISABLE) {
            hc->Counters.HoldRequestsRefused++;
            XHCI_DBG_VALUE("hcd: hold refused, port changed meanwhile, "
                           "PORTSC", portsc);
            XhciControllerLockAcquire(&hc->Hc, &oldIrql);
            h->Used = 0;
            h->Pending = 0;
            XhciControllerLockRelease(&hc->Hc, oldIrql);
            hcdPortInspectAgain(hc, p);
            continue;
        }
        kind = XhciHoldBegin(&h->Hold, h->Port,
                             hc->Hc.PortMap.Companion[h->Port - 1], &id);
        XhciWritePortsc(&hc->Hc, h->Port, XhciPortscDisable(portsc));
        /* The watch starts with the hold, and a refusal record an earlier
         * send-back left on the port is the past. */
        hcdHoldQuietStamp(hc, h);
        h->SeenElsewhere = 0;
        hc->HoldTo[h->Port - 1].State = XHCI_HOLD_TO_NONE;
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        h->Pending = 0;
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (kind == XHCI_HOLD_PAIRED) {
            hc->Counters.HoldsPaired++;
        } else if (kind == XHCI_HOLD_ORPHAN) {
            hc->Counters.HoldsOrphan++;
        } else {
            hc->Counters.HoldsUnidentified++;
        }
        XHCI_DBG_VALUE("hcd: hold begun, port/kind/reason",
                       (h->Port << 16) | (kind << 8) | h->Reason);
        if (p->Enum.State != XHCI_ENUM_EMPTY &&
            p->Enum.State != XHCI_ENUM_GONE) {
            hcdFeed(hc, p, XHCI_ENUM_EV_DISCONNECT);
        }
    }
}

/*
 * Whether connection work is owed or in flight below SuperSpeed anywhere on
 * the controller: a USB 2.0 root port with its change owed or reading CSC, a
 * root or hub port whose machine is between Empty and its rest or deferred for
 * the settle, or a hub with a port look owed or a status-change report
 * completed and not yet collected. A device arriving there may be a held drive
 * on a board that pairs its ports otherwise, whose descriptor has not been
 * read yet: a send-back's time-out waits for it. Thread only, powered.
 */
static ULONG hcdHoldBelowSsBusy(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PHCD_HUB hub;
    PHCD_PORT q;
    XHCI_LOCK_WORD oldIrql;
    ULONG portsc;
    ULONG owed;
    ULONG port;
    ULONG i;
    ULONG n;

    ext = &hc->Hc;
    for (port = 1; port <= ext->PortMap.PortCount &&
                   port <= XHCI_MAX_ROOT_PORTS; port++) {
        if (!XhciPortIsManaged(&ext->PortMap, port) ||
            XhciPortIsUsb3(&ext->PortMap, port)) {
            continue;
        }
        q = &hc->Ports[port - 1];
        if (!XhciEnumAtRest(q->Enum.State) || q->SettleDeferred) {
            return 1;
        }
        XhciControllerLockAcquire(ext, &oldIrql);
        owed = (hc->PortChange[(port - 1) / 32UL] &
                (1UL << ((port - 1) % 32UL))) != 0;
        XhciControllerLockRelease(ext, oldIrql);
        if (owed) {
            return 1;
        }
        portsc = XhciReadPortsc(ext, port);
        if (portsc != 0xFFFFFFFFUL && (portsc & XHCI_PORTSC_CSC) != 0) {
            return 1;
        }
    }
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used || hub->Draining || hub->Device == NULL ||
            hub->Refused) {
            continue;
        }
        if (hub->Changed != 0) {
            return 1;
        }
        /* A status-change report already completed and not yet collected
         * into Changed (hcdHubService, later in this pass) is owed work
         * too. */
        XhciControllerLockAcquire(ext, &oldIrql);
        owed = hub->Device->HubXferDone;
        XhciControllerLockRelease(ext, oldIrql);
        if (owed) {
            return 1;
        }
        for (n = 1; n <= hub->Ports; n++) {
            q = HcdHubPort(hc, hub, n);
            if (!XhciEnumAtRest(q->Enum.State) || q->SettleDeferred) {
                return 1;
            }
        }
    }
    return 0;
}

/*
 * Whether root port `port`, a held port's USB 2.0 companion, is idle for
 * the watch (10.7.4 item 1) on the readable PORTSC `portsc`: nothing
 * connected and no change pending, powered, no over-current; no device
 * record and an Empty machine; no over-current episode, unpowered hold,
 * warm reset or recovery disconnect of the driver's own in progress.
 * Thread only.
 */
static ULONG hcdHoldCompanionIdle(PXHCI_CORE hc, ULONG port,
                                  ULONG portsc)
{
    PXHCI_TOL_LOC loc;
    PHCD_PORT q;

    q = &hc->Ports[port - 1];
    loc = &hc->Hc.Tol.RootLoc[port - 1];
    return ((portsc & (XHCI_PORTSC_CCS | XHCI_PORTSC_CSC |
                       XHCI_PORTSC_OCA)) == 0 &&
            (portsc & XHCI_PORTSC_PP) != 0 && q->Device == NULL &&
            q->Enum.State == XHCI_ENUM_EMPTY &&
            q->TolOc.Phase == XHCI_TOL_OC_NONE &&
            !XhciTolLocUnpowered(loc) && q->LinkRecovering == 0 &&
            !loc->RecoveryDisc)
               ? 1UL
               : 0UL;
}

/*
 * The send-back's time-out: each active UAS send-back watched through its
 * companion, and ended once the companion has stayed idle, with no break, for
 * XHCI_TOL_TICKS(HCD_HOLD_TIMEOUT_MS) of the tolerance clock in one power
 * epoch, the held ids not seen below SuperSpeed elsewhere and no such
 * connection work owed. The release is made on a readable PORTSC of the held
 * port, in this step (hcdHoldReleaseAt), and leaves the port its refusal
 * record, ARMED; an unreadable one keeps the hold whole for a later pass. Then
 * each ARMED record past its window whose port reads empty lapses. Thread
 * only, powered, after hcdHoldService and before the pass takes the root
 * ports' change bits.
 */
static VOID hcdHoldTimeService(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PHCD_HOLD_TO t;
    PHCD_HOLD h;
    ULONG companion;
    ULONG portsc;
    ULONG bound;
    ULONG port;
    ULONG now;
    ULONG idle;
    ULONG i;

    ext = &hc->Hc;
    bound = XHCI_TOL_TICKS(HCD_HOLD_TIMEOUT_MS);
    for (i = 0; i < HCD_MAX_HOLDS && !hcdHalted(hc); i++) {
        h = &hc->Holds[i];
        if (!h->Used || h->Pending || h->Hold.Kind == XHCI_HOLD_NONE ||
            h->Reason != HCD_HOLD_REASON_UAS_NO_STREAMS) {
            continue;
        }
        if (h->QuietEpoch != *(volatile ULONG *)&hc->PowerEpoch) {
            hcdHoldQuietStamp(hc, h);
            continue;
        }
        companion = h->Hold.Companion;
        if (companion < 1 || companion > XHCI_MAX_ROOT_PORTS) {
            continue;
        }
        portsc = XhciReadPortsc(ext, companion);
        if (portsc == 0xFFFFFFFFUL) {
            hcdPortUnreadable(hc, &hc->Ports[companion - 1]);
            hcdHoldQuietStamp(hc, h);
            continue;
        }
        idle = hcdHoldCompanionIdle(hc, companion, portsc);
        if (!idle) {
            hcdHoldQuietStamp(hc, h);
            continue;
        }
        now = HcdTolNow(hc->Host);
        if (!XhciHoldQuietDue(&h->Hold, !h->SeenElsewhere, idle, h->QuietAt,
                              now, bound) ||
            hcdHoldBelowSsBusy(hc)) {
            continue;
        }
        port = h->Port;
        portsc = XhciReadPortsc(ext, port);
        if (portsc == 0xFFFFFFFFUL) {
            hcdPortUnreadable(hc, &hc->Ports[port - 1]);
            continue;
        }
        XhciLogNote(ext, "hold.timeout", (port << 8) | (companion & 0xFFUL));
        XHCI_DBG_VALUE("hcd: send-back never reached USB 2.0, released, "
                       "port/companion", (port << 8) | companion);
        t = &hc->HoldTo[port - 1];
        t->VidPid = (h->Hold.Held.Vendor & 0xFFFFUL) |
                    ((h->Hold.Held.Product & 0xFFFFUL) << 16);
        t->SerialForm = h->SerialForm;
        t->SerialKey = h->SerialKey;
        hcdHoldReleaseAt(hc, h, portsc);
        t->State = XHCI_HOLD_TO_ARMED;
        t->At = HcdTolNow(hc->Host);
        hcdPortInspectAgain(hc, &hc->Ports[port - 1]);
    }
    now = HcdTolNow(hc->Host);
    for (port = 1; port <= ext->PortMap.PortCount &&
                   port <= XHCI_MAX_ROOT_PORTS && !hcdHalted(hc); port++) {
        t = &hc->HoldTo[port - 1];
        if (t->State != XHCI_HOLD_TO_ARMED) {
            continue;
        }
        portsc = XhciReadPortsc(ext, port);
        t->State = XhciHoldToExpire(
            t->State, t->At, now, bound,
            (portsc == 0xFFFFFFFFUL ||
             (portsc & (XHCI_PORTSC_CCS | XHCI_PORTSC_CSC)) != 0)
                ? 1UL
                : 0UL);
        if (t->State == XHCI_HOLD_TO_NONE) {
            XhciLogNote(ext, "hold.timeout.lapsed", port);
        }
    }
}

/* Every hold forgotten: at a start, and after a controller reset, whose HCRST
 * re-powers the ports and takes each held link out of SS.Disabled - the device
 * then comes back at SuperSpeed and whoever asked for the send-back meets it
 * again. An active hold dropped so is counted. the time-out's refusal records
 * go with them. */
static VOID hcdHoldsForget(PXHCI_CORE hc, ULONG count)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG i;

    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        hc->HoldTo[i].State = XHCI_HOLD_TO_NONE;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    for (i = 0; i < HCD_MAX_HOLDS; i++) {
        if (count && hc->Holds[i].Used && !hc->Holds[i].Pending) {
            hc->Counters.HoldsDropped++;
        }
        hc->Holds[i].Used = 0;
        hc->Holds[i].Pending = 0;
        hc->Holds[i].Hold.Kind = XHCI_HOLD_NONE;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/* ----------------------------------------------------------------------- */
/* Waiting in Gone                                                          */
/* ----------------------------------------------------------------------- */

static ULONG hcdHubQuiet(PXHCI_CORE hc, PHCD_HUB hub);

/*
 * Whether a port in Gone may leave it: the PDO group it reported has been
 * reported missing to PnP (or deleted) - that group, by serial, not whichever
 * PDO last named its location - and, where a hub left from it, every port of
 * that hub's subtree has settled the same way, the departed hub object then
 * freed. A PDO reported missing no longer holds the place: its REMOVE may
 * never come on Windows ME (hcd_pdo.c, the lifecycle), and a new device there
 * gets a new PDO, with the same location instance id, while the old one waits
 * for it apart, as usbport's children do. Thread, or the start and stop with
 * the thread not running.
 */
static ULONG hcdPortQuiet(PXHCI_CORE hc, PHCD_PORT p)
{
    /* A port still holding its record has not run its teardown - its machine
     * reached Gone with the action cut short by a halt (hcdRun) - and no PDO
     * serial says so: it waits for the invalidation's drop. */
    if (p->Device != NULL) {
        return 0;
    }
    if (p->AwaitSerial != 0 && HcdDevicePdoExists(hc->Host, p->AwaitSerial)) {
        return 0;
    }
    p->AwaitSerial = 0;
    if (p->AwaitHub != NULL) {
        if (!hcdHubQuiet(hc, p->AwaitHub)) {
            return 0;
        }
        HcdHubFree(hc, p->AwaitHub);
        p->AwaitHub = NULL;
    }
    return 1;
}

/* A port in Gone leaves it once quiet. Pure transitions, no action run.
 * Returns 1 when it left. */
static ULONG hcdSettleGone(PXHCI_CORE hc, PHCD_PORT p)
{
    XHCI_ENUM_EVENT event;
    XHCI_ENUM_ACTION act;

    if (p->Enum.State != XHCI_ENUM_GONE || !hcdPortQuiet(hc, p)) {
        return 0;
    }
    hcdEventInit(&event, XHCI_ENUM_EV_PDO_REMOVED, 1);
    (VOID)XhciEnumStep(&p->Enum, &event, &act);
    return 1;
}

/* Whether every port of a departed hub has left Gone, settling those that
 * may, and holds no record - so the object may be freed, which forgets its
 * ports' Device pointers (HcdHubFree). The recursion is bounded by the hub
 * depth (XHCI_TOPO_MAX_TIER). */
static ULONG hcdHubQuiet(PXHCI_CORE hc, PHCD_HUB hub)
{
    PHCD_PORT q;
    ULONG quiet;
    ULONG n;

    quiet = 1;
    for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
        q = HcdHubPort(hc, hub, n);
        if (q->Enum.State == XHCI_ENUM_GONE && !hcdSettleGone(hc, q)) {
            quiet = 0;
        }
        if (q->Device != NULL) {
            quiet = 0;
        }
    }
    return quiet;
}

/* A port to be looked at during port inspection: a root port's change bit,
 * or its live hub's Changed bit.
 * Context: serialized enumeration work, no contract lock held. */
static VOID hcdMarkChanged(PHCD_PORT p, PULONG changed)
{
    PHCD_HUB hub;

    hub = p->Hub;
    if (hub == NULL) {
        changed[(p->PortId - 1) / 32UL] |= 1UL << ((p->PortId - 1) % 32UL);
    } else if (hub->Used && !hub->Draining && hub->Device != NULL) {
        hub->Changed |= 1UL << p->Number;
    }
}

/* A PDO was deleted somewhere: every port waiting on a departed hub, and
 * every waiting port of a live hub, gets its chance to settle, and one that
 * does is looked at again - a device on it now is enumerated afresh. */
static VOID hcdSettleWaiting(PXHCI_CORE hc, PULONG changed)
{
    PHCD_HUB hub;
    PHCD_PORT p;
    ULONG i;
    ULONG n;

    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        p = &hc->Ports[i];
        if (p->AwaitHub != NULL && hcdSettleGone(hc, p)) {
            hcdMarkChanged(p, changed);
        }
    }
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used || hub->Draining) {
            continue;
        }
        for (n = 1; n <= hub->Ports; n++) {
            p = HcdHubPort(hc, hub, n);
            if (hcdSettleGone(hc, p)) {
                hcdMarkChanged(p, changed);
            }
        }
    }
}

/* The connect change may have been acknowledged while the port was Gone.
 * Inspect it again when its withdrawal settles. Departed subtrees are
 * reached through AwaitHub by hcdSettleGone and hcdHubQuiet.
 * Context: serialized, powered enumeration work with a started root hub,
 * scratch available and the controller running. The host's power gate is
 * held in normal work. No contract lock is held on entry or across the
 * ticket completion query. */
static VOID hcdPollGoneTickets(PXHCI_CORE hc, PULONG changed)
{
    PHCD_HUB hub;
    PHCD_PORT p;
    ULONG i;
    ULONG n;

    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        p = &hc->Ports[i];
        if ((p->AwaitSerial != 0 || p->AwaitHub != NULL) &&
            hcdSettleGone(hc, p)) {
            hcdMarkChanged(p, changed);
        }
    }
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used || hub->Draining || hub->Device == NULL) {
            continue;
        }
        for (n = 1; n <= hub->Ports; n++) {
            p = HcdHubPort(hc, hub, n);
            if ((p->AwaitSerial != 0 || p->AwaitHub != NULL) &&
                hcdSettleGone(hc, p)) {
                hcdMarkChanged(p, changed);
            }
        }
    }
}

/* ----------------------------------------------------------------------- */
/* A device leaving, and the subtree below a hub                            */
/* ----------------------------------------------------------------------- */

/* Step 1 for one device: from here on its URBs are refused and a mapped record
 * is held on its PDO rather than reach the ring (hcd_io.c), a hub's
 * status-change transfer is not armed again (HcdHubRearm), and no doorbell is
 * rung for it - every doorbell of a device's endpoint tests Gone under this
 * same lock: a publish (HcdIoMapped, HcdHubRearm, the thread's EP0 transfer),
 * an isochronous underrun's or overrun's restart (hcd_dev.c, hcdIsoEvent), EP0
 * recovery and a cancel's restart - so an endpoint the teardown stops stays
 * stopped until its slot is disabled. */
static VOID hcdDeviceFreeze(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    dev->Gone = 1;
    XhciSuspDeviceGone(hc, dev);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/*
 * Step 3 for one device, its slot still enabled: every endpoint with a TD on
 * its ring that is Running is stopped (Stop Endpoint), so the controller owns
 * none of its TRBs - an endpoint Stopped, Halted or in Error runs nothing
 * already - and everything the device holds, bulk, interrupt, isochronous and
 * control alike, is then taken off the rings (HcdIoDeviceDrain) and held on
 * its PDO rather than completed (hcd_io.c, HcdIoPark). So no URB is left on a
 * ring whose slot is about to go. Nothing reaches a ring after the freeze, so
 * an endpoint with an empty queue needs no command. A Stop Endpoint that fails
 * requests the reset and leaves the URBs where they are: the invalidation
 * drains them once HCRST has taken the slot.
 */
/* Whether a device's endpoint at `dci` has a TD on its ring, or on one of its
 * streams' rings; `pipe` NULL: none. Context: work, controller lock
 * released. */
static ULONG hcdDciQueued(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG dci)
{
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD oldIrql;
    ULONG queued;
    ULONG sid;

    pipe = (dci == 1) ? &dev->Ep0Pipe : dev->Pipes[dci];
    if (pipe == NULL) {
        return 0;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    queued = pipe->Queue->Count != 0;
    for (sid = 1; pipe->Streams != NULL && sid <= pipe->Streams->Count;
         sid++) {
        if (pipe->Streams->Pipe[sid]->Queue->Count != 0) {
            queued = 1;
        }
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return queued;
}

/*
 * The DCIs the device's retained objects name besides its open pipes - the
 * rings kept after an aborted Configure Endpoint or replay (dev->Retained) and
 * the retired stream blocks' endpoints (dev->StreamsRetired) - each stopped by
 * the teardown when it reads Running, since whether work is on it cannot be
 * read from a pipe. Only where the new handling applies: elsewhere what is
 * retained waits for the reset its command requested, as before. Thread only.
 */
static ULONG hcdDeviceRetainedDcis(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PHCD_STREAMS st;
    PHCD_PIPE pipe;
    ULONG named;

    named = 0;
    /* A device with an aborted command's mark on a controller that is not
     * listed is one whose streams open was aborted (record 0123): what that
     * left may be Running and is stopped before its Disable Slot too. */
    if (!hc->IsolationApplies && dev->AbortVerdict == 0) {
        return 0;
    }
    for (pipe = dev->Retained; pipe != NULL; pipe = pipe->RetainNext) {
        if (pipe->Dci >= 1 && pipe->Dci < 32) {
            named |= 1UL << pipe->Dci;
        }
    }
    for (st = dev->StreamsRetired; st != NULL; st = st->Next) {
        if (st->Dci >= 1 && st->Dci < 32) {
            named |= 1UL << st->Dci;
        }
    }
    return named;
}

/*
 * Whether the teardown stops `dci` before the device's Disable Slot - an
 * endpoint any of the device's objects names (an open pipe with work on its
 * ring or its streams' rings, or `named`, hcdDeviceRetainedDcis' retained and
 * retired endpoints) that reads Running (XhciTolTeardownStops). The one rule
 * of both teardowns: the ordinary one (hcdDeviceStop) and the settlement's of
 * an owed record (hcdLeftSettleRecord). Read per endpoint as the loop reaches
 * it. Thread only.
 */
static ULONG hcdTeardownStops(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              ULONG named, ULONG dci)
{
    ULONG queued;

    queued = hcdDciQueued(hc, dev, dci);
    if (!XhciTolTeardownStops(queued, (named >> dci) & 1UL, 1)) {
        return 0;
    }
    return XhciTolTeardownStops(queued, (named >> dci) & 1UL,
                                hcdEpState(hc, dev, dci) ==
                                        XHCI_EP_STATE_RUNNING
                                    ? 1UL
                                    : 0UL);
}

static VOID hcdDeviceStop(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_TRB trb;
    ULONG control;
    ULONG code;
    ULONG named;
    ULONG dci;

    named = hcdDeviceRetainedDcis(hc, dev);
    for (dci = 1; dci < 32; dci++) {
        if (hcdHalted(hc)) {
            return;
        }
        if (!hcdTeardownStops(hc, dev, named, dci)) {
            continue;
        }
        code = 0;
        if (XhciTrbStopEndpoint(&trb, dev->SlotId, dci, 0) == XHCI_RING_OK) {
            hc->CmdTeardown++;
            code = hcdCommand(hc, &trb, &control);
            hc->CmdTeardown--;
        }
        if (code == HCD_CMD_LEFT) {
            /* Nothing submitted under a left command's debt; its Disable Slot
             * meets the same, and the record is quarantined as owed - the
             * settlement stops and disables it, its URBs drained with it
             * then. */
            return;
        }
        /* A Context State Error: it halted or stopped meanwhile, and runs
         * nothing either way. */
        if (code != XHCI_CC_SUCCESS && code != XHCI_CC_CONTEXT_STATE_ERROR) {
            hc->TeardownStopFailures++;
            HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_TEARDOWN_STOP, dev->SlotId,
                                  0, dci);
            return;
        }
        hc->TeardownStops++;
    }
    (VOID)HcdIoDeviceDrain(hc, dev);
}

/*
 * Steps 3 and 4 for the device on port q: its PDOs reported missing (PnP is
 * told; NT then sends SURPRISE_REMOVAL and REMOVE, Windows 98 its
 * out-of-sequence REMOVE alone, each PDO deleted at its own REMOVE), its slot
 * given back as `how` says, its record freed - or quarantined when the
 * Disable Slot was not confirmed - and the port's Device cleared. Returns the
 * PDO group serial the port waits for, 0 for none.
 */
static ULONG hcdDeviceGo(PXHCI_CORE hc, PHCD_PORT q, ULONG how,
                         ULONG powered)
{
    PHCD_USB_DEVICE dev;
    ULONG serial;

    dev = q->Device;
    /* Reported already, as the teardown froze it (hcdReportGone): the
     * serial waited for is the one that report left on the port. */
    serial = HcdDevicePdoGone(hc->Host, dev);
    if (serial == 0) {
        serial = q->AwaitSerial;
    }
    q->Device = NULL;
    if (how == HCD_GO_TAKEN) {
        hcdDeviceFree(hc, dev);
    } else if (how == HCD_GO_UNPLUG || (powered && !hcdHalted(hc))) {
        hcdDisableRecord(hc, dev);
    } else {
        dev->Abandoned = 1;
        hc->SlotSweep = 1;
    }
    return serial;
}

/*
 * Step 2, taken with the freeze: the device's PDOs reported missing, and the
 * group serial its port will wait for kept on the port, before any of its URBs
 * leaves the ring. Windows 98 SE's hidclass.sys answers a read completing
 * DEVICE_NOT_CONNECTED by failing every client read and resubmitting at once
 * while its device is still started (hcd_io.c, hcdRefusedDpc), and its
 * clients' retries then keep the processor busy enough that the configuration
 * manager does not act on a relations change raised only afterwards: the
 * REMOVE never came (a USB keyboard unplugged from a root port; which reported
 * the PDO first and completed the URBs at the Disable Slot after it; did not
 * stall). So the relations change goes first, as it did there, and
 * GET_PORT_STATUS reads the device disconnected by the time any URB of it is
 * touched (hcd_urb.c, hcdPortStatus) - the teardown's second step. Reporting
 * first did not by itself end the stall; holding the URBs instead of failing
 * them did (step 3, hcd_io.c, HcdIoPark). The hardware order, the URBs off the
 * rings before the Disable Slot, is kept.
 */
static VOID hcdReportGone(PXHCI_CORE hc, PHCD_PORT q)
{
    q->AwaitSerial = HcdDevicePdoGone(hc->Host, q->Device);
}

/* A port below the departing device, once its own device has gone: where a
 * disconnect puts its machine - waiting in Gone, by serial, for PDOs PnP
 * still holds, and for a departed hub's subtree - or, as the root hub
 * leaves, back to Empty with nothing awaited. The machine's own action for
 * the disconnect is not run: hcdDeviceGo has done it. */
static VOID hcdPortGone(PXHCI_CORE hc, PHCD_PORT q, ULONG how,
                        ULONG serial)
{
    XHCI_ENUM_EVENT event;
    XHCI_ENUM_ACTION act;

    hcdConnectGen(hc, q);
    if (how == HCD_GO_DETACH) {
        q->AwaitSerial = 0;
        q->AwaitHub = NULL;
        XhciEnumReset(&q->Enum);
        return;
    }
    q->AwaitSerial = serial;
    hcdEventInit(&event, XHCI_ENUM_EV_DISCONNECT, 1);
    (VOID)XhciEnumStep(&q->Enum, &event, &act);
    (VOID)hcdSettleGone(hc, q);
}

/*
 * Every hub object's parent as XhciHubReleaseOrder takes it: the hub whose
 * port it sits on, or none for a root port; a hub not in the live tree -
 * unused, departing, or no longer the device on the port it came up on - is
 * detached. `top` is in the tree whatever its object says.
 */
static VOID hcdHubParents(PXHCI_CORE hc, ULONG top, PULONG parent)
{
    PHCD_HUB hub;
    PHCD_PORT u;
    ULONG i;

    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        u = hub->Upstream;
        if (!hub->Used || hub->Draining || hub->Device == NULL || u == NULL ||
            u->Device != hub->Device) {
            parent[i] = XHCI_HUB_DETACHED;
        } else if (u->Hub == NULL) {
            parent[i] = XHCI_HUB_NO_PARENT;
        } else {
            parent[i] = u->Hub->Index;
        }
    }
    if (parent[top] == XHCI_HUB_DETACHED) {
        parent[top] = XHCI_HUB_NO_PARENT;
    }
}

/*
 * One hub of a departing subtree, every hub below it already gone: the
 * devices on its ports leave (steps 3 and 4) and their ports settle, its
 * node leaves the graph with whatever is left below it (step 5; before its
 * own record goes, which the hub object names), and the object is freed once
 * every port of it has settled - as the root hub leaves, at once - or kept,
 * Draining, with the port it sat on waiting for it (AwaitHub). Then its own
 * device leaves that port, unless that port is the teardown's top, whose
 * device and machine are the caller's.
 */
static VOID hcdHubGo(PXHCI_CORE hc, PHCD_HUB hub, PHCD_PORT top,
                     ULONG how, ULONG powered)
{
    PHCD_PORT u;
    PHCD_PORT q;
    ULONG serial;
    ULONG n;

    u = hub->Upstream;
    for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
        q = HcdHubPort(hc, hub, n);
        if (q->Device != NULL) {
            serial = hcdDeviceGo(hc, q, how, powered);
            hcdPortGone(hc, q, how, serial);
        }
    }
    HcdHubForget(hc, hub);
    if (how == HCD_GO_DETACH || u == NULL || hcdHubQuiet(hc, hub)) {
        HcdHubFree(hc, hub);
    } else {
        u->AwaitHub = hub;
    }
    if (u != NULL && u != top && u->Device != NULL) {
        serial = hcdDeviceGo(hc, u, how, powered);
        hcdPortGone(hc, u, how, serial);
    }
}

/*
 * The one teardown: the device on port p leaves, and when it is a hub, every
 * device below it first. Every way a device leaves comes here - a disconnect
 * its root port or its parent hub reports, the enumeration's own failure, a
 * CYCLE_PORT (HCD_GO_UNPLUG); an HCRST that took every slot, after a
 * controller failure or at a stop (HCD_GO_TAKEN); the root hub's removal
 * (HCD_GO_DETACH):
 *
 *   1 freeze: every hub of the subtree stops serving its ports and
 *     re-arming its status-change pipe (Draining), and every device refuses
 *     new work and rings no doorbell;
 *   2 with it, each device's PDOs reported missing, before any URB of it
 *     leaves the ring (hcdReportGone has the Windows 98 reason);
 *   3 with the slots still enabled, leaf first, each device's running
 *     endpoints stopped and its URBs taken off the rings and held on its
 *     PDO - not completed - until the client cancels them or aborts their
 *     pipe, or the PDO is stopped or removed (hcd_io.c, HcdIoPark;
 *     HCD_GO_UNPLUG only - a taken slot runs nothing, and its URBs are
 *     drained as its record is freed, and held the same way);
 *   4 leaf first: each device's slot given back, the devices on a hub's
 *     ports before the hub's own, so no enabled slot's Parent Hub Slot ID
 *     or TT names a disabled one;
 *   5 each hub's node pruned as it goes.
 *
 * The hubs are taken deepest first (XhciHubReleaseOrder), the order the host
 * suite checks. A command that fails on the way requests the controller
 * reset and the teardown goes on without commands where it must: every PDO
 * is still reported missing and every port below still settles, and a slot
 * not confirmed disabled stays quarantined for the invalidation. The ports
 * below p are left where a disconnect puts them; p's own machine is the
 * caller's. Returns the PDO group serial p waits for; p->AwaitHub is set
 * when a departed hub's subtree is still held by PnP.
 */
static ULONG hcdSubtreeGo(PXHCI_CORE hc, PHCD_PORT p, ULONG how,
                          ULONG powered)
{
    ULONG parent[HCD_MAX_HUBS];
    ULONG order[HCD_MAX_HUBS];
    PHCD_USB_DEVICE dev;
    PHCD_HUB hub;
    PHCD_PORT q;
    ULONG count;
    ULONG k;
    ULONG n;

    dev = p->Device;
    if (dev == NULL) {
        return 0;
    }
    count = 0;
    if (dev->Hub != NULL) {
        hcdHubParents(hc, dev->Hub->Index, parent);
        count = XhciHubReleaseOrder(parent, HCD_MAX_HUBS, dev->Hub->Index,
                                    order);
        XHCI_DBG_VALUE("hcd: hub leaving, location/slot/hubs",
                       (p->PortId << 16) | (dev->SlotId << 8) | count);
    }

    for (k = 0; k < count; k++) {
        hub = &hc->Hubs[order[k]];
        hub->Draining = 1;
        for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
            q = HcdHubPort(hc, hub, n);
            if (q->Device != NULL) {
                hcdDeviceFreeze(hc, q->Device);
                hcdReportGone(hc, q);
            }
        }
    }
    hcdDeviceFreeze(hc, dev);
    hcdReportGone(hc, p);

    if (how == HCD_GO_UNPLUG) {
        for (k = 0; k < count; k++) {
            hub = &hc->Hubs[order[k]];
            for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
                q = HcdHubPort(hc, hub, n);
                if (q->Device != NULL && q->Device->Hub == NULL) {
                    hcdDeviceStop(hc, q->Device);
                }
            }
            if (hub->Device != NULL) {
                hcdDeviceStop(hc, hub->Device);
            }
        }
        if (dev->Hub == NULL) {
            hcdDeviceStop(hc, dev);
        }
    }

    for (k = 0; k < count; k++) {
        hcdHubGo(hc, &hc->Hubs[order[k]], p, how, powered);
    }
    return hcdDeviceGo(hc, p, how, powered);
}

/* ----------------------------------------------------------------------- */
/* Dropping and detaching                                                   */
/* ----------------------------------------------------------------------- */

/* A port whose slot HCRST took: its record goes without a command - a hub's
 * subtree first (hcdSubtreeGo) - its PDO off the bus, and its machine where
 * a disconnect would put it, waiting in Gone, by serial, for a PDO PnP still
 * holds. */
static VOID hcdDropPort(PXHCI_CORE hc, PHCD_PORT p)
{
    XHCI_ENUM_EVENT event;
    XHCI_ENUM_ACTION act;

    hcdConnectGen(hc, p);
    if (p->Device != NULL) {
        p->AwaitSerial = hcdSubtreeGo(hc, p, HCD_GO_TAKEN, 0);
    }
    hcdEventInit(&event, XHCI_ENUM_EV_DISCONNECT, 1);
    (VOID)XhciEnumStep(&p->Enum, &event, &act);
    (VOID)hcdSettleGone(hc, p);
}

/* Every device's URBs drained before any one device is waited out
 * (HcdIoDeviceDrain). The slot is gone for each. */
static VOID hcdDrainAll(PXHCI_CORE hc)
{
    ULONG i;

    for (i = 0; i < HCD_PORT_COUNT; i++) {
        if (hc->Ports[i].Device != NULL) {
            (VOID)HcdIoDeviceDrain(hc, hc->Ports[i].Device);
        }
    }
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        if (hc->SlotDevice[i] != NULL) {
            (VOID)HcdIoDeviceDrain(hc, hc->SlotDevice[i]);
        }
    }
}

/*
 * HCRST took every slot (an invalidation), or the controller stops: drop every
 * record without a command - the quarantined ones in SlotDevice[] with the
 * ports' - take each port's PDO off the bus, and put each machine where a
 * disconnect would, with the slot already gone. The root ports take their
 * hubs' subtrees with them; a port left holding a device in a hub already
 * departing (a teardown a halt cut short) is dropped after them. A port whose
 * PDO PnP still holds waits in Gone for its removal; the rescan that follows
 * finds what is connected now.
 */
static VOID hcdDropAll(PXHCI_CORE hc)
{
    PHCD_HUB hub;
    ULONG i;
    ULONG n;

#if defined(XHCI_FLAVOUR_QEMU)
    if (!hc->QemuDropLate) {
        hcdDrainAll(hc);
    }
#else
    hcdDrainAll(hc);
#endif
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        hcdDropPort(hc, &hc->Ports[i]);
    }
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used) {
            continue;
        }
        for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
            hcdDropPort(hc, HcdHubPort(hc, hub, n));
        }
    }
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        /* A quarantined record's PDOs went with its teardown; any other
         * left here never had its PDOs reported missing, and a PDO must
         * not keep naming a freed record. */
        if (hc->SlotDevice[i] != NULL) {
            (VOID)HcdDevicePdoGone(hc->Host, hc->SlotDevice[i]);
        }
        hcdDeviceFree(hc, hc->SlotDevice[i]);
    }
    HcdStrictForgetSlots(&hc->Strict);
    hc->SlotSweep = 0;
}

/* ----------------------------------------------------------------------- */
/* Devices kept across a resume's re-initialization                        */

/* ----------------------------------------------------------------------- */

/* How long a kept root port's link may take to show its device after the
 * re-initialization ran the controller (a SuperSpeed link trains by
 * itself), before the restore takes the port as empty. */
#define HCD_RKEEP_LINK_MS       1000UL

/* The temporary pool references a kept device's rings are held under
 * until its new slot is enabled: above every slot id. */
#define HCD_RKEEP_REF_BASE      0x100UL

/* 1 when the active configuration holds an interface of class 08 at any
 * of its alternates - a UAS setting may sit behind a vendor alternate 0
 * (XhciXportChoose takes it) - or the bus chose a storage transport for
 * one of its PDOs; *count is how many interface numbers carry class 08.
 * The configuration as the device gave it (dev->Config); a malformed walk
 * answers 1, so the stricter storage rules apply. Thread only. */
static ULONG hcdRkeepStorage(PHCD_USB_DEVICE dev, PULONG count)
{
    ULONG seen[8];
    PUCHAR c;
    ULONG len;
    ULONG at;
    ULONG num;
    ULONG n;

    *count = 0;
    c = dev->Config;
    len = dev->ConfigLength;
    if (c == NULL || len < 9) {
        return dev->XportCount != 0 ? 1UL : 0UL;
    }
    for (n = 0; n < 8; n++) {
        seen[n] = 0;
    }
    n = 0;
    for (at = 0; at + 2 <= len;) {
        if (c[at] < 2 || at + c[at] > len) {
            *count = 0xFFUL;
            return 1;
        }
        if (c[at + 1] == 4 && c[at] >= 9 && c[at + 5] == 0x08) {
            /* One per interface number, whichever of its alternates. */
            num = (ULONG)c[at + 2];
            if ((seen[num >> 5] & (1UL << (num & 31UL))) == 0) {
                seen[num >> 5] |= 1UL << (num & 31UL);
                n++;
            }
        }
        at += c[at];
    }
    *count = n;
    return (n != 0 || dev->XportCount != 0) ? 1UL : 0UL;
}

/* Whether no other device the host presents carries dev's serial: the
 * contract's serial hold balanced at once by its unhold (record 0050,
 * section 5, pair 6; record 0061, section 12). Thread only; no lock of the
 * contract held. */
static ULONG hcdSerialUnique(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_BOOL unique;

    unique = RdcuSvcSerialHold((RDCU_HOST *)hc->Host, (RDCU_DEV *)dev->Host);
    RdcuSvcSerialUnhold((RDCU_HOST *)hc->Host);
    return unique ? 1UL : 0UL;
}

/* What XhciEnumResumeKeep decides on, read for the device on root port or
 * hub port p. Context: powered controller work, no contract lock held
 * on entry. Takes short controller and serial holds; observes the host
 * only after releasing them. */
static ULONG hcdRkeepFlags(PXHCI_CORE hc, PHCD_PORT p,
                           PHCD_USB_DEVICE dev, ULONG allowDeepIso)
{
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD oldIrql;
    RDCU_U32 clients;
    ULONG storage;
    ULONG serial;
    ULONG flags;
    ULONG dci;
    ULONG resumePauses;

    flags = 0;
    if (p->Hub == NULL) {
        flags |= XHCI_RKEEP_F_ROOT;
    }
    if (dev->Hub != NULL) {
        flags |= XHCI_RKEEP_F_HUB;
    }
    /* A device a left or aborted command named, or one failed alone, is never
     * kept; it is enumerated afresh. */
    if (dev->Gone || dev->Ep0Stuck || dev->CycleAbandon ||
        dev->Ep0Abandoned || dev->SlotFatal || dev->HoldAsked ||
        dev->Abandoned || dev->FuncRelease != 0 || HCD_DEV_FROZEN(dev)) {
        flags |= XHCI_RKEEP_F_FAULTED;
    }
    if (dev->Susp.State != XHCI_SUSP_ACTIVE || dev->FwArmedAll != 0) {
        flags |= XHCI_RKEEP_F_SUSPENDED;
    }
    /* A pause still standing between the thread's passes is a failure's
     * (a refused ABORT_PIPE leaves its pipe paused for the reset it asked
     * for, whose invalidation drops the device): the replay resumes only
     * the quiet's own pause, so a kept device would hold that pipe's
     * requests for good. */
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    resumePauses = dev->BotCapturePaused + dev->ResumePortFence;
    if (dev->Ep0Pipe.Paused > resumePauses) {
        flags |= XHCI_RKEEP_F_FAULTED;
    }
    for (dci = 2; dci < 32; dci++) {
        pipe = dev->Pipes[dci];
        if (pipe != NULL && pipe->Paused > resumePauses) {
            flags |= XHCI_RKEEP_F_FAULTED;
        }
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    for (dci = 2; dci < 32; dci++) {
        pipe = dev->Pipes[dci];
        if (pipe != NULL && pipe->TransferType == XHCI_PIPE_XFER_ISOCH &&
            !(allowDeepIso && hc->IsoQueueMs != 0 && HCD_ISO_DEEP(pipe))) {
            flags |= XHCI_RKEEP_F_ISOCH;
        }
    }
    /* A whole-device driver may select another configuration than index 0 (an
     * unsplit device), which dev->Config does not describe. */
    if (dev->ConfigValue != 0 &&
        (dev->Config == NULL || dev->ConfigLength < 9 ||
         dev->ConfigValue != (ULONG)dev->Config[5])) {
        flags |= XHCI_RKEEP_F_OTHER_CFG;
    }
    if (hcdRkeepStorage(dev, &storage)) {
        flags |= XHCI_RKEEP_F_STORAGE;
        if (storage == 1 && dev->XportCount == 1 &&
            dev->XportTransport == XHCI_XPORT_UAS) {
            flags |= XHCI_RKEEP_F_UAS;
        }
    }
    /* A serial counts only with no twin of it present on this driver's
     * controllers. */
    serial = XhciEnumKeepSerial(dev->SerialState == HCD_SERIAL_OK,
                                dev->SerialId[0] != 0,
                                (dev->SerialState == HCD_SERIAL_OK &&
                                 dev->SerialId[0] != 0)
                                    ? !hcdSerialUnique(hc, dev)
                                    : 0UL);
    if (serial) {
        flags |= XHCI_RKEEP_F_SERIAL;
    }
    /* The Bulk-Only keep's inputs (hcd_bot.c). */
    flags |= XhciBotFlags(hc, dev);
    /* BNumInterfaces of the configuration the bus read. */
    if (dev->Config != NULL && dev->ConfigLength > 4 && dev->Config[4] == 1) {
        flags |= XHCI_RKEEP_F_ONE_IFACE;
    }
    /* Section 4.3.3: the function's quiet declaration for this sleep. */
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (XhciEnumQuietValid(dev->QuietMark, hc->MarkGen)) {
        flags |= XHCI_RKEEP_F_QUIET;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    clients = RdcuSvcDevClientState((RDCU_HOST *)hc->Host, (RDCU_DEV *)dev->Host);
    if (clients & RDCU_DEV_CLIENT_STARTED) {
        flags |= XHCI_RKEEP_F_STARTED;
    }
    if (clients & RDCU_DEV_CLIENT_SUSPENDED) {
        flags |= XHCI_RKEEP_F_SUSPENDED;
    }
    if (clients & RDCU_DEV_CLIENT_BUSY) {
        flags |= XHCI_RKEEP_F_BUSY;
    }
    return flags;
}

/* Context: powered work under the power gate, no locks held. */
ULONG HcdEnumBotCaptureEligible(PXHCI_CORE hc, PHCD_PORT p)
{
    ULONG flags;

    flags = hcdRkeepFlags(hc, p, p->Device, 1);
    return (flags & XHCI_RKEEP_F_BOT) &&
           XhciEnumResumeKeep(hc->ResumeKeepOn, flags) == XHCI_RKEEP_KEEP;
}

/* Context: powered work, no locks held; may take the BOT capture latch. */
static ULONG hcdRkeepDecide(PXHCI_CORE hc, PHCD_PORT p)
{
    PHCD_USB_DEVICE dev;
    ULONG flags;
    ULONG why;

    dev = p->Device;
    flags = hcdRkeepFlags(hc, p, dev, 1);
    why = XhciEnumResumeKeep(hc->ResumeKeepOn, flags);
    if (why == XHCI_RKEEP_KEEP && (flags & XHCI_RKEEP_F_BOT) != 0 &&
        !XhciBotLatch(hc, dev)) {
        why = dev->BotCaptureWhy == XHCI_RKEEP_WHY_BOT_STOPPED ?
              XHCI_RKEEP_WHY_BOT_STOPPED : XHCI_RKEEP_WHY_BOT_STATE;
    }
    if (dev->BotProbeFault && why == XHCI_RKEEP_KEEP) {
        why = XHCI_RKEEP_WHY_BOT_STATE;
    }
    XHCI_DBG_VALUE("hcd: resume keep, port/flags/why",
                   (p->PortId << 24) | ((flags & 0xFFFFUL) << 8) | why);
    XhciLogNote(&hc->Hc, "resume.keep.port", (p->PortId << 8) | why);
    return why;
}

/*
 * The device on root port or hub port p, whose SuperSpeed link the inspection
 * just read in SS.Inactive or Compliance Mode, decided (XhciEnumLinkKeep, L2)
 * and, when kept, restored in place (HcdCfgLinkKeep, L3): a root port's warm
 * reset XhciLinkPortFeed charged and will not write is taken back first, since
 * the restore's own reset charges its own; the link's absence through that
 * reset is the driver's, and on a root port the recovered connection is
 * observed after it (a hub port's reset observes its own). Returns
 * HCD_LKEEP_NONE when not attempted, KEPT, or FAILED with the cycle asked.
 * Thread only, powered, under the power gate (an inspection).
 */
static ULONG hcdLinkKeep(PXHCI_CORE hc, PHCD_PORT p)
{
    PXHCI_EXTENSION ext;
    PHCD_USB_DEVICE dev;
    ULONG recent;
    ULONG flags;
    ULONG where;
    ULONG now;
    ULONG why;
    ULONG ok;

    ext = &hc->Hc;
    dev = p->Device;
    if (dev == NULL || dev->Location == 0) {
        return HCD_LKEEP_NONE;
    }
    where = dev->Location << 16;
    flags = hcdRkeepFlags(hc, p, dev, 0);
    now = HcdTolNow(hc->Host);
    recent = XhciEnumLinkKeepRecent(dev->LinkKeepCount, dev->LinkKeepFirst,
                                    now);
    why = XhciEnumLinkKeep(hc->LinkKeepOn, flags, recent);
    XhciLogNote(ext, "link.keep", where | why);
    XHCI_DBG_VALUE("hcd: link keep, location/why", where | why);
    if (why != XHCI_LKEEP_KEEP) {
        return HCD_LKEEP_NONE;
    }
    if (recent == 0) {
        dev->LinkKeepFirst = now;
    }
    dev->LinkKeepCount = recent + 1;
    if (p->Hub == NULL) {
        XhciLinkRefund(&p->Link);
    }
    HcdTolLocRecovery(hc, p);
    ok = HcdCfgLinkKeep(hc, dev);
    if (ok && p->Hub == NULL) {
        HcdTolLocObserve(hc, p, 1, 1, 0);
    }
    XhciLogNote(ext, "link.keep.done", where | ok);
    XHCI_DBG_VALUE("hcd: link keep done, location/restored", where | ok);
    return ok ? HCD_LKEEP_KEPT : HCD_LKEEP_FAILED;
}

/* The kept device's pool rings, which XhciPoolInit has just freed, taken
 * back under its temporary reference before anything else can acquire
 * them. 0 when one cannot be had: the device is then dropped. Thread
 * only. */
static ULONG hcdRkeepClaim(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           ULONG ref)
{
    PXHCI_EXTENSION ext;
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD oldIrql;
    ULONG ok;
    ULONG dci;

    ext = &hc->Hc;
    ok = 1;
    XhciControllerLockAcquire(ext, &oldIrql);
    dev->ResumeRef = ref;
    for (dci = 2; dci < 32 && ok; dci++) {
        pipe = dev->Pipes[dci];
        if (pipe != NULL && pipe->PoolIndex != 0xFFFFFFFFUL &&
            XhciPoolClaim(&ext->RingPool, ref, pipe->PoolIndex) !=
                XHCI_POOL_OK) {
            ok = 0;
        }
    }
    XhciControllerLockRelease(ext, oldIrql);
    return ok;
}

/* A kept device whose restore failed, on its root port: its temporary
 * rings released, then today's departure - its slot given back when the
 * restore had enabled one (HCD_GO_UNPLUG), else none to give (taken by
 * HCRST) - its PDOs reported missing and its URBs completed as any
 * device's, and the machine where a disconnect puts it, so the port's
 * next inspection enumerates what is there afresh (K7). Thread only. */
static VOID hcdRkeepDrop(PXHCI_CORE hc, PHCD_PORT p)
{
    XHCI_ENUM_EVENT event;
    XHCI_ENUM_ACTION act;
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;

    dev = p->Device;
    hc->ResumeKeepFailed++;
    XHCI_DBG_VALUE("hcd: resume keep failed, dropping, port", p->PortId);
    if (dev->ResumeRef != 0) {
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        (VOID)XhciPoolReleaseDevice(&hc->Hc.RingPool, dev->ResumeRef);
        dev->ResumeRef = 0;
        XhciControllerLockRelease(&hc->Hc, oldIrql);
    }
    hcdConnectGen(hc, p);
    p->AwaitSerial = hcdSubtreeGo(hc, p,
                                  dev->SlotId != 0 ? HCD_GO_UNPLUG
                                                   : HCD_GO_TAKEN,
                                  1);
    hcdEventInit(&event, XHCI_ENUM_EV_DISCONNECT, 1);
    (VOID)XhciEnumStep(&p->Enum, &event, &act);
    (VOID)hcdSettleGone(hc, p);
}

/*
 * The kept device on root port p restored in place (K5, K6): the link
 * awaited, the port reset at the speed it had, a new slot enabled and
 * given the record, its rings moved to that slot, Address Device; the
 * device descriptor, the whole configuration descriptor and - for a
 * storage device - the serial number read and compared with the record's;
 * then the pipes' endpoints, configuration and alternates replayed
 * (HcdCfgResumeReplay). The port's change bits are acknowledged once, after
 * the reset, so its inspection takes the device as present; a connection
 * or enable change after that fails the restore.
 * Returns 0 on any failure, with the device as the failure left it for
 * hcdRkeepDrop. Thread only, powered.
 */
ULONG HcdThreadSameIdentity(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PUCHAR s;
    char serial[XHCI_SERIAL_ID_BYTES];
    ULONG bytes;
    ULONG i;

    s = (PUCHAR)hc->ScratchVa;
    if (s == NULL) {
        return 0;
    }
    if (dev->Config != NULL && dev->ConfigLength != 0) {
        bytes = 0;
        if (!hcdGetConfig(hc, dev, dev->ConfigLength, &bytes) ||
            bytes != dev->ConfigLength) {
            return 0;
        }
        if (dev->ConfigLength > HCD_SCRATCH_CONTROL_BYTES) {
            s = (PUCHAR)hc->ConfigDmaVa;
        }
        for (i = 0; i < bytes; i++) {
            if (s[i] != dev->Config[i]) {
                XHCI_DBG_TEXT("hcd: kept device, configuration differs");
                return 0;
            }
        }
    }
    if (dev->SerialState == HCD_SERIAL_OK) {
        for (i = 0; i < XHCI_SERIAL_ID_BYTES; i++) {
            serial[i] = dev->SerialId[i];
        }
        dev->SerialState = HCD_SERIAL_UNREAD;
        if (!HcdDeviceReadSerial(hc, dev) ||
            dev->SerialState != HCD_SERIAL_OK) {
            return 0;
        }
        for (i = 0; i < XHCI_SERIAL_ID_BYTES; i++) {
            if (serial[i] != dev->SerialId[i]) {
                XHCI_DBG_TEXT("hcd: kept device, serial number differs");
                return 0;
            }
            if (serial[i] == 0) {
                break;
            }
        }
    }
    return 1;
}

static ULONG hcdRkeepRestore(PXHCI_CORE hc, PHCD_PORT p)
{
    PXHCI_EXTENSION ext;
    PHCD_USB_DEVICE dev;
    XHCI_TRB trb;
    XHCI_LOCK_WORD oldIrql;
    PUCHAR s;
    ULONG control;
    ULONG portsc;
    ULONG waited;
    ULONG speed;
    ULONG after;
    ULONG prWait;
    ULONG rank;
    ULONG bytes;
    ULONG slotId;
    ULONG code;
    ULONG i;

    ext = &hc->Hc;
    dev = p->Device;
    s = (PUCHAR)hc->ScratchVa;
    if (hcdHalted(hc) || hc->ScratchHeld || s == NULL) {
        return 0;
    }
    portsc = XhciReadPortsc(ext, p->PortId);
    for (waited = 0; waited < HCD_RKEEP_LINK_MS &&
                     (portsc == 0xFFFFFFFFUL ||
                      (portsc & XHCI_PORTSC_CCS) == 0);
         waited += HCD_POLL_STEP_MS) {
        (VOID)RdcuSvcSleep((RDCU_HOST *)hc->Host, HCD_POLL_STEP_MS);
        portsc = XhciReadPortsc(ext, p->PortId);
    }
    speed = 0;
    if (portsc == 0xFFFFFFFFUL || (portsc & XHCI_PORTSC_CCS) == 0 ||
        !hcdResetPort(hc, p, &speed, &after, &prWait) || speed != dev->Speed) {
        XHCI_DBG_VALUE("hcd: resume keep, port or speed, port/speed",
                       (p->PortId << 8) | speed);
        return 0;
    }
    p->LinkPsiv = speed;
    /* What the re-initialization and this reset raised is acknowledged now,
     * before the device is identified: a connection change seen after
     * this is a device that left or came during the restore, which fails
     * it (below). */
    portsc = XhciReadPortsc(ext, p->PortId);
    if (portsc == 0xFFFFFFFFUL) {
        return 0;
    }
    if ((portsc & XHCI_PORTSC_CHANGE_MASK) != 0) {
        XhciWritePortsc(ext, p->PortId,
                        XhciPortscClearChanges(portsc,
                                               portsc &
                                                   XHCI_PORTSC_CHANGE_MASK));
    }

    code = 0;
    if (XhciTrbEnableSlot(&trb, 0) == XHCI_RING_OK) {
        code = hcdCommand(hc, &trb, &control);
    }
    if (code != XHCI_CC_SUCCESS) {
        return 0;
    }
    slotId = XHCI_TRB_GET_SLOT_ID(control);
    if (slotId == 0 || slotId > XHCI_MAX_SLOTS ||
        hc->SlotDevice[slotId] != NULL) {
        HcdSvcRequestResetWhy(ext, XHCI_WHY_SLOT_ID, 0, p->PortId, 2);
        return 0;
    }
    XhciControllerLockAcquire(ext, &oldIrql);
    dev->SlotId = slotId;
    hc->SlotDevice[slotId] = dev;
    (VOID)XhciPoolRehome(&ext->RingPool, dev->ResumeRef, slotId);
    if (XhciPoolDeviceCount(&ext->RingPool, dev->ResumeRef) == 0) {
        dev->ResumeRef = 0;
    }
    XhciControllerLockRelease(ext, oldIrql);
    hc->Counters.SlotsEnabled++;
    if (dev->ResumeRef != 0) {
        return 0;
    }

    rank = dev->SsLinkRank;
    if (!hcdAddress(hc, p, dev->Mps0) || dev->SsLinkRank != rank) {
        XHCI_DBG_VALUE("hcd: resume keep, address or rank, port", p->PortId);
        return 0;
    }
    bytes = 0;
    if (!HcdThreadControl(hc, dev, 0x80, 6, 0x0100, 0, 18, &bytes) ||
        bytes != 18) {
        return 0;
    }
    for (i = 0; i < 18; i++) {
        if (s[i] != dev->DeviceDesc[i]) {
            XHCI_DBG_TEXT("hcd: resume keep, another device answered");
            return 0;
        }
    }
    if (!HcdThreadSameIdentity(hc, dev)) {
        return 0;
    }
    /* A storage device reopens only with no twin of its serial present; a
     * Bulk-Only drive after its medium check, in its own locked reopening
     * (hcd_bot.c). */
    if (dev->BotKeeping) {
        if (!XhciBotRestore(hc, dev)) {
            return 0;
        }
    } else if (!HcdCfgResumeReplay(hc, dev,
                                   hcdRkeepStorage(dev, &bytes))) {
        return 0;
    }
    /* Still the device that was identified: connected and enabled, with no
     * connection or enable change since the acknowledgement above. A change
     * is left for the port's inspection, which enumerates what is there
     * once the drop has taken this record. */
    portsc = XhciReadPortsc(ext, p->PortId);
    if (portsc == 0xFFFFFFFFUL || (portsc & XHCI_PORTSC_CCS) == 0 ||
        (portsc & XHCI_PORTSC_PED) == 0 ||
        (portsc & (XHCI_PORTSC_CSC | XHCI_PORTSC_PEC)) != 0) {
        XHCI_DBG_VALUE("hcd: resume keep, port changed meanwhile, PORTSC",
                       portsc);
        return 0;
    }
    /* The Bulk-Only drive's pipes reopen only now, after the port's last look
     * (hcd_bot.c). */
    if (dev->BotKeeping && !XhciBotReopen(hc, dev)) {
        return 0;
    }
    XHCI_DBG_VALUE("hcd: resume keep, restored, port/slot",
                   (p->PortId << 8) | slotId);
    return 1;
}

/*
 * The invalidation of a resume whose re-initialization succeeded, with
 * RdcUsbResumeKeep on: each root port's device that XhciEnumResumeKeep keeps
 * stays on its port with its PDOs listed and started and its pipe objects
 * whole - its slot gone with HCRST, its pipes paused and what they held
 * completed with a transport error (HcdCfgResumeQuiet), its rings claimed back
 * - and every other device leaves as hcdDropAll takes it. Then each kept
 * device is restored on its port (hcdRkeepRestore), or dropped there when that
 * fails (hcdRkeepDrop). Thread only, the power gate held, powered; controller
 * lock not held on entry.
 */
static VOID hcdResumeInvalidate(PXHCI_CORE hc)
{
    ULONG keep[XHCI_MAX_ROOT_PORTS];
    PHCD_USB_DEVICE dev;
    PHCD_HUB hub;
    XHCI_LOCK_WORD oldIrql;
    ULONG why;
    ULONG i;
    ULONG n;

    XHCI_DBG_TEXT("hcd: slots invalidated by a resume, keeping devices");
    hcdHoldsForget(hc, 1);
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        keep[i] = 0;
        dev = hc->Ports[i].Device;
        if (dev == NULL) {
            continue;
        }
        why = hcdRkeepDecide(hc, &hc->Ports[i]);
        if (why == XHCI_RKEEP_KEEP) {
            keep[i] = 1;
        } else {
            hc->ResumeKeepRefused++;
        }
    }
    /* The kept devices off their old slots, so nothing below frees them
     * and no command names a slot HCRST took; then every device drained -
     * a kept one by its quiet, a departing one as hcdDropAll drains it -
     * before any is waited out (a request waiting for map registers can
     * depend on another device's). */
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        if (!keep[i]) {
            continue;
        }
        dev = hc->Ports[i].Device;
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        if (dev->SlotId != 0 && dev->SlotId <= XHCI_MAX_SLOTS &&
            hc->SlotDevice[dev->SlotId] == dev) {
            hc->Hc.EndpointDoorbells[dev->SlotId] = 0;
            hc->SlotDevice[dev->SlotId] = NULL;
        }
        dev->SlotId = 0;
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        HcdCfgResumeQuiet(hc, dev);
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        XhciBotReplayPauseLocked(dev);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
    }
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        dev = hc->Ports[i].Device;
        if (dev != NULL && !keep[i]) {
            (VOID)HcdIoDeviceDrain(hc, dev);
        }
    }
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        dev = hc->SlotDevice[i];
        if (dev == NULL) {
            continue;
        }
        for (n = 0; n < XHCI_MAX_ROOT_PORTS; n++) {
            if (keep[n] && hc->Ports[n].Device == dev) {
                break;
            }
        }
        if (n == XHCI_MAX_ROOT_PORTS) {
            (VOID)HcdIoDeviceDrain(hc, dev);
        }
    }
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        if (keep[i]) {
            HcdCfgResumeSettle(hc, hc->Ports[i].Device);
        }
    }
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        if (!keep[i]) {
            hcdDropPort(hc, &hc->Ports[i]);
        }
    }
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used) {
            continue;
        }
        for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
            hcdDropPort(hc, HcdHubPort(hc, hub, n));
        }
    }
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        if (hc->SlotDevice[i] != NULL) {
            (VOID)HcdDevicePdoGone(hc->Host, hc->SlotDevice[i]);
        }
        hcdDeviceFree(hc, hc->SlotDevice[i]);
    }
    HcdStrictForgetSlots(&hc->Strict);
    hc->SlotSweep = 0;
    hc->ScratchTainted = 0;
    hc->ScratchHeld = 0;
    /* Every kept device's rings claimed before any is restored: a
     * restore's Enable Slot and the pipes it configures must not meet a
     * ring another kept device still has to claim. */
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        if (keep[i] &&
            !hcdRkeepClaim(hc, hc->Ports[i].Device, HCD_RKEEP_REF_BASE + i)) {
            keep[i] = 2;
        }
    }
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        if (keep[i] == 0) {
            continue;
        }
        if (keep[i] == 1 && hcdRkeepRestore(hc, &hc->Ports[i])) {
            hc->ResumeKept++;
            /* Section 4.3.3: what the function's wake check reads. */
            XhciControllerLockAcquire(&hc->Hc, &oldIrql);
            hc->Ports[i].Device->ResumeEpoch++;
            XhciControllerLockRelease(&hc->Hc, oldIrql);
            continue;
        }
        /* Every kept device left is dropped even once a failed command
         * has asked for the controller's reset, so none stays slotless with
         * paused pipes should that reset be refused (a recovery window
         * spent). A slotless one goes with no command; one whose new slot
         * the controller may still own goes through Disable Slot, which a
         * halted controller refuses, leaving the record quarantined in
         * SlotDevice[] for the reset's invalidation, as any departure's. */
        hcdRkeepDrop(hc, &hc->Ports[i]);
    }
    XhciLogNote(&hc->Hc, "resume.keep",
                ((hc->ResumeKept & 0xFFUL) << 16) |
                    ((hc->ResumeKeepFailed & 0xFFUL) << 8) |
                    (hc->ResumeKeepRefused & 0xFFUL));
}

/* Context: work, controller lock held. Drop the local fence's pause. */
static VOID hcdResumeUnpauseLocked(PHCD_USB_DEVICE dev)
{
    ULONG dci;

    HcdIoPipeUnpauseLocked(&dev->Ep0Pipe);
    for (dci = 2; dci < 32; dci++) {
        if (dev->Pipes[dci] != NULL) {
            HcdIoPipeUnpauseLocked(dev->Pipes[dci]);
        }
    }
}

/* Context: work, controller lock and power gate held. Invalidating or
 * detaching slots takes precedence over the local replay. */
static VOID hcdResumeCancelPortsLocked(PXHCI_CORE hc)
{
    PHCD_PORT p;
    PHCD_USB_DEVICE dev;
    ULONG i;

    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        p = &hc->Ports[i];
        p->ResumeDevice = NULL;
        p->ResumeCsc = 0;
        dev = p->Device;
        if (dev != NULL && dev->ResumePortFence) {
            /* Close admission before dropping the pause on the old rings.
             * The invalidation or detach owns the rest of the departure. */
            dev->Gone = 1;
            dev->ResumePortFence = 0;
            hcdResumeUnpauseLocked(dev);
        }
    }
}

/* Context: powered work under the power gate, no locks held; may wait.
 * A confirmed Disable Slot is the proof that its DCBAA entry and rings
 * may be reused. Rehome ownership without freeing a pool index. */
static ULONG hcdRkeepPrepareLive(PXHCI_CORE hc, PHCD_PORT p)
{
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;
    volatile ULONG *dcbaa;
    ULONG slot;
    ULONG answer;
    ULONG ref;

    dev = p->Device;
    slot = dev->SlotId;
    answer = hcdDisableSlotId(hc, slot);
    if (answer != 1) {
        hcdDeviceFreeze(hc, dev);
        if (answer == HCD_DISABLE_LEFT) {
            dev->OwedQuarantine = 1;
        }
        hcdReportGone(hc, p);
        p->Device = NULL;
        hcdPortGone(hc, p, HCD_GO_UNPLUG, p->AwaitSerial);
        return 0;
    }
    dcbaa = XhciCommonAt(&hc->Hc, hc->Hc.Layout.DcbaaOffset + slot * 8UL);
    dcbaa[0] = dcbaa[1] = 0;
    HcdCfgResumeQuiet(hc, dev);
    HcdCfgResumeSettle(hc, dev);
    ref = HCD_RKEEP_REF_BASE + p->PortId - 1UL;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    XhciBotReplayPauseLocked(dev);
    hcdResumeUnpauseLocked(dev);
    dev->ResumeRef = ref;
    (VOID)XhciPoolRehome(&hc->Hc.RingPool, slot, ref);
    answer = XhciPoolDeviceCount(&hc->Hc.RingPool, slot) == 0;
    hc->Hc.EndpointDoorbells[slot] = 0;
    hc->SlotDevice[slot] = NULL;
    dev->SlotId = 0;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return answer;
}

/* Context: powered work, no locks held. The episode and generation
 * must still name the same port record when the pass consumes it. */
static VOID hcdResumePort(PXHCI_CORE hc, PHCD_PORT p)
{
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;

    dev = p->ResumeDevice;
    p->ResumeDevice = NULL;
    if (dev == NULL || p->Device != dev) {
        return;
    }
    if (p->ConnectGen != p->ResumeConnectGen || hc->MarkGen != p->ResumeMarkGen) {
        hcdRkeepDrop(hc, p);
        hcdPortInspectAgain(hc, p);
        return;
    }
    if (hcdRkeepDecide(hc, p) != XHCI_RKEEP_KEEP || !p->ResumeCsc ||
        dev->BotProbeFault || !dev->SlotId) {
        hc->ResumeKeepRefused++;
        hcdRkeepDrop(hc, p);
    } else if (hcdRkeepPrepareLive(hc, p) && hcdRkeepRestore(hc, p)) {
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        dev->ResumePortFence = 0;
        dev->ResumeEpoch++;
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        hc->ResumeKept++;
    } else if (p->Device != NULL) {
        hcdRkeepDrop(hc, p);
    } else {
        hc->ResumeKeepFailed++;
    }
    hcdPortInspectAgain(hc, p);
}

/* Context: powered work under the power gate, no locks held.
 * Depart an interrupted probe that still owns scratch before a sibling's
 * CSC replay can need it. Only the captured roots enter this pass. */
static VOID hcdResumePorts(PXHCI_CORE hc)
{
    PHCD_USB_DEVICE dev;
    ULONG i;

    if (hc->ScratchHeld > 0 && hc->ScratchHeld <= XHCI_MAX_SLOTS) {
        dev = hc->SlotDevice[hc->ScratchHeld];
        if (dev != NULL && dev->Location > 0 &&
            dev->Location <= XHCI_MAX_ROOT_PORTS) {
            hcdResumePort(hc, &hc->Ports[dev->Location - 1]);
        }
    }
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        hcdResumePort(hc, &hc->Ports[i]);
    }
}


static VOID hcdInvalidate(PXHCI_CORE hc)
{
    XHCI_DBG_TEXT("hcd: slots invalidated, dropping every device");
    hcdHoldsForget(hc, 1);
#if defined(XHCI_FLAVOUR_QEMU)
    /* RdcUsbQemuStageFault bit 20 (hcd.h): each device drained after its
     * report rather than every device first. */
    hc->QemuDropLate =
        (hc->StageOptions.QemuFault & HCD_STAGE_QEMU_DRAINLATE) != 0 ? 1UL : 0UL;
#endif
    hcdDropAll(hc);
#if defined(XHCI_FLAVOUR_QEMU)
    hc->QemuDropLate = 0;
#endif
    hc->ScratchTainted = 0;
    hc->ScratchHeld = 0;
}

/*
 * The containment's third step, once the controller is latched failed and
 * Unreadable and the thread has read Bus Master Enable back clear or failed
 * to: every device's transfers are drained before any device is waited out and
 * every device then leaves through the existing departure (hcdDropAll, as an
 * invalidation drops them). Without the proof the caller has pinned the common
 * buffer first, and that changes only what is kept: the controller names
 * nothing but this driver's memory, which the pin keeps for the boot, so the
 * clients' requests complete and the PDOs are removed as with the proof. The
 * slot is not given back either way: no command reaches a failed controller.
 * With RdcUsbDmaStaging 0, as before staging, a containment without the proof
 * drains instead: each device is marked Gone and every transfer kept under the
 * pinned-buffer rule. Only the controller thread calls it, the power gate
 * held. Context: work.
 */
VOID HcdEnumContain(PXHCI_CORE hc, ULONG proof)
{
    if (proof || hc->Staging) {
        /* On 98 SE and ME the PDOs this drop takes off the bus are carried in
         * the relations while PnP holds them stopped (HcdDevicePdoGone). */
        hc->ContainDropping = 1;
        hcdDropAll(hc);
        hc->ContainDropping = 0;
        return;
    }
    hcdDrainAll(hc);
}

/* One port as the root hub's removal leaves it: its device - a hub's
 * subtree first (hcdSubtreeGo) - off the bus, its slot disabled when powered
 * and otherwise left Abandoned for the first powered pass, its machine in
 * Empty. */
static VOID hcdDetachPort(PXHCI_CORE hc, PHCD_PORT p, ULONG powered)
{
    hcdConnectGen(hc, p);
    if (p->Device != NULL) {
        (VOID)hcdSubtreeGo(hc, p, HCD_GO_DETACH, powered);
    }
    p->AwaitSerial = 0;
    p->AwaitHub = NULL;
    XhciEnumReset(&p->Enum);
}

/* Context: work, controller lock held, after the last device drop. */
static VOID hcdEnumTeardownDoneLocked(PXHCI_CORE hc)
{
    hc->EnumTeardownPending = 0;
    hc->EnumDetachRequested = 0;
    RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->EnumDetachDone);
}

/*
 * The root hub is going (HcdEnumDetach): every device leaves the bus and every
 * machine starts again from Empty, so a root hub started again enumerates
 * afresh - the hubs' subtrees with the root ports', every hub object freed, a
 * departing one's leftovers too. With the controller unpowered no command can
 * run: the records are left Abandoned, and the first powered pass disables
 * their slots (hcdSweepAbandoned) unless an invalidation has dropped them
 * first.
 */
static VOID hcdDetach(PXHCI_CORE hc, ULONG powered)
{
    PHCD_HUB hub;
    XHCI_LOCK_WORD oldIrql;
    ULONG i;
    ULONG n;

    XHCI_DBG_TEXT("hcd: root hub detaching, dropping every device");
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        if (hc->Usb2FlapGuard) {
            hcdU2FlapClear(hc, i);
        }
        hcdDetachPort(hc, &hc->Ports[i], powered);
    }
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used) {
            continue;
        }
        for (n = 1; n <= HCD_HUB_MAX_PORTS; n++) {
            hcdDetachPort(hc, HcdHubPort(hc, hub, n), powered);
        }
        HcdHubForget(hc, hub);
        HcdHubFree(hc, hub);
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    for (i = 0; i < HCD_PORT_WORDS; i++) {
        hc->PortPdoStarted[i] = 0;
        hc->PortPdoRemoved[i] = 0;
        hc->PortCycle[i] = 0;
        hc->PortCycleCharge[i] = 0;
        hc->PortRepresent[i] = 0;
    }
    hcdEnumTeardownDoneLocked(hc);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/* ----------------------------------------------------------------------- */
/* The hubs' ports                                                          */
/* ----------------------------------------------------------------------- */

/* One hub port to look at: its GET_STATUS decided (hcd_hub.c) and the
 * decision fed to its machine, as hcdPortChanged feeds a root port's. */
static VOID hcdHubPortChanged(PXHCI_CORE hc, PHCD_HUB hub, ULONG n)
{
    XHCI_HUB_PORT_DECISION d;
    PHCD_PORT q;
    ULONG lk;

    q = HcdHubPort(hc, hub, n);
    if (!HcdHubPortLook(hc, hub, n, q->Enum.State, &d)) {
        /* A look that read nothing is owed again, a bounded number of times,
         * so a first answer does not take the port as looked at. */
        if (++q->LookFails < HCD_HUB_LOOK_TRIES) {
            hub->Changed |= 1UL << n;
        }
        return;
    }
    q->LookFails = 0;
    /* The link fell to SS.Inactive or Compliance Mode under a device, nothing
     * else in the sample: restored in place when it may be, and the look's
     * disconnect, recovery and connect are then not carried out; a failed
     * restore's cycle owns the port's next steps, and it is looked at
     * again. */
    if (q->HubSsRecover && d.Disconnect && !d.OverCurrent && !d.Repower &&
        q->Device != NULL && !hcdHalted(hc)) {
        lk = hcdLinkKeep(hc, q);
        if (lk != HCD_LKEEP_NONE) {
            q->HubSsRecover = 0;
            if (lk == HCD_LKEEP_FAILED) {
                hub->Changed |= 1UL << n;
            }
            return;
        }
    }
    if (d.Disabled && d.Disconnect && hc->Hc.Tol.Stats.Tolerance) {
        /* The hub disabled the port under its device: the re-enumeration is
         * charged to the location, and a refusal holds it, the device still
         * let go. */
        if (HcdTolLocCharge(hc, q, XHCI_TOL_CHARGE_REENUM)) {
            hc->Hc.Tol.Stats.Cycles[XHCI_TOL_CYCLE_PED]++;
        } else {
            hc->Hc.Tol.Stats.CyclesRefused++;
        }
    }
    if (d.Disconnect) {
        hcdFeed(hc, q, XHCI_ENUM_EV_DISCONNECT);
    }
    if (q->HubSsRecover) {
        /* A SuperSpeed hub port's link recovery: the warm reset only now, with
         * the device it held and that device's subtree torn down by the
         * disconnect just fed. */
        d.Connect = !hcdHalted(hc) && HcdSsHubPortRecover(hc, hub, n);
        q->HubSsRecover = 0;
    }
    /* A held location enumerates nothing (and a slot-fatal teardown's hold at
     * any RdcUsbTolerance value). */
    if (XhciTolLocHeld(hc->Hc.Tol.Stats.Tolerance, hcdTolLoc(hc, q))) {
        d.Connect = 0;
    }
    if (d.Connect && !hcdHalted(hc)) {
        hcdFeed(hc, q, XHCI_ENUM_EV_CONNECT);
    }
}

/* Every live hub, in object order: its news collected, each port it names
 * looked at, and its status-change pipe re-armed only after them. A hub
 * brought up during the pass is served in it if its object comes later, at the
 * next pass otherwise. */
static VOID hcdHubService(PXHCI_CORE hc, ULONG outstanding)
{
    PHCD_HUB hub;
    ULONG i;
    ULONG n;

    for (i = 0; i < HCD_MAX_HUBS && !hcdHalted(hc); i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used || hub->Draining || hub->Device == NULL ||
            hub->Refused) {
            continue;
        }
        HcdHubCollect(hc, hub);
        for (n = 1; n <= hub->Ports && !hcdHalted(hc); n++) {
            if (hub->Draining || hub->Device == NULL) {
                break;
            }
            if ((hub->Changed & (1UL << n)) == 0) {
                continue;
            }
            if (outstanding && HcdHubPort(hc, hub, n)->SettleDeferred) {
                /* Kept for when no first answer waits. */
                continue;
            }
            hub->Changed &= ~(1UL << n);
            hcdHubPortChanged(hc, hub, n);
        }
        if (!hub->Draining && hub->Device != NULL && !hcdHalted(hc)) {
            HcdHubRearm(hc, hub);
        }
    }
}

/*
 * The location tolerance's pass: each root port's over-current episode
 * stepped; a root port held unpowered read and its PP taken off again if
 * anything - a recovery's or a resume's reinitialization - put it back; a root
 * port with something to re-arm, a powered hold to release or a recovery's
 * disconnect to finish looked at, and inspected again when the hold is
 * released; a hub port whose stable disconnect is due looked at (its hub's
 * Changed bit, served by hcdHubService in this pass), so the evidence comes
 * from a look made when it was due and never from a late one; every location's
 * stable progress. A location never charged and never held costs no register
 * read and no hub request. At RdcUsbTolerance 0 the pass runs too, for the
 * locations a slot-fatal teardown charged (hcdSlotFatalService): no
 * over-current episode or unpowered hold exists there, and every other
 * location is neither charged nor held, so nothing else is read. Thread only,
 * powered, root hub started.
 */
static VOID hcdTolService(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PXHCI_TOL_LOC loc;
    PHCD_HUB hub;
    PHCD_PORT p;
    ULONG portsc;
    ULONG now;
    ULONG was;
    ULONG port;
    ULONG i;
    ULONG n;

    ext = &hc->Hc;
    now = HcdTolNow(hc->Host);
    for (port = 1; port <= ext->PortMap.PortCount &&
                   port <= XHCI_MAX_ROOT_PORTS && !hcdHalted(hc); port++) {
        if (!XhciPortIsManaged(&ext->PortMap, port)) {
            continue;
        }
        p = &hc->Ports[port - 1];
        loc = &ext->Tol.RootLoc[port - 1];
        if (p->TolOc.Phase != XHCI_TOL_OC_NONE) {
            hcdTolOcPass(hc, p, loc, now);
        } else if (XhciTolLocUnpowered(loc)) {
            hcdTolUnpower(hc, p, XhciReadPortsc(ext, port));
        } else if (loc->Hold != XHCI_TOL_HOLD_USB2_LOOP &&
                   (loc->Charged || loc->Hold != XHCI_TOL_HOLD_NONE ||
                    loc->RecoveryDisc)) {
            portsc = XhciReadPortsc(ext, port);
            if (portsc != 0xFFFFFFFFUL) {
                was = loc->Hold;
                /* A CSC not yet acknowledged is a connection change since
                 * the last look; the inspection it raised acknowledges it. */
                HcdTolLocObserve(hc, p, (portsc & XHCI_PORTSC_CCS) != 0,
                                 (portsc & XHCI_PORTSC_PP) != 0,
                                 (portsc & XHCI_PORTSC_CSC) != 0);
                if (was != XHCI_TOL_HOLD_NONE &&
                    loc->Hold == XHCI_TOL_HOLD_NONE) {
                    hcdPortInspectAgain(hc, p);
                }
            }
        }
        hcdTolProgress(hc, p, loc, now);
    }
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used || hub->Draining || hub->Device == NULL ||
            hub->Refused) {
            continue;
        }
        for (n = 1; n <= hub->Ports; n++) {
            p = HcdHubPort(hc, hub, n);
            loc = hcdTolLoc(hc, p);
            if (loc == NULL) {
                continue;
            }
            if (XhciTolLocDiscDue(loc, now)) {
                hub->Changed |= 1UL << n;
            }
            hcdTolProgress(hc, p, loc, now);
        }
    }
}

/*
 * The first answer's settle, at the end of a pass that enumerated: when
 * nothing is owed and nothing is in flight - no root port change (the reset's
 * own change included, so one more pass looks), no hub port look, no machine
 * between Empty and its rest, no send-back asked for in the window still on
 * its way to the companion - the generation the pass began under is settled. A
 * deferred port's owed look does not count: it waits for the settle. Thread
 * only, powered.
 */
static VOID hcdSettleCheck(PXHCI_CORE hc, ULONG asked)
{
    PXHCI_EXTENSION ext;
    PHCD_HUB hub;
    PHCD_PORT q;
    PHCD_HOLD h;
    XHCI_LOCK_WORD oldIrql;
    ULONG rootPending;
    ULONG hubPending;
    ULONG inFlight;
    ULONG settled;
    ULONG now;
    ULONG port;
    ULONG i;
    ULONG n;

    ext = &hc->Hc;
    rootPending = 0;
    hubPending = 0;
    inFlight = 0;
    for (port = 1; port <= ext->PortMap.PortCount &&
                   port <= XHCI_MAX_ROOT_PORTS; port++) {
        if (!XhciPortIsManaged(&ext->PortMap, port)) {
            continue;
        }
        q = &hc->Ports[port - 1];
        if (!XhciEnumAtRest(q->Enum.State) ||
            (q->LinkRecovering && !q->SettleDeferred)) {
            inFlight = 1;
        }
    }
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hub = &hc->Hubs[i];
        if (!hub->Used || hub->Draining || hub->Device == NULL ||
            hub->Refused) {
            continue;
        }
        for (n = 1; n <= hub->Ports; n++) {
            q = HcdHubPort(hc, hub, n);
            if ((hub->Changed & (1UL << n)) != 0 && !q->SettleDeferred) {
                hubPending = 1;
            }
            if (!XhciEnumAtRest(q->Enum.State)) {
                inFlight = 1;
            }
        }
    }

    settled = 0;
    now = hc->Usb2FlapGuard ? HcdTolNow(hc->Host) : 0;
    XhciControllerLockAcquire(ext, &oldIrql);
    for (port = 1; port <= ext->PortMap.PortCount &&
                   port <= XHCI_MAX_ROOT_PORTS; port++) {
        if (!XhciPortIsManaged(&ext->PortMap, port) ||
            hc->Ports[port - 1].SettleDeferred) {
            continue;
        }
        if (ext->Tol.RootLoc[port - 1].Hold == XHCI_TOL_HOLD_USB2_LOOP) {
            /* An unreadable expiry inspection leaves the guard held and
             * the inspection owed, even without a new port change. */
            if (hc->Usb2FlapGuard &&
                hcdU2FlapBackoffDue(&hc->Usb2Flap[port - 1], now)) {
                rootPending = 1;
            }
        } else if ((hc->PortChange[(port - 1) / 32UL] &
                    (1UL << ((port - 1) % 32UL))) != 0) {
            rootPending = 1;
        }
    }
    for (i = 0; i < HCD_MAX_HOLDS; i++) {
        h = &hc->Holds[i];
        if (h->Used && !XhciEnumSettleReached(hc->SettleDone, h->SettleGen) &&
            XhciEnumHoldInFlight(h->Pending, h->Hold.Kind, h->Hold.Companion,
                                 h->Hold.ConnectSeen)) {
            inFlight = 1;
        }
    }
    if (XhciEnumSettleQuiet(1, rootPending, hubPending, inFlight) &&
        !XhciEnumSettleReached(hc->SettleDone, asked)) {
        hc->SettleDone = asked;
        settled = 1;
    }
    XhciControllerLockRelease(ext, oldIrql);
    if (settled) {
        XHCI_DBG_VALUE("hcd: settle, generation settled", asked);
    }
}

/* Every deferred port given back to its ordinary service once no first
 * answer waits: a root port's look was kept owed in PortChange and a hub
 * port's in its hub's Changed, so the pass that follows takes them. Thread
 * only. */
static VOID hcdSettleUndefer(PXHCI_CORE hc)
{
    ULONG i;

    if (!hc->SettleDeferredNow) {
        return;
    }
    hc->SettleDeferredNow = 0;
    for (i = 0; i < HCD_PORT_COUNT; i++) {
        hc->Ports[i].SettleDeferred = 0;
    }
    for (i = 0; i < HCD_SETTLE_DEFER_HUB; i++) {
        hc->SettleDeferHub[i].RootPort = 0;
    }
    hc->SettleDeferHubFull = 0;
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
}

/*
 * The devices an event left unusable (hcd_dev.c, hcdSlotFatalMark): Table
 * 6-90's recovery for Incompatible Device Error is a Disable Slot (p.468), so
 * a published device leaves as CYCLE_PORT takes it - teardown, Disable Slot,
 * PDO reported missing - and enumerates afresh, through HcdEnumCycle, whose
 * request the CYCLE_PORT step of this same pass takes. A device not yet
 * published is the enumeration's own: the step the code failed already
 * disables its slot before any retry, a bounded number of times. A device
 * already departing is dropped by that departure. The automatic re-enumeration
 * is charged to the location's budget at every RdcUsbTolerance value, 0
 * included, or a device whose every Configure Endpoint answers the code would
 * be cycled for ever: once the budget is spent the device still goes - the
 * Disable Slot is the specification's and never skipped - but the location is
 * held, and enumerates again only after a stable disconnect re-arms it or a
 * controller start releases it (XhciTolLocActive keeps that observation
 * running at 0). Thread only, powered, root hub started.
 */
static VOID hcdSlotFatalService(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PHCD_USB_DEVICE dev;
    PHCD_PORT p;
    XHCI_LOCK_WORD oldIrql;
    ULONG charged;
    ULONG fatal;
    ULONG i;

    ext = &hc->Hc;
    for (i = 1; i <= XHCI_MAX_SLOTS && !hcdHalted(hc); i++) {
        dev = hc->SlotDevice[i];
        if (dev == NULL) {
            continue;
        }
        XhciControllerLockAcquire(ext, &oldIrql);
        fatal = dev->SlotFatal;
        dev->SlotFatal = 0;
        XhciControllerLockRelease(ext, oldIrql);
        if (!fatal) {
            continue;
        }
        p = (dev->Location != 0 && dev->Location <= HCD_PORT_COUNT)
                ? &hc->Ports[dev->Location - 1]
                : NULL;
        if (p == NULL || p->Device != dev || dev->Gone || dev->Abandoned ||
            dev->Presented == 0 || dev->PdoGroup == 0) {
            continue;
        }
        charged = hcdTolLocCharge(hc, p, XHCI_TOL_CHARGE_REENUM, 1);
        ext->IncompatibleDeviceTeardowns++;
        XhciLogNote(ext, "slot.fatal.cycle",
                    (p->PortId << 16) | (charged << 8) | i);
        XHCI_DBG_VALUE("hcd: slot-fatal code, device cycled, "
                       "location/charged", (p->PortId << 8) | charged);
        HcdEnumCycle(hc, p->PortId, dev->PdoGroup);
    }
}

/*
 * The device cycle's thread step: each device the event path marked
 * (HcdTolCycleMark), its mark read - a halt with no TD confirmed by its
 * endpoint's context, a stale one costing that read and nothing more - and
 * then taken. A mark whose device is no longer the one at its location, or
 * whose location saw a connect or a disconnect since, is dropped and counted.
 * Otherwise the cycle is charged to the location's budget (HcdTolLocCharge) by
 * one of two paths: a published device - its PDO and its group's serial,
 * HcdEnumCycle's own condition - through HcdEnumCycle, whose request the
 * CYCLE_PORT step of this same pass takes; a device not yet published through
 * the pre-PDO cycle, the port's machine fed XHCI_ENUM_EV_ABANDONED, whose
 * handler charges it (hcdCycleAfter). Charged or refused, the device goes: a
 * refusal holds the location, as the location tolerance's PED reconnect does.
 * Thread only, powered, root hub started.
 */
static VOID hcdCycleService(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PHCD_USB_DEVICE dev;
    PHCD_PORT p;
    XHCI_LOCK_WORD oldIrql;
    ULONG marked;
    ULONG reason;
    ULONG charged;
    ULONG gen;
    ULONG same;
    ULONG i;

    ext = &hc->Hc;
    if (!ext->Tol.Stats.Tolerance) {
        return;
    }
    for (i = 1; i <= XHCI_MAX_SLOTS && !hcdHalted(hc); i++) {
        dev = hc->SlotDevice[i];
        if (dev == NULL) {
            continue;
        }
        XhciControllerLockAcquire(ext, &oldIrql);
        marked = XhciTolMarkPending(&dev->CycleMark);
        XhciControllerLockRelease(ext, oldIrql);
        if (!marked || hcdCycleResolve(hc, dev) == XHCI_TOL_CYCLE_NONE) {
            continue;
        }
        reason = hcdCycleTake(hc, dev, &gen);
        p = (dev->Location != 0 && dev->Location <= HCD_PORT_COUNT)
                ? &hc->Ports[dev->Location - 1]
                : NULL;
        same = (p != NULL && p->Device == dev && !dev->Gone &&
                !dev->Abandoned) ? 1UL : 0UL;
        switch (XhciTolCycleAct(reason, same, gen,
                                p != NULL ? p->ConnectGen : gen + 1UL,
                                dev->Presented != 0 && dev->PdoGroup != 0)) {
        case XHCI_TOL_CYCLE_ACT_DROP:
            ext->Tol.Stats.CyclesDropped++;
            XhciLogNote(ext, "tol.cycle.dropped", (i << 8) | reason);
            break;
        case XHCI_TOL_CYCLE_ACT_PUBLISHED:
            charged = HcdTolLocCharge(hc, p, XHCI_TOL_CHARGE_REENUM);
            if (charged) {
                ext->Tol.Stats.Cycles[reason]++;
            } else {
                ext->Tol.Stats.CyclesRefused++;
            }
            XhciLogNote(ext, "tol.cycle",
                        (p->PortId << 16) | (charged << 8) | reason);
            XHCI_DBG_VALUE("hcd: device cycled, location/reason",
                           (p->PortId << 8) | reason);
            HcdEnumCycle(hc, p->PortId, dev->PdoGroup);
            break;
        case XHCI_TOL_CYCLE_ACT_PRE_PDO:
            XHCI_DBG_VALUE("hcd: device cycled pre-PDO, location/reason",
                           (p->PortId << 8) | reason);
            p->CycleReason = reason;
            hcdFeed(hc, p, XHCI_ENUM_EV_ABANDONED);
            break;
        default:
            break;
        }
    }
}

/*
 * A composite FDO's start (HcdEnumRepresent): the let-go function PDOs of each
 * marked port's device re-presented in place, when that device is still the
 * one the request's group serial stands for (hcdCycleOwns, CYCLE_PORT's own
 * test). Before this pass's settle check, so a start that asked before its
 * settle generation finds them listed in its first answer. Thread only,
 * powered, root hub started.
 */
static VOID hcdRepresentService(PXHCI_CORE hc)
{
    ULONG bits[HCD_PORT_WORDS];
    XHCI_LOCK_WORD oldIrql;
    ULONG serial;
    ULONG port;
    ULONG i;
    PHCD_PORT p;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    for (i = 0; i < HCD_PORT_WORDS; i++) {
        bits[i] = hc->PortRepresent[i];
        hc->PortRepresent[i] = 0;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    for (port = 1; port <= HCD_PORT_COUNT && !hcdHalted(hc); port++) {
        if ((bits[(port - 1) / 32UL] & (1UL << ((port - 1) % 32UL))) == 0) {
            continue;
        }
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        serial = hc->PortRepresentSerial[port - 1];
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        p = &hc->Ports[port - 1];
        if (hcdCycleOwns(p, serial)) {
            (VOID)HcdDevicePdoRepresentFunctions(hc->Host, p->Device);
        }
    }
}

/*
 * The thread's port service, under the power gate; `powered` is the
 * controller's state read under it. In order: an invalidation HCRST left, a
 * detach the root hub asked for, the abandoned slots' sweep, the PDO handshake
 * (PDO_REMOVED takes a Gone port to Empty and a connected one on to a new
 * enumeration, PDO_STARTED takes Present to Bound) at every port location,
 * then every root port marked changed, then every live hub's ports. Unpowered,
 * only a detach runs; the rest stays marked. Only the controller thread calls
 * it.
 */
/*
 * The ports in reset or enumeration, counted by the thread that owns the
 * machines and published under the controller lock for the poller's period.
 * Context: work (the thread).
 */
static VOID hcdPollPortsPublish(PXHCI_CORE hc)
{
    ULONG busy;
    ULONG state;
    ULONG i;

    busy = 0;
    for (i = 0; i < HCD_PORT_COUNT; i++) {
        state = hc->Ports[i].Enum.State;
        if ((state >= XHCI_ENUM_DEBOUNCE &&
             state <= XHCI_ENUM_CONFIG_FULL) ||
            state == XHCI_ENUM_BOS5 || state == XHCI_ENUM_BOS_FULL) {
            busy++;
        }
    }
    HcdPollPortsBusy(hc, busy);
}

/* Every HCRST, a start's included: the engine's command generation starts
 * again at 0 (XhciCommandInit), so the waiter's abort mark goes with the debt.
 * Context: deferred, controller lock held. */
VOID HcdEnumLeftHcrstLocked(PXHCI_CORE hc)
{
    if (hc->Left.Owed != XHCI_LEFT_CLEAR || hc->Left.EnableHeld) {
        XhciLogNoteLocked(&hc->Hc, "cmd.left.hcrst",
                          (hc->Left.Owed << 8) | hc->Left.EnableHeld);
    }
    XhciLeftDebtHcrst(&hc->Left);
    XhciCmdAbortClear(&hc->CmdAbort);
    hc->InputHeldSlot = 0;
    /* The reinitialization looks at every port afresh, so every deferred
     * enumeration's obligation ends here - by its generation, walking no port
     * in this context; a flag of an older generation reads as clear
     * (XhciEnumDefersRenew). */
    XhciEnumDefersRenew(&hc->EnumDefers);
}

/* Port p's deferred-enumeration obligation ended, idempotently: the count
 * moves only for a flag of the current generation (XhciEnumDeferDrop).
 * Controller lock held. */
static VOID hcdDeferDropLocked(PXHCI_CORE hc, PHCD_PORT p)
{
    XhciEnumDeferDrop(&hc->EnumDefers, &p->EnumDefer);
}

/* The obligation taken (or a standing one replaced) for port p, whose
 * Enable Slot admission refused. Thread only. */
static VOID hcdDeferTake(PXHCI_CORE hc, PHCD_PORT p)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    XhciEnumDeferTake(&hc->EnumDefers, &p->EnumDefer, p->ConnectGen);
    XhciLogNoteLocked(&hc->Hc, "enum.deferred", p->PortId);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/*
 * The deferred enumerations served whenever admission is open again - no debt,
 * the Enable Slot not held, the controller neither failed nor halted, its
 * thread not stopping, the root hub started - whichever way the debt cleared
 * (the settlement's clearing, or a successful Restore State's,
 * HcdEnumLeftRestored). Each flag of the current generation is cleared; its
 * port is resumed only if it still owns the slotless deferred failure it was
 * taken for (Failed, cause DEFERRED, no slot, no device, no PDO, its
 * ConnectGen unchanged) and its place is still the bus's (a root port; or a
 * hub's port whose hub is not departing and has its device). Resuming is the
 * machine put back to Empty and the port's ordinary inspection owed - a root
 * port's, or a hub's port by its hub's Changed - so every gate the inspection
 * applies still applies (holds, latches, selective suspend, the power gate);
 * no connect is fed here. Thread only, powered.
 */
static VOID hcdDeferService(PXHCI_CORE hc)
{
    ULONG resume[HCD_PORT_WORDS];
    XHCI_LOCK_WORD oldIrql;
    PHCD_PORT p;
    ULONG resumed;
    ULONG dropped;
    ULONG served;
    ULONG i;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (!XhciEnumDefersOpen(&hc->EnumDefers,
                            hc->Left.Owed == XHCI_LEFT_CLEAR ? 1UL : 0UL,
                            hc->Left.EnableHeld,
                            hc->Hc.ControllerFailed ? 1UL : 0UL,
                            hcdHalted(hc) ? 1UL : 0UL,
                            hc->ThreadStop ? 1UL : 0UL,
                            hc->RootHubStarted ? 1UL : 0UL)) {
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return;
    }
    dropped = 0;
    for (i = 0; i < HCD_PORT_WORDS; i++) {
        resume[i] = 0;
    }
    for (i = 0; i < HCD_PORT_COUNT; i++) {
        p = &hc->Ports[i];
        served = XhciEnumDeferServe(
            &hc->EnumDefers, &p->EnumDefer, &p->Enum,
            p->Device != NULL ? 1UL : 0UL, p->ConnectGen,
            (p->Hub == NULL ||
             (!p->Hub->Draining && p->Hub->Device != NULL))
                ? 1UL
                : 0UL);
        if (served == XHCI_ENUM_DEFER_RESUME) {
            resume[i / 32UL] |= 1UL << (i % 32UL);
        } else if (served == XHCI_ENUM_DEFER_DROP) {
            dropped++;
        }
    }
    /* Every current flag was just cleared: what the count still says was
     * a flag no longer reachable, and is not owed. */
    hc->EnumDefers.Count = 0;
    XhciControllerLockRelease(&hc->Hc, oldIrql);

    resumed = 0;
    for (i = 0; i < HCD_PORT_COUNT; i++) {
        if ((resume[i / 32UL] & (1UL << (i % 32UL))) == 0) {
            continue;
        }
        p = &hc->Ports[i];
        XhciEnumReset(&p->Enum);
        if (p->Hub == NULL) {
            hcdPortInspectAgain(hc, p);
        } else {
            p->Hub->Changed |= 1UL << p->Number;
        }
        resumed++;
    }
    hc->EnumDeferredResumed += resumed;
    hc->EnumDeferredDropped += dropped;
    XhciLogNote(&hc->Hc, "cmd.left.enum", (resumed << 16) | dropped);
    if (resumed != 0) {
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
}

/* Whether a record names `slot`: SlotDevice[] holds one there, or any
 * record - a device, a quarantined or an owed one - carries it. Controller
 * lock held. */
static ULONG hcdLeftSlotOwnedLocked(PXHCI_CORE hc, ULONG slot)
{
    ULONG i;

    if (slot <= XHCI_MAX_SLOTS && hc->SlotDevice[slot] != NULL) {
        return 1;
    }
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        if (hc->SlotDevice[i] != NULL && hc->SlotDevice[i]->SlotId == slot) {
            return 1;
        }
    }
    return 0;
}

/* Whether the settlement's list holds `slot` already. Controller lock
 * held. */
static ULONG hcdLeftListedLocked(PXHCI_CORE hc, ULONG slot)
{
    return XhciLeftDebtListed(&hc->Left, slot);
}

/* An entry the list cannot hold is never dropped: the overflow fails the
 * settlement at the pass, with the reset (XhciLeftDebtAdd). The present
 * producers add at most 32 records and one slotless entry to a list of 33,
 * so it is not met. Controller lock held. */
static VOID hcdLeftListAddLocked(PXHCI_CORE hc, ULONG kind, ULONG slot)
{
    if (!XhciLeftDebtAdd(&hc->Left, kind, slot)) {
        XhciLogNoteLocked(&hc->Hc, "cmd.settle.overflow",
                          (kind << 8) | (slot & 0xFFUL));
    }
}

/*
 * The settlement's list, written under the lock as the debt moves to SETTLING:
 * every record the root hub's removal quarantined as owed, child before parent
 * (the deepest tier first), then, for a left command that names no device, its
 * end as XhciTolLeftSlotlessEnd decides it - a left Enable Slot's returned
 * Slot ID checked first (XhciTolLeftSlotCheck: matched, Success, within
 * CONFIG.MaxSlotsEn read now, owned by no record, its DCBAA entry zero, not
 * listed already; the check that failed noted, cmd.left.slot), its Disable
 * Slot listed only if every check holds; otherwise the reset owed as the debt
 * clears (CMD_KEPT, the TRB type). A left command that names a device lists
 * nothing of its own: its record's mark carries the rest. Controller lock
 * held; thread only.
 */
static VOID hcdLeftListLocked(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    volatile ULONG *dcbaa;
    XHCI_RESET_REC at;
    ULONG tier[XHCI_MAX_SLOTS + 1];
    ULONG check;
    ULONG end;
    ULONG slot;
    ULONG maxEn;
    ULONG lo;
    ULONG hi;
    ULONG i;

    ext = &hc->Hc;
    hc->Left.Head = 0;
    hc->Left.Count = 0;
    hc->Left.Overflow = 0;
    /* Child before parent (XhciLeftDebtAddRecords), by each record's own
     * tier: the hub objects above may be detached already. */
    tier[0] = XHCI_LEFT_TIER_NONE;
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        tier[i] = (hc->SlotDevice[i] != NULL &&
                   hc->SlotDevice[i]->OwedQuarantine)
                      ? hc->SlotDevice[i]->Tier
                      : XHCI_LEFT_TIER_NONE;
    }
    if (XhciLeftDebtAddRecords(&hc->Left, tier) != 0) {
        XhciLogNoteLocked(ext, "cmd.settle.overflow",
                          XHCI_LEFT_ENTRY_RECORD << 8);
    }
    if (hc->Left.Device && XhciTolLeftNamedReset(hc->Left.Type)) {
        /* A left Stop Endpoint owes the reset whatever its end, beside
         * what its caller requested (deferred under the debt): the first
         * deferred reason is kept, so this only makes sure of it. */
        HcdSvcWhyPlaceLocked(ext, hc->Left.Slot, &at);
        (VOID)XhciLeftDebtDefer(&hc->Left, XHCI_WHY_CMD_KEPT, hc->Left.Type,
                                &at);
    }
    if (!hc->Left.Device && !hc->Left.SlotlessDone) {
        check = XHCI_LEFT_SLOT_OK;
        if (hc->Left.Type == XHCI_TRB_TYPE_ENABLE_SLOT &&
            hc->Left.End == XHCI_LEFT_HOW_DONE &&
            hc->Left.Code == XHCI_CC_SUCCESS) {
            slot = hc->Left.SlotId;
            maxEn = XhciReadOp(ext, XHCI_OP_CONFIG);
            maxEn = (maxEn == 0xFFFFFFFFUL)
                        ? 0UL
                        : (maxEn & XHCI_CONFIG_MAXSLOTSEN_MASK);
            if (maxEn > XHCI_MAX_SLOTS) {
                maxEn = XHCI_MAX_SLOTS;
            }
            lo = 0;
            hi = 0;
            if (slot != 0 && slot <= maxEn) {
                dcbaa = XhciCommonAt(ext, ext->Layout.DcbaaOffset +
                                              slot * 8UL);
                lo = dcbaa[0];
                hi = dcbaa[1];
            }
            check = XhciTolLeftSlotCheck(1, hc->Left.Code, slot, maxEn,
                                         hcdLeftSlotOwnedLocked(hc, slot),
                                         lo, hi,
                                         hcdLeftListedLocked(hc, slot));
            if (check != XHCI_LEFT_SLOT_OK) {
                XhciLogNoteLocked(ext, "cmd.left.slot",
                                  ((slot & 0xFFUL) << 8) | check);
            }
        }
        end = XhciTolLeftSlotlessEnd(hc->Left.Type,
                                     hc->Left.End == XHCI_LEFT_HOW_DONE,
                                     hc->Left.Code, check);
        if (end == XHCI_LEFT_END_DISABLE) {
            hcdLeftListAddLocked(hc, XHCI_LEFT_ENTRY_SLOT, hc->Left.SlotId);
        } else if (end == XHCI_LEFT_END_RESET) {
            hc->Left.Reset = XHCI_WHY_CMD_KEPT;
            hc->Left.ResetSlot = 0;
            hc->Left.ResetExtra = hc->Left.Type;
        }
        hc->Left.SlotlessDone = 1;
    }
    hc->Left.Listed = 1;
}

#define HCD_SETTLE_DONE     0UL
#define HCD_SETTLE_LEFT     1UL     /* a route's bit interrupted it       */
#define HCD_SETTLE_FAILED   2UL

/* A left Enable Slot's returned slot, its Disable Slot through the
 * settlement's entry. Thread only. */
static ULONG hcdLeftSettleSlot(PXHCI_CORE hc, ULONG slot, PULONG why,
                               PULONG extra)
{
    XHCI_TRB trb;
    ULONG control;
    ULONG code;

    code = 0;
    if (XhciTrbDisableSlot(&trb, slot) == XHCI_RING_OK) {
        code = hcdCmdSettle(hc, &trb, &control);
    }
    if (code == XHCI_CC_SUCCESS) {
        hc->CmdSettleCommands++;
        hcdSlotDisabled(hc, slot);
        return HCD_SETTLE_DONE;
    }
    if (code == HCD_CMD_LEFT) {
        return HCD_SETTLE_LEFT;
    }
    *why = XHCI_WHY_DISABLE_SLOT;
    *extra = 0;
    return HCD_SETTLE_FAILED;
}

/*
 * Whether the left command was the Disable Slot of `slot` and its own
 * completion, matched by TRB and generation (XhciSlotCommandEvent), came
 * back Success. The ordinary teardown's Disable Slot is submitted before
 * its wait sees a route's bit (the root hub's removal raises
 * HCD_LEAVE_DETACH before the thread's detach runs), so the controller
 * may have disabled the slot while the record was marked owed. Read in
 * SETTLING, after the engine ended the command: nothing changes these
 * fields until the debt clears. Thread only; takes the controller lock.
 */
static ULONG hcdLeftOwnDisableDone(PXHCI_CORE hc, ULONG slot)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG done;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    done = (hc->Left.Device &&
            hc->Left.Type == XHCI_TRB_TYPE_DISABLE_SLOT &&
            hc->Left.Slot == slot &&
            hc->Left.End == XHCI_LEFT_HOW_DONE &&
            hc->Left.Code == XHCI_CC_SUCCESS)
               ? 1UL
               : 0UL;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return done;
}

/* Strict mode's slot map told of a Disable Slot whose wait was left: its
 * completion never reached HcdStrictAfter, so the map still names the slot
 * enabled. Thread only; lock not held (xhci_strictchk.c). */
static VOID hcdLeftStrictDisabled(PXHCI_CORE hc, ULONG slot)
{
    HCD_STRICT_SNAP snap;

    if (!hc->StrictOn) {
        return;
    }
    snap.Type = XHCI_TRB_TYPE_DISABLE_SLOT;
    snap.Key = XHCI_TRB_TYPE_DISABLE_SLOT;
    snap.SlotId = slot;
    snap.Dci = 0;
    snap.SlotState = 0;
    snap.EpState = 0;
    snap.Verdict = 0;
    HcdStrictAfter(&hc->Strict, &snap, XHCI_CC_SUCCESS, 0);
}

/*
 * An owed record ("A root hub removed while a command is left"; section
 * 4.15.5a's order): every endpoint the ordinary teardown stops - an open pipe
 * with work on it, and the retained and retired endpoints, by the one rule
 * (hcdTeardownStops) - that reads Running stopped, then its Disable Slot,
 * through the settlement's entry; on success its DCBAA entry cleared and the
 * record freed, its URBs completed with it (hcdDeviceFree). A command that
 * fails leaves it quarantined as an ordinary failed Disable Slot leaves one,
 * for the reset the debt's clearing requests. Thread only.
 */
static ULONG hcdLeftSettleRecord(PXHCI_CORE hc, ULONG slot, PULONG why,
                                 PULONG extra)
{
    PHCD_USB_DEVICE dev;
    XHCI_TRB trb;
    ULONG control;
    ULONG code;
    ULONG named;
    ULONG dci;

    dev = (slot <= XHCI_MAX_SLOTS) ? hc->SlotDevice[slot] : NULL;
    if (dev == NULL || !dev->OwedQuarantine) {
        return HCD_SETTLE_DONE;
    }
    if (hcdLeftOwnDisableDone(hc, slot)) {
        /* The left command was this record's own Disable Slot and the
         * controller confirmed it: nothing is stopped and no second
         * Disable Slot goes out, which a controller answers Slot Not
         * Enabled (xHCI 1.2 section 4.6.4), failing the settlement into a
         * reset (Windows XP Setup's root hub install, qemu flavour). The
         * record is given back as a confirmed Disable Slot gives it back. */
        XHCI_DBG_VALUE("hcd: settlement, left Disable Slot confirmed, slot",
                       slot);
        XhciLogNote(&hc->Hc, "cmd.settle.own", slot);
        dev->OwedQuarantine = 0;
        hcdLeftStrictDisabled(hc, slot);
        hcdSlotDisabled(hc, slot);
        hcdRecordGiveBack(hc, dev);
        return HCD_SETTLE_DONE;
    }
    named = hcdDeviceRetainedDcis(hc, dev);
    for (dci = 1; dci < 32; dci++) {
        if (!hcdTeardownStops(hc, dev, named, dci)) {
            continue;
        }
        code = 0;
        if (XhciTrbStopEndpoint(&trb, slot, dci, 0) == XHCI_RING_OK) {
            code = hcdCmdSettle(hc, &trb, &control);
        }
        if (code == HCD_CMD_LEFT) {
            return HCD_SETTLE_LEFT;
        }
        if (code != XHCI_CC_SUCCESS && code != XHCI_CC_CONTEXT_STATE_ERROR) {
            hc->TeardownStopFailures++;
            dev->OwedQuarantine = 0;
            *why = XHCI_WHY_TEARDOWN_STOP;
            *extra = dci;
            return HCD_SETTLE_FAILED;
        }
        hc->TeardownStops++;
        hc->CmdSettleCommands++;
    }
    code = 0;
    if (XhciTrbDisableSlot(&trb, slot) == XHCI_RING_OK) {
        code = hcdCmdSettle(hc, &trb, &control);
    }
    if (code == HCD_CMD_LEFT) {
        return HCD_SETTLE_LEFT;
    }
    dev->OwedQuarantine = 0;
    if (code != XHCI_CC_SUCCESS) {
        hc->EnumDisableFailures++;
        if (dev->Ep0Abandoned) {
            hc->ScratchTainted = 1;
        }
        *why = XHCI_WHY_DISABLE_SLOT;
        *extra = 0;
        return HCD_SETTLE_FAILED;
    }
    hc->CmdSettleCommands++;
    hcdSlotDisabled(hc, slot);
    hcdRecordGiveBack(hc, dev);
    return HCD_SETTLE_DONE;
}

/* The settlement failed (XhciLeftDebtFail): every record still owed is an
 * ordinary quarantined one from here, kept in SlotDevice[] with everything
 * it retains until the HCRST's invalidation; nothing is freed and no
 * command retried. Controller lock held. */
static VOID hcdLeftFailLocked(PXHCI_CORE hc, ULONG why, ULONG slot,
                              ULONG extra)
{
    ULONG i;

    XhciLeftDebtFail(&hc->Left, why, slot, extra);
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        if (hc->SlotDevice[i] != NULL) {
            hc->SlotDevice[i]->OwedQuarantine = 0;
        }
    }
}

/*
 * The controller thread's settlement pass, powered and under the power gate,
 * at each pass with no route's bit raised. OWED moves to SETTLING once the
 * engine has ended the left command - its completion or loss recorded by the
 * hooks (hcd_dev.c), or the command generation moved by an invalidation - and
 * the list is written in the same hold (hcdLeftListLocked). Then each entry
 * goes through hcdCmdSettle, one at a time, the list emptied as each
 * completes; the debt is cleared only when it is empty, and the reset a failed
 * entry or a slotless end owes is requested after the clearing (so after the
 * suppression of the thread's own reset sites has ended), with the Enable Slot
 * hold set in the same hold. The pass's action is XhciLeftDebtStep's. An entry
 * a route's bit interrupts leaves the debt SETTLING, its list and every
 * ownership kept, while any route's bit stays raised (the stop's teardown or
 * an HCRST may settle it first); once every bit is clear the interrupted
 * settlement fails, as a list that overflowed does and as a tainted scratch
 * makes it (TAINTED, no command issued): in one hold every record still owed
 * becomes an ordinary quarantined one (hcdLeftFailLocked), the debt is cleared
 * and Enable Slot held, and the reset owed is requested after the lock is let
 * go. A failed controller's recovery settles everything. The thread's own
 * reset requests the debt deferred (XhciLeftDebtDefer) are requested at the
 * clearing, the first one first; a deferred request kept past a successful
 * Restore State's clearing is requested at the next pass with no route's bit
 * raised. Thread only.
 */
/*
 * The debt's clearing, entered with the controller lock held and leaving
 * with it released: the debt cleared with Enable Slot held when a reset
 * is owed (XhciLeftDebtSettleClear) - in the same hold as a failure's
 * conversion when one precedes it, so no failed settlement's reset is
 * left in a standing debt that a successful Restore State could clear -
 * and the deferred reset taken; then, the lock let go, the deferred
 * reset requested first, since it came first, and the settlement's
 * after it. Thread only.
 */
static VOID hcdLeftClearRelease(PXHCI_CORE hc, XHCI_LOCK_WORD oldIrql)
{
    PXHCI_EXTENSION ext;
    XHCI_RESET_REC owedAt;
    ULONG why;
    ULONG slot;
    ULONG extra;
    ULONG owed;
    ULONG owedExtra;

    ext = &hc->Hc;
    if (XhciLeftDebtSettleClear(&hc->Left, &why, &slot, &extra)) {
        hc->CmdLeftSettled++;
        XhciLogNoteLocked(ext, "cmd.left.settled",
                          (why << 24) | ((slot & 0xFFUL) << 16) |
                              (extra & 0xFFFFUL));
    }
    owed = XhciLeftDebtTakeDeferred(&hc->Left, &owedExtra, &owedAt);
    if (owed != 0) {
        XhciLogNoteLocked(ext, "cmd.left.owed.reset",
                          (owed << 24) | ((owedAt.Slot & 0xFFUL) << 16) |
                              ((hc->Left.DeferredCount & 0xFFUL) << 8) |
                              (owedExtra & 0xFFUL));
        hc->Left.DeferredCount = 0;
    }
    XhciControllerLockRelease(ext, oldIrql);
    if (owed == XHCI_WHY_CMD_NO_VERDICT || owed == XHCI_WHY_CMD_KEPT) {
        HcdSvcRequestSettledCommandReset(ext, owed, owedExtra, &owedAt);
    } else if (owed != 0) {
        HcdSvcRequestResetPlaced(ext, owed, owedExtra, &owedAt);
    }
    if (why != 0) {
        HcdSvcRequestResetWhy(ext, why, slot, 0, extra);
    }
}

static VOID hcdLeftService(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    XHCI_LEFT_ENTRY e;
    ULONG action;
    ULONG result;
    ULONG why;
    ULONG extra;

    ext = &hc->Hc;
    for (;;) {
        XhciControllerLockAcquire(ext, &oldIrql);
        action = XhciLeftDebtStep(&hc->Left, hc->CmdWaitLeave,
                                  ext->CommandGeneration != hc->Left.Gen
                                      ? 1UL
                                      : 0UL,
                                  ext->ControllerFailed ? 1UL : 0UL,
                                  hc->ScratchTainted ? 1UL : 0UL);
        if (action == XHCI_LEFT_PASS_TAINTED) {
            /* The scratch may still be the controller's: nothing goes out
             * until the HCRST, so the settlement fails here with no command
             * issued, and the debt is cleared in this same hold (below),
             * the reset owed - the taint's own request among it -
             * requested after it. */
            XhciLogNoteLocked(ext, "cmd.settle.tainted",
                              hc->Left.List[hc->Left.Head].Slot);
            hcdLeftFailLocked(hc, 0, 0, 0);
            action = XHCI_LEFT_PASS_CLEAR;
        } else if (action == XHCI_LEFT_PASS_FAIL) {
            /* An interrupted settlement command once every route's bit is
             * clear, or a list that overflowed: in one hold every record still
             * owed becomes an ordinary quarantined one, the debt is cleared
             * and Enable Slot held (below); the reset - CMD_KEPT with the
             * interrupted command's slot and TRB type - is requested after it.
             * The interrupted command is not issued again; nothing is
             * freed. */
            XhciLogNoteLocked(ext, "cmd.settle.failed",
                              (hc->Left.InterruptedType << 24) |
                                  ((hc->Left.InterruptedSlot & 0xFFUL)
                                   << 16) |
                                  ((hc->Left.Interrupted & 0xFFUL) << 8) |
                                  (hc->Left.Overflow & 0xFFUL));
            hcdLeftFailLocked(hc, 0, 0, 0);
            action = XHCI_LEFT_PASS_CLEAR;
        }
        if (action == XHCI_LEFT_PASS_TAKE) {
            if (hc->Left.Owed == XHCI_LEFT_OWED) {
                XhciLeftDebtTake(&hc->Left);
                XhciLogNoteLocked(ext, "cmd.left.settling",
                                  (hc->Left.Type << 24) |
                                      ((hc->Left.Slot & 0xFFUL) << 16) |
                                      (hc->Left.End << 8) |
                                      (hc->Left.Code & 0xFFUL));
            }
            hcdLeftListLocked(hc);
            XhciControllerLockRelease(ext, oldIrql);
            continue;
        }
        if (action == XHCI_LEFT_PASS_CLEAR) {
            hcdLeftClearRelease(hc, oldIrql);
            return;
        }
        if (action != XHCI_LEFT_PASS_NEXT) {
            XhciControllerLockRelease(ext, oldIrql);
            return;
        }
        e = hc->Left.List[hc->Left.Head];
        XhciControllerLockRelease(ext, oldIrql);

        why = 0;
        extra = 0;
        if (e.Kind == XHCI_LEFT_ENTRY_RECORD) {
            result = hcdLeftSettleRecord(hc, e.Slot, &why, &extra);
        } else {
            result = hcdLeftSettleSlot(hc, e.Slot, &why, &extra);
        }

        XhciControllerLockAcquire(ext, &oldIrql);
        if (result == HCD_SETTLE_FAILED) {
            /* An entry's command failed: the settlement fails, and in this
             * one hold every record still owed becomes an ordinary
             * quarantined one, the debt is cleared and Enable Slot held;
             * the reset is requested after it, whatever route's bit is
             * raised meanwhile - a debt left standing with its reset could
             * be cleared by a successful Restore State, and the records
             * just converted would lose the recovery that releases them. */
            hcdLeftFailLocked(hc, why, e.Slot, extra);
            hcdLeftClearRelease(hc, oldIrql);
            return;
        }
        if (result == HCD_SETTLE_DONE) {
            hc->Left.Head++;
        } else if (result == HCD_SETTLE_LEFT) {
            /* The wait recorded the interruption and kept the debt
             * (XhciLeftDebtLeave); the list and every ownership stay until
             * every route's bit is clear, when the pass fails the settlement -
             * unless the stop's teardown or an HCRST settles it first. */
            if (!hc->Left.Interrupted) {
                hc->Left.InterruptedSlot = e.Slot;
            }
            hc->Left.Interrupted = 1;
            XhciLogNoteLocked(ext, "cmd.settle.left", e.Slot);
        }
        XhciControllerLockRelease(ext, oldIrql);
    }
}

/*
 * Once the debt is clear, every device on its port that a left command named
 * (CmdLeft), a cleanly aborted one (AbortVerdict) or one admission refused
 * under the debt (AdmitRefused) and that is not failed alone yet is failed
 * now, as hcdCfgFault fails it (HcdCfgFaultMarked): the first case of "Who
 * settles a left command" - the engine ended the left command and nothing
 * waited for it, so whatever the completion said the device is removed, never
 * continued - and the reconciliation after a Restore State that kept the slot
 * ("Across a suspend and a resume"), before any of its pipes resumes (a frozen
 * device's pipes ring no doorbell). A published device is cycled through the
 * unplug path, one with no PDO left to its enumeration step, a hub keeps the
 * reset. Thread only, powered.
 */
static VOID hcdMarkedService(PXHCI_CORE hc)
{
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;
    ULONG clear;
    ULONG i;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    clear = (hc->Left.Owed == XHCI_LEFT_CLEAR) ? 1UL : 0UL;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (!clear) {
        return;
    }
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        if (hcdHalted(hc)) {
            return;
        }
        dev = hc->SlotDevice[i];
        if (dev == NULL ||
            !XhciTolMarkedFails(clear, dev->Gone, dev->FailedAlone,
                                dev->CmdLeft, dev->AbortVerdict,
                                dev->AdmitRefused)) {
            continue;
        }
        (VOID)HcdCfgFaultMarked(hc, dev);
    }
}

/*
 * A successful Restore State rebuilt the command ring, so the left command can
 * execute no more, but disabled no slot. The debt of one that names a device
 * is cleared (its record's mark carries the rest) only when nothing else
 * stands in it: no settlement command interrupted, no record quarantined as
 * owed (counted here), no reset already owed and no overflowed list; otherwise
 * it is kept as SETTLING for the pass, as the debt of one that names none is,
 * the suspend's abandonment recorded as its end where the engine had not ended
 * it before, and its list written again at the thread's first pass after the
 * resume, so an unsettled slotless entry's slot is checked again against
 * MaxSlotsEn read after the restore (XhciLeftDebtRestored). A reinitialization
 * is an HCRST, which clears every debt instead (XhciSlotInit). The power gate
 * held. Context: work.
 */
VOID HcdEnumLeftRestored(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG before;
    ULONG owed;
    ULONG i;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    owed = 0;
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        if (hc->SlotDevice[i] != NULL && hc->SlotDevice[i]->OwedQuarantine) {
            owed++;
        }
    }
    before = XhciLeftDebtRestored(&hc->Left, owed);
    if (before != XHCI_LEFT_CLEAR) {
        if (hc->Left.Owed == XHCI_LEFT_CLEAR) {
            hc->CmdLeftSettled++;
        }
        XhciLogNoteLocked(&hc->Hc, "cmd.left.restored",
                          (before << 8) | hc->Left.Owed);
    }
    owed = hc->EnumDefers.Count;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    /* A debt this clearing ended may leave deferred enumerations owed; the
     * thread serves them at its next powered pass (hcdDeferService). The power
     * path only marks. */
    if (owed != 0) {
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
}

/* Context: serialized enumeration work with the host's power gate held
 * in normal work and no contract lock held on entry. */
VOID HcdEnumService(PXHCI_CORE hc, ULONG powered)
{
    PXHCI_EXTENSION ext;
    ULONG changed[HCD_PORT_WORDS];
    ULONG started[HCD_PORT_WORDS];
    ULONG removed[HCD_PORT_WORDS];
    ULONG cycle[HCD_PORT_WORDS];
    ULONG charge[HCD_PORT_WORDS];
    XHCI_LOCK_WORD oldIrql;
    ULONG serial;
    ULONG invalidated;
    ULONG unproven;
    ULONG keepReady;
    ULONG portReady;
    ULONG detach;
    ULONG asked;
    ULONG outstanding;
    ULONG anyRemoved;
    ULONG now;
    ULONG word;
    ULONG bit;
    ULONG port;
    ULONG i;
    PHCD_PORT p;

    ext = &hc->Hc;
    XhciControllerLockAcquire(ext, &oldIrql);
    detach = hc->EnumDetachRequested;
    if (hc->RootHubStarted) {
        /* A root hub can stay started across a controller restart. */
        hc->EnumTeardownPending = 1;
    }
    /* The settle generation this pass may settle, read before the ports'
     * change bits below, so a pass that reads it has the bits a root hub's
     * start set with it. */
    asked = hc->SettleAsked;
    outstanding = !XhciEnumSettleReached(hc->SettleDone, asked);
    invalidated = 0;
    unproven = 0;
    keepReady = 0;
    portReady = 0;
    if (powered) {
        invalidated = hc->SlotsInvalidated;
        unproven = hc->SlotsUnproven;
        hc->SlotsInvalidated = 0;
        /* A resume's invalidation, its re-initialization done (hcd_power.c);
         * taken once, whatever the pass decides. */
        keepReady = hc->ResumeKeepReady;
        hc->ResumeKeepReady = 0;
        portReady = hc->ResumePortReady;
        hc->ResumePortReady = 0;
    }
    if (invalidated || (detach && portReady)) {
        hcdResumeCancelPortsLocked(hc);
    }
    XhciControllerLockRelease(ext, oldIrql);

    /* An invalidation first: what HCRST took needs no Disable Slot, which a
     * detach after it would otherwise send and, refused, turn into another
     * reset. */
    if (invalidated) {
        if (hc->Usb2FlapGuard) {
            for (port = 0; port < XHCI_MAX_ROOT_PORTS; port++) {
                hcdU2FlapClear(hc, port);
            }
        }
        /* Raised by a recovery or a resume before its halt, which then never
         * completed an HCRST (the halt timed out, or an earlier step refused):
         * the controller may still be following its rings and still be
         * mastering into the clients' buffers, so the drain needs the
         * containment's proof first and, without it, keeps every transfer and
         * mapping on a pinned buffer. A DMA safety rule, not a tolerance
         * behaviour: it applies at every RdcUsbTolerance value, 0 included. */
        if (unproven && !HcdCtlProveDmaStopped(ext)) {
            /* And the containment's terminal with it, its latch shared
             * under a reason of its own (the controller still reads, so
             * not "unreadable"): no recovery (hcdRecover) or resume
             * (hcd_power.c) may reinitialize into the pinned allocation,
             * which keeps its lifetime until a stop and a start allocate
             * a fresh one; new requests are held, as contained. */
            XhciControllerLockAcquire(ext, &oldIrql);
            if (!ext->ControllerFailed &&
                (ext->Flags & XHCI_EXT_FLAG_INITIALIZED) != 0) {
                XhciMaskInterrupts(ext);
            }
            ext->ControllerFailed = 1;
            ext->Tol.Unreadable = XHCI_TOL_CONTAINED_DMA_UNPROVEN;
            ext->Tol.Stats.Contained = XHCI_TOL_CONTAIN_PINNED;
            XhciLogNoteLocked(ext, "slots.unproven.pinned", 1);
            XhciControllerLockRelease(ext, oldIrql);
            HcdSvcDmaNotStopped(ext);
            HcdEnumContain(hc, 0);
        } else if (keepReady) {
            hcdResumeInvalidate(hc);
        } else {
            hcdInvalidate(hc);
        }
        /* An unproven invalidation proved and drained here is what a try may
         * admit; SlotsUnproven itself stays for the next HCRST to clear. */
        if (unproven && ext->Tol.Unreadable == 0) {
            HcdRetryReleaseProved(&hc->Hc);
        }
    }
    if (portReady && !invalidated && !detach) {
        hcdResumePorts(hc);
    }
    if (detach) {
        hcdDetach(hc, powered);
    }
    if (invalidated || keepReady || portReady) {
        /* The pass taken - devices kept, dropped or contained - so
         * the D0 waits no longer (hcd_power.c, hcdResumeKeepWait); never
         * before, whatever disarmed the keep. */
        (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->ResumeKeepPending,
                                0);
        /* And a resume that re-initialized ends here; every quiet mark is void
         * (any invalidation's end, so a recovery's too). */
        XhciControllerLockAcquire(ext, &oldIrql);
        if (hc->ResumePhase == XHCI_RETRY_RESUME_PENDING) {
            hc->ResumePhase = XHCI_RETRY_RESUME_RUNNING;
        }
        hc->MarkGen++;
        XhciControllerLockRelease(ext, oldIrql);
    }
    if (!powered) {
        /* A diagnostic read is not held across D3. */
        HcdDoorService(hc->Host, 0);
        return;
    }
    /* A left command's debt settled before any other work, which its debt
     * would refuse; then every device a left or aborted command named and no
     * caller has failed yet. A tainted scratch does not keep the settlement
     * out: it fails there with no command issued, so the debt clears and the
     * reset owed is requested (XhciLeftDebtStep); only a failed controller's
     * recovery settles it instead. */
    if (!hc->Hc.ControllerFailed) {
        hcdLeftService(hc);
    }
    if (!hcdHalted(hc)) {
        hcdMarkedService(hc);
    }
    /* The enumerations an Enable Slot refusal deferred, looked at again
     * whenever admission is open - after this pass's settlement, or after a
     * successful Restore State's clearing - before the ports' change bits are
     * taken below. */
    hcdDeferService(hc);
    /* Selective suspend's admission back to normal: the controller is served
     * powered again. */
    XhciSuspControllerUp(hc);
    if (!outstanding) {
        hcdSettleUndefer(hc);
    }
    if (hc->SlotSweep && !hcdHalted(hc)) {
        hcdSweepAbandoned(hc);
    }
    for (i = 1; i <= XHCI_MAX_SLOTS && !hcdHalted(hc); i++) {
        /* Not a frozen device: no recovery command for it, its teardown owns
         * its EP0. */
        if (hc->SlotDevice[i] != NULL && hc->SlotDevice[i]->Ep0Halted &&
            !HCD_DEV_FROZEN(hc->SlotDevice[i])) {
            hcdResetEp0(hc, hc->SlotDevice[i]);
        }
    }
    if (!hcdHalted(hc)) {
#if defined(XHCI_FLAVOUR_QEMU)
        /* The endpoint faults, before the soft retry's service, which then
         * decides an injected error in the same pass. */
        XhciTestService(hc);
#endif
        /* The halted transfers' decisions first: one that yields to a cancel,
         * an abort or a reset applies today's outcome before that operation
         * runs. */
        HcdCfgRetryService(hc);
        HcdCfgCancelService(hc);
        /* The URBs that need commands (hcd_cfg.c). */
        XhciCfgService(hc);
        /* Then the door's descriptor reads. */
        HcdDoorService(hc->Host, 1);
    }
    if (hcdHalted(hc)) {
        HcdDoorService(hc->Host, 0);
    }
    if (!hcdHalted(hc)) {
        /* The send-backs to USB 2.0, after the URBs that may have asked for
         * them, then the send-back's time-out of those that never reached USB
         * 2.0. */
        hcdHoldService(hc);
        if (!hcdHalted(hc) && hc->RootHubStarted) {
            hcdHoldTimeService(hc);
        }
    }
    if (!hcdHalted(hc) && hc->RootHubStarted && hc->ScratchVa != NULL) {
        /* The slot-fatal teardowns and the device cycle's cycles, before the
         * CYCLE_PORT requests are taken below, so a published device's cycle
         * runs in this pass. */
        hcdSlotFatalService(hc);
        hcdCycleService(hc);
        /* A composite FDO's start re-presents its functions. */
        hcdRepresentService(hc);
    }

    XhciControllerLockAcquire(ext, &oldIrql);
    for (i = 0; i < HCD_PORT_WORDS; i++) {
        changed[i] = hc->PortChange[i];
        started[i] = hc->PortPdoStarted[i];
        removed[i] = hc->PortPdoRemoved[i];
        cycle[i] = hc->PortCycle[i];
        charge[i] = hc->PortCycleCharge[i];
        hc->PortChange[i] = 0;
        hc->PortPdoStarted[i] = 0;
        hc->PortPdoRemoved[i] = 0;
        hc->PortCycle[i] = 0;
        hc->PortCycleCharge[i] = 0;
        if (invalidated) {
            changed[i] = 0xFFFFFFFFUL;
        }
    }
    XhciControllerLockRelease(ext, oldIrql);

    anyRemoved = 0;
    for (port = 1; port <= HCD_PORT_COUNT; port++) {
        word = (port - 1) / 32UL;
        bit = 1UL << ((port - 1) % 32UL);
        p = &hc->Ports[port - 1];
        if ((removed[word] & bit) != 0) {
            anyRemoved = 1;
            if (p->Enum.State == XHCI_ENUM_GONE) {
                /* The bit says when to look; the serial says whether the
                 * PDO this port waits for is the one that went. */
                (VOID)hcdSettleGone(hc, p);
                hcdMarkChanged(p, changed);
            }
        }
        if ((started[word] & bit) != 0) {
            hcdFeed(hc, p, XHCI_ENUM_EV_PDO_STARTED);
        }
        if ((cycle[word] & bit) != 0) {
            XhciControllerLockAcquire(ext, &oldIrql);
            serial = hc->PortCycleSerial[port - 1];
            XhciControllerLockRelease(ext, oldIrql);
            if (hcdCycleOwns(p, serial) && !hcdHalted(hc)) {
                /* An unplug as the machine sees one: the PDO goes and the slot
                 * with it, the port waits in Gone for the PDO's deletion
                 * (hcdSettleGone), and an Empty port that reads connected is
                 * then a new device (hcdPortChanged). A function driver's
                 * cycle after its own failed reset is charged as a failed
                 * RESET_PORT's. */
                if ((charge[word] & bit) != 0 &&
                    !HcdTolLocCharge(hc, p, XHCI_TOL_CHARGE_REENUM)) {
                    hc->Hc.Tol.Stats.CyclesRefused++;
                }
                XHCI_DBG_VALUE("hcd: cycling port, location", port);
                hcdFeed(hc, p, XHCI_ENUM_EV_DISCONNECT);
                hcdMarkChanged(p, changed);
            }
        }
    }
    if (anyRemoved) {
        hcdSettleWaiting(hc, changed);
    }

    if (!hc->RootHubStarted || hc->ScratchVa == NULL || hcdHalted(hc)) {
        /* Nothing is enumerated without a started root hub to report to;
         * its start marks every port again. A halted controller's recovery
         * does the same through the invalidation. */
        return;
    }
    if (hc->GoneTicketPoll) {
        hcdPollGoneTickets(hc, changed);
    }
    now = hc->Usb2FlapGuard ? HcdTolNow(hc->Host) : 0;
    for (port = 1; port <= ext->PortMap.PortCount &&
                   port <= XHCI_MAX_ROOT_PORTS; port++) {
        word = (port - 1) / 32UL;
        bit = 1UL << ((port - 1) % 32UL);
        /* CSC may already have been acknowledged while the port was held. */
        if (!XhciPortIsManaged(&ext->PortMap, port) ||
            ((changed[word] & bit) == 0 &&
             !(hc->Usb2FlapGuard &&
               hcdU2FlapBackoffDue(&hc->Usb2Flap[port - 1], now)))) {
            continue;
        }
        if (outstanding && hc->Ports[port - 1].SettleDeferred) {
            /* Owed again, for when no first answer waits. */
            hcdPortInspectAgain(hc, &hc->Ports[port - 1]);
            continue;
        }
        hcdPortChanged(hc, &hc->Ports[port - 1]);
        if (hcdHalted(hc)) {
            return;
        }
    }
    hcdTolService(hc);
    hcdHubService(hc, outstanding);
    if (outstanding && !hcdHalted(hc)) {
        hcdSettleCheck(hc, asked);
    }
    if (!hcdHalted(hc)) {
        /* Selective suspend's pass, after every port's evidence of this pass
         * was handed over. */
        XhciSuspService(hc);
    }
    hcdPollPortsPublish(hc);
}

/*
 * The root hub's removal (hcd_rh.c): no PDO is created from here on, and the
 * thread drops every device and resets every machine before this returns, so
 * the caller can release the PDOs with nothing listing more. After a
 * worker join, HcdEnumDrop publishes the acknowledgement. Context: the
 * root hub's Plug and Play path, where the host may wait; no lock held.
 */
static RDCU_STATUS hcdEnumDetach(PXHCI_CORE hc, ULONG limitMs,
                                  ULONG bounded)
{
    XHCI_LOCK_WORD oldIrql;
    XHCI_DEADLINE slices;
    XHCI_DEADLINE cancelled;
    ULONG sliceMs;
    ULONG wait;
    ULONG done;

    sliceMs = HCD_WAIT_SLICE_MS;
    if (bounded) {
        if (limitMs == 0 || limitMs > XHCI_TIMER_LIMIT_MS) {
            return RDCU_E_PARAM;
        }
        if (sliceMs > limitMs) {
            sliceMs = limitMs;
        }
        XhciWaitArm(&slices, limitMs, sliceMs);
        XhciWaitArm(&cancelled, limitMs, 1UL);
    }

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->RootHubStarted = 0;
    done = !hc->EnumTeardownPending;
    if (!done && !hc->EnumDetachRequested) {
        hc->EnumDetachRequested = 1;
        RdcuSvcEventReset((RDCU_HOST *)hc->Host, &hc->EnumDetachDone);
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (done) {
        HcdEnumLeaveClear(hc, HCD_LEAVE_DETACH);
        return RDCU_OK;
    }
    /* A command wait of the thread's ends at its next slice, so the detach
     * below is not held by it; the drop then meets HCD_CMD_LEFT and
     * quarantines each record as owed. */
    HcdEnumLeaveRaise(hc, HCD_LEAVE_DETACH);
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    /* Cancellation can hide the notification's signal. */
    for (;;) {
        wait = RdcuSvcEventWait((RDCU_HOST *)hc->Host, &hc->EnumDetachDone,
                                sliceMs);
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        done = !hc->EnumTeardownPending;
        if (!done && wait == RDCU_WAIT_SIGNALLED) {
            RdcuSvcEventReset((RDCU_HOST *)hc->Host, &hc->EnumDetachDone);
        }
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (done) {
            break;
        }
        if (bounded && (XhciDeadlineDue(&slices) ||
            (wait == RDCU_WAIT_CANCELLED ?
                XhciWaitPollsSpent(&cancelled, "enum.detach.cancel.poll.cap") :
                XhciWaitPollsSpent(&slices, "enum.detach.event.poll.cap")))) {
            return RDCU_E_TIMEOUT;
        }
        if (wait == RDCU_WAIT_CANCELLED) {
            HcdSuspDelay((RDCU_HOST *)hc->Host, 1);
        }
    }
    HcdEnumLeaveClear(hc, HCD_LEAVE_DETACH);
    return RDCU_OK;
}

/* Context: work, no lock held. Legacy caller owns PDOs until the fence. */
VOID HcdEnumDetach(PXHCI_CORE hc)
{
    (VOID)hcdEnumDetach(hc, 0, 0);
}

/* Context: work, no lock held. A timeout leaves the detach pending. The
 * host retains the PDOs and retries the fence before a later attach. */
RDCU_STATUS HcdEnumDetachBounded(PXHCI_CORE hc, ULONG limitMs)
{
    return hcdEnumDetach(hc, limitMs, 1);
}

static ULONG hcdSettleAskLocked(PXHCI_CORE hc);

/*
 * The root hub's start (hcd_rh.c): PDOs may be created, and every port is
 * looked at; returns the settle generation its first answer waits for, 0 for
 * none. Context: work.
 */
ULONG HcdEnumAttach(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG target;
    ULONG i;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->RootHubStarted = 1;
    hc->EnumTeardownPending = 1;
    for (i = 0; i < HCD_PORT_WORDS; i++) {
        hc->PortChange[i] = 0xFFFFFFFFUL;
    }
    /* The settle the root hub's first answer waits for, asked in the same hold
     * as the ports are marked, so the pass that reads it looks at every
     * port. */
    target = hcdSettleAskLocked(hc);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    return target;
}

/* ----------------------------------------------------------------------- */
/* The first answer's settle                                                */
/* ----------------------------------------------------------------------- */

/*
 * The waiter's half. A hub FDO's start asks for a settle generation
 * (HcdEnumAttach for the root hub, HcdEnumSettleAsk for an external hub's
 * FDO); its first BusRelations answer then looks (HcdEnumSettleStep) and
 * sleeps, outside every lock and outside the controller - which it re-enters
 * for each look - until the thread has settled that generation, the root hub
 * or the thread has gone, or its deadline has passed. It never waits on PnP:
 * the thread it waits for creates PDOs and invalidates relations but waits on
 * no IRP of PnP's. The waiter sleeps in the host's Plug and Play path; the
 * functions below say their own context.
 */

/* A new generation, 0 when the wait is off. Never 0 otherwise, so 0 can
 * mean "nothing asked". Controller lock held. */
static ULONG hcdSettleAskLocked(PXHCI_CORE hc)
{
    if (hc->SettleCapMs == 0) {
        return 0;
    }
    hc->SettleAsked++;
    if (hc->SettleAsked == 0) {
        hc->SettleAsked++;
    }
    return hc->SettleAsked;
}

/* An external hub FDO's start (hcd_hubfdo.c): a generation its first answer
 * waits for, 0 for none. Context: deferred or work. */
ULONG HcdEnumSettleAsk(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG target;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    target = hcdSettleAskLocked(hc);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (target != 0) {
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
    return target;
}

/* The answer's deadline: a relative timer, unaffected by a change of the
 * system time, polled with a zero wait as HcdHubPortDebounce polls its own;
 * the waiter cancels it before its stack frame goes. 0 when the wait is off.
 * Context: deferred or work. */
ULONG HcdEnumSettleArm(PXHCI_CORE hc, PXHCI_DEADLINE deadline)
{
    if (hc->SettleCapMs == 0) {
        return 0;
    }
    XhciWaitArm(deadline, hc->SettleCapMs, XHCI_ENUM_SETTLE_STEP_MS);
    return 1;
}

/* Whether a relative timer has expired. Context: deferred or work. */
static ULONG hcdTimerFired(PXHCI_DEADLINE t)
{
    return XhciDeadlineDue(t);
}

/*
 * One look: how long to sleep before the next, or 0 to answer now, with *why
 * saying which - the generation settled (HCD_SETTLE_DONE), nothing left that
 * could settle it: the root hub not started or detaching, the thread not
 * running (HCD_SETTLE_TORNDOWN), or the deadline passed (HCD_SETTLE_DEADLINE).
 * Context: deferred or work.
 */
ULONG HcdEnumSettleStep(PXHCI_CORE hc, ULONG target, PXHCI_DEADLINE deadline,
                        PULONG why)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG done;
    ULONG gone;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    done = target == 0 || XhciEnumSettleReached(hc->SettleDone, target);
    gone = !hc->RootHubStarted || hc->EnumDetachRequested ||
           !hc->ThreadRunning;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (done) {
        *why = HCD_SETTLE_DONE;
        return 0;
    }
    if (gone) {
        *why = HCD_SETTLE_TORNDOWN;
        return 0;
    }
    if (XhciWaitSpent(deadline, "enum.settle.poll.cap")) {
        *why = HCD_SETTLE_DEADLINE;
        return 0;
    }
    return XHCI_ENUM_SETTLE_STEP_MS;
}

/*
 * The answer is going. A generation not settled is retired now by the waiter -
 * SettleDone only moves forward - so the ports deferred for it are given back
 * and a send-back still on its way no longer holds a later answer; what is
 * still enumerating finishes after the answer and is reported by the
 * invalidation its PDO's creation makes, as without the settle. A deadline is
 * counted apart from a teardown, and the time waited, read off the system
 * clock for the trace alone, is traced. Context: deferred or work.
 */
VOID HcdEnumSettleEnd(PXHCI_CORE hc, ULONG target, ULONG startLow,
                      ULONG why)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG waited;
    ULONG retired;

    if (target == 0) {
        return;
    }
    waited = XhciEnumElapsedMs(startLow, HcdEnumSettleClock());
    retired = 0;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (!XhciEnumSettleReached(hc->SettleDone, target)) {
        hc->SettleDone = target;
        retired = 1;
    }
    if (why == HCD_SETTLE_DEADLINE) {
        hc->SettleTimeouts++;
    } else if (why == HCD_SETTLE_TORNDOWN) {
        hc->SettleAborts++;
    }
    hc->SettleWaits++;
    hc->SettleLastMs = waited;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    XHCI_DBG_VALUE("hcd: settle, first answer after ms (bits 30-31: why)",
                   (waited & 0x3FFFFFFFUL) | (why << 30));
    if (retired) {
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
}
/* At a start: every port empty, every port numbered, the topology graph empty,
 * no request pending - except a port still waiting in Gone for a PDO PnP holds
 * across the controller's stop, or for a departed hub's subtree, which keeps
 * waiting; the hub objects it waits on stay with it. RootHubStarted is kept: a
 * root hub started before a controller restart is still started. Context:
 * work, the thread not yet running. */
VOID HcdEnumInit(PXHCI_CORE hc)
{
    PHCD_PORT p;
    ULONG i;

    XhciTopoReset(&hc->Hc.Topology);
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        hc->Hubs[i].Index = i;
    }
    for (i = XHCI_MAX_ROOT_PORTS; i < HCD_PORT_COUNT; i++) {
        hc->Ports[i].PortId = i + 1;
    }
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        p = &hc->Ports[i];
        p->PortId = i + 1;
        p->Number = i + 1;
        p->Hub = NULL;
        p->Device = NULL;
        p->LinkPsiv = 0;
        p->Unreadable = 0;
        p->LinkRecovering = 0;
        XhciLinkInit(&p->Link);
        XhciLinkFlapInit(&p->Flap);
        if (hc->Usb2FlapGuard) {
            hcdU2FlapClear(hc, i);
        }
        XhciEnumNotesInit(&p->Notes);
        if (p->Enum.State == XHCI_ENUM_GONE && !hcdPortQuiet(hc, p)) {
            continue;
        }
        XhciEnumReset(&p->Enum);
        p->AwaitSerial = 0;
        p->AwaitHub = NULL;
    }
    for (i = 0; i < HCD_PORT_COUNT; i++) {
        hc->Ports[i].SettleDeferred = 0;
        /* The location tolerance's per-port state, set by the start as the
         * budgets are (XhciTolStart, HcdHubStart). */
        XhciTolOcInit(&hc->Ports[i].TolOc);
        hc->Ports[i].TolCompletions = 0;
        hc->Ports[i].TolOffPpLost = 0;
        hc->Ports[i].TolCompletionsSeen = 0;
        /* The device cycle's: no device record outlives the stop, nor its
         * mark. */
        hc->Ports[i].ConnectGen = 0;
        hc->Ports[i].CycleReason = XHCI_TOL_CYCLE_NONE;
        XhciTolCycleChargeInit(&hc->Ports[i].CycleCharge);
        /* A start owes no second look; its own enumeration looks at every
         * port. */
        hc->Ports[i].EnumDefer.Owed = 0;
        hc->Ports[i].EnumDefer.Gen = 0;
        hc->Ports[i].EnumDefer.Conn = 0;
    }
    XhciEnumDefersRenew(&hc->EnumDefers);
    hc->SettleDeferredNow = 0;
    for (i = 0; i < HCD_SETTLE_DEFER_HUB; i++) {
        hc->SettleDeferHub[i].RootPort = 0;
    }
    hc->SettleDeferHubFull = 0;
    for (i = 0; i <= XHCI_MAX_SLOTS; i++) {
        hc->SlotDevice[i] = NULL;
    }
    /* A hold lasts until the controller's next start, and this is it. */
    hcdHoldsForget(hc, 0);
    for (i = 0; i < HCD_PORT_WORDS; i++) {
        hc->PortChange[i] = 0xFFFFFFFFUL;
        hc->PortPdoStarted[i] = 0;
        hc->PortPdoRemoved[i] = 0;
        hc->PortCycle[i] = 0;
        hc->PortCycleCharge[i] = 0;
        hc->PortRepresent[i] = 0;
    }
    hc->SlotsInvalidated = 0;
    hc->SlotsUnproven = 0;
    /* No keep is owed to a fresh start. */
    hc->ResumeKeepReady = 0;
    hc->ResumePortReady = 0;
    hc->ResumeKeepPending = 0;
    hc->TerminalReleased = 0;
    hc->SavePublished = 0;
    /* The queues that held requests went with their devices. */
    hc->RetryWork = 0;
    hc->ScratchTainted = 0;
    hc->ScratchHeld = 0;
    hc->ThreadEp0Dev = NULL;
}

/* At a stop: the HCRST that follows takes every slot, so the records go
 * without commands, the quarantined and abandoned ones with the rest, and each
 * port is dropped as an invalidation drops it - a port whose PDO PnP still
 * holds waits for it in Gone. Context: work, the thread stopped. */
VOID HcdEnumDrop(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG i;

    if (hc->Usb2FlapGuard) {
        for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
            hcdU2FlapClear(hc, i);
        }
    }
    /* PDOs PnP itself stopped first - Windows 98 SE's and ME's disable of
     * the controller - stay listed for their devices to come back to
     * (hcd_pdo.c, HcdDevicePdoDormantAll); the drop then finds them
     * detached and leaves their ports Empty, not waiting in Gone. */
    if (hc->StopPreserve) {
        HcdDevicePdoDormantAll(hc->Host);
    }
    hcdDropAll(hc);
    /* Every device dropped, so a keep still owed is settled and a D0 waiting
     * for it goes on (hcd_power.c, hcdResumeKeepWait). */
    hc->ResumeKeepReady = 0;
    hc->ResumePortReady = 0;
    (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->ResumeKeepPending, 0);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hcdEnumTeardownDoneLocked(hc);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}
