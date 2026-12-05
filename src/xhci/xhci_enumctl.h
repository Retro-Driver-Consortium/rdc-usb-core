/*
 * xhci_enumctl.h - the enumeration inside the bus (xhci_enumctl.c; record
 * 0050, section 5, pairs 2 and 4): the functions the host and the rest of
 * the core call, the outcomes and limits they share with it, and, in a
 * section of its own, the calls the moved code makes to the host. A host
 * function takes the host's own controller
 * structure, an incomplete type here, which the core passes as its handle
 * (XHCI_CORE.Host). Written new for the move, but the lines the map
 * places here from the bus driver's header and enumeration.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_ENUMCTL_H
#define XHCI_ENUMCTL_H

#include "xhci.h"
#include "xhci_core.h"

/* The enumeration's DMA scratch, one common buffer: the thread's control
 * transfers use its first 4 KB, and each hub's status-change report has
 * its own slice after them (the hub class), so serving hubs takes nothing
 * from that limit. */
#define HCD_SCRATCH_CONTROL_BYTES 4096UL
#define HCD_CONFIG_DMA_BYTES      0x10000UL
#define HCD_HUB_STATUS_BYTES    XHCI_HUB_STATUS_MAX_BYTES
#define HCD_SCRATCH_BOT_TAIL \
    (HCD_SCRATCH_CONTROL_BYTES + HCD_MAX_HUBS * HCD_HUB_STATUS_BYTES)
#define HCD_SCRATCH_BYTES (HCD_SCRATCH_BOT_TAIL + 64UL)

/*
 * A command the thread left (HCD_CMD_LEFT), and the settlement of its
 * debt. HCD_CMD_LEFT is not a completion code (those are 0 to 255), so a
 * caller that tests for success reads it as a failure and one that tests
 * for 25 never meets it. The debt and its list are xhci_tol.h's
 * XHCI_LEFT_DEBT: an entry of the list is a left Enable Slot's returned
 * slot, whose Disable Slot alone is admitted, or a record the root hub's
 * removal quarantined as owed, whose Stop Endpoints and then Disable Slot
 * are.
 */
#define HCD_CMD_LEFT            XHCI_TOL_CMD_LEFT
/* An Enable Slot that admission refused before anything was submitted - a
 * left command's debt, or the Enable Slot hold - answered apart from
 * HCD_CMD_LEFT (an Enable Slot whose own wait was left) and from 0 (a
 * halted controller). Not a completion code: a caller that tests for
 * success reads it as a failure. */
#define HCD_CMD_NOT_ADMITTED    0x1FFUL
/*
 * The routes' bits of CmdWaitLeave, each raised (HcdEnumLeaveRaise: under the
 * controller lock, then CmdDoneEvent signalled) and cleared
 * (HcdEnumLeaveClear) by its own route, and raised only where the new handling
 * applies.
 */
#define HCD_LEAVE_STOP          0x01UL  /* hcdStopBody; cleared at a start  */
#define HCD_LEAVE_REMOVE        0x02UL  /* hcdRemove; never cleared         */
#define HCD_LEAVE_QSTOP         0x04UL  /* HcdMsg4QueryStop                 */
#define HCD_LEAVE_DETACH        0x08UL  /* HcdEnumDetach                    */
#define HCD_LEAVE_POWER         0x10UL  /* a device IRP to D1 to D3         */
#define HCD_LEAVE_DIRECT        0x20UL  /* hcdDirectTransition toward sleep */
#define HCD_LEAVE_SHUT          0x40UL  /* the shutdown worker              */
#if defined(XHCI_FLAVOUR_QEMU)
/* The qemu flavour's query-stop exercise with its bit 7, raised at the
 * withholding (XhciTestCmdDoorbell) and cleared at the exercise's end, so the
 * debt it formed is held while the thread serves the peers. */
#define HCD_LEAVE_QTEST         0x80UL
#endif
VOID HcdEnumService(PXHCI_CORE hc, ULONG powered);
VOID HcdEnumDetach(PXHCI_CORE hc);
/* Work, no lock held. Retain PDOs on timeout and retry before attach. */
RDCU_STATUS HcdEnumDetachBounded(PXHCI_CORE hc, ULONG limitMs);
VOID HcdEnumContain(PXHCI_CORE hc, ULONG proof);
/* The location tolerance's location budget, a root port's or a hub port's
 * (thread only): the charge for one action of kind XHCI_TOL_CHARGE_* - 1 to
 * act, 0 when the budget is spent and the location now held, and 1 uncharged
 * at RdcUsbTolerance 0 - and one look at the port. the device cycle's device
 * cycle charges its re-enumeration through HcdTolLocCharge. */
ULONG HcdTolLocCharge(PXHCI_CORE hc, PHCD_PORT p, ULONG kind);
/*
 * Mark the device to be cycled for reason (XHCI_TOL_CYCLE_REFUSED_CODE, or
 * _HALT_NO_TD on endpoint dci, which the thread confirms by reading the
 * endpoint's context), with its location's connect generation, and wake the
 * thread - and, when the thread is waiting on its own control transfer to that
 * device, end the wait. The one entry point every mark goes through, the event
 * path's and any injection's. Nothing at RdcUsbTolerance 0. Context: deferred,
 * controller lock held.
 */
VOID HcdTolCycleMark(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG reason,
                     ULONG dci);
/* The device's mark read as the cycle service reads it - each halt with no
 * TD confirmed by its endpoint's context (XhciTolHaltOwner), a stale one
 * cleared - and the reason it is to be cycled for, XHCI_TOL_CYCLE_NONE for
 * none; a reason stays marked for the cycle service. Thread only. */
ULONG HcdTolCycleResolve(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
VOID HcdTolLocObserve(PXHCI_CORE hc, PHCD_PORT p, ULONG connected,
                      ULONG powered, ULONG changed);
VOID HcdTolLocRecovery(PXHCI_CORE hc, PHCD_PORT p);
/* Whether the place is held because its device stopped answering (hold reason
 * 4, set only where the new handling applies), counted as a skipped link
 * action when it is; the hub's port path reads it before any port reset or
 * warm reset of a hub's port. Thread only. */
ULONG HcdTolHeldUnanswered(PXHCI_CORE hc, PHCD_PORT p);
ULONG HcdEnumAttach(PXHCI_CORE hc);
ULONG HcdEnumSettleAsk(PXHCI_CORE hc);
ULONG HcdEnumSettleArm(PXHCI_CORE hc, PXHCI_DEADLINE deadline);
/* Why a first answer stopped waiting (HcdEnumSettleStep). */
#define HCD_SETTLE_DONE      0UL
#define HCD_SETTLE_TORNDOWN  1UL
#define HCD_SETTLE_DEADLINE  2UL
ULONG HcdEnumSettleStep(PXHCI_CORE hc, ULONG target,
                        PXHCI_DEADLINE deadline, PULONG why);
VOID HcdEnumSettleEnd(PXHCI_CORE hc, ULONG target, ULONG startLow,
                      ULONG why);
ULONG HcdEnumSettleDeferredAt(PXHCI_CORE hc, ULONG rootPort,
                              ULONG route, ULONG number);
VOID HcdEnumInit(PXHCI_CORE hc);
/* Exclusive resume work, no controller lock held. */
VOID HcdEnumUsb2FlapResume(PXHCI_CORE hc);
VOID HcdEnumDrop(PXHCI_CORE hc);
/* Whether an input context may be built now (no left command's debt).
 * Context: deferred or work; controller lock released. */
ULONG HcdEnumLeftInputOk(PXHCI_CORE hc);
/* The debt after a resume whose Restore State succeeded (hcd_power.c). The
 * power gate held. Context: work. */
VOID HcdEnumLeftRestored(PXHCI_CORE hc);
/* An HCRST completed (XhciSlotInit): the debt, its settlement, Enable Slot's
 * hold and the waiter's abort mark cleared. Context: deferred, controller lock
 * held. */
VOID HcdEnumLeftHcrstLocked(PXHCI_CORE hc);
/* A route's bit raised (where the new handling applies) and cleared.
 * Context: work; controller lock released. */
VOID HcdEnumLeaveRaise(PXHCI_CORE hc, ULONG bit);
VOID HcdEnumLeaveClear(PXHCI_CORE hc, ULONG bit);
/* The device failed alone - FailedAlone set under the controller lock,
 * which freezes it (HCD_DEV_FROZEN), counted and noted dev.fail.alone
 * once (`kind` HCD_ALONE_*; `what` the TRB type or the late verdict).
 * Returns 1 the first time. Thread only. */
#define HCD_ALONE_ADDRESS       1UL
#define HCD_ALONE_CONTROL       2UL
#define HCD_ALONE_COMMAND       3UL
ULONG HcdEnumFailAlone(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG kind,
                       ULONG what);
ULONG HcdThreadCommand(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control);
ULONG HcdThreadCommandRaw(PXHCI_CORE hc, const XHCI_TRB *trb,
                          PULONG control);
/*
 * Ask for the device on a SuperSpeed root port to be sent back to its USB 2.0
 * companion - its link written to SS.Disabled, its slot and PDOs gone as on an
 * unplug, and the port held while the device runs on the USB 2.0 side,
 * released only by the rules of xhci_link.h. Returns FALSE, with nothing done,
 * when the device is not on a SuperSpeed root port, the port has no USB 2.0
 * companion (there is nowhere to send it), it is held already, or no hold
 * entry is free; each refusal is counted. The work is the controller thread's
 * next pass: `dev` may still be in use by the caller when this returns. TRUE
 * means "accepted for deferred execution": the device record and its
 * enumeration stay as they are until that pass, whose identity read needs
 * them; a caller that gets TRUE must not fail or tear the device down itself
 * (HcdDevicePdoCreate lists no PDO for it and its machine waits in Present).
 * Sets dev->HoldAsked; a request the service later refuses for a device still
 * there ends with the device refused in place (hcd_enum.c, hcdHoldResolve).
 * Context: deferred or work, controller lock not held.
 */
BOOLEAN HcdHoldRequestUsb2(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           ULONG reason);

/*
 * 1 when the device on a root port is the connection that followed a timed-out
 * send-back there (its record LATCHED, the same vendor and product id) and is
 * to be refused in place rather than offered to the hold again; a different
 * device drops the record. Thread only, in deferred or work context: it reads
 * and writes the thread's record and takes no lock.
 */
ULONG HcdHoldToRefuse(PXHCI_CORE hc, PHCD_USB_DEVICE dev);

ULONG HcdThreadControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                       UCHAR requestType, UCHAR request, USHORT value,
                       USHORT index, ULONG length, PULONG bytes);
ULONG HcdThreadControlEx(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         UCHAR requestType, UCHAR request, USHORT value,
                         USHORT index, ULONG length, PULONG bytes,
                         PULONG stalled);
/* Context: powered work, pipes fenced, no locks held; may wait. */
ULONG HcdBotProbeControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         UCHAR type, UCHAR request, USHORT value,
                         USHORT index, ULONG length, ULONG limit, PULONG bytes);
ULONG HcdBotProbeCommand(PXHCI_CORE hc, const XHCI_TRB *trb, ULONG limit);
ULONG HcdEnumBotCaptureEligible(PXHCI_CORE hc, PHCD_PORT p);

/* What became of one thread control transfer (HcdThreadControlOutcome). */
#define HCD_CTL_DONE        0UL /* the device took it                    */
#define HCD_CTL_STALLED     1UL /* the device answered with a STALL      */
#define HCD_CTL_FAILED      2UL /* it completed with another error       */
#define HCD_CTL_NOT_SENT    3UL /* it never went out, or it timed out
                                 * (dev->Ep0Stuck, the reset requested,
                                 * or the device left)                   */
#define HCD_CTL_ABANDONED   4UL /* abandoned for a device cycle:
                                 * dev->CycleAbandon, and nothing more is
                                 * sent to the device                     */
ULONG HcdThreadControlOutcome(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              UCHAR requestType, UCHAR request,
                              USHORT value, USHORT index, ULONG length,
                              PULONG bytes);
ULONG HcdThreadControlDoor(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           USHORT value, USHORT index, ULONG length,
                           PULONG bytes);
/* Any request in the door's form (design record 0071, section 3.8), for
 * the contract's withdraw policy. Thread only. */
ULONG HcdThreadControlSoft(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           UCHAR requestType, UCHAR request, USHORT value,
                           USHORT index, ULONG length, PULONG bytes);
ULONG HcdThreadReaddress(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         ULONG linkKeep);
/* The whole configuration descriptor and the serial number, where one was
 * taken, read again and compared with the record's, as a resume's keep
 * identifies a device. Thread only, powered. */
ULONG HcdThreadSameIdentity(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* dev->SerialState: not read yet, no iSerialNumber, a usable serial id, a
 * string read that is no instance id, every read try failed. */
#define HCD_SERIAL_UNREAD   0UL
#define HCD_SERIAL_NONE     1UL
#define HCD_SERIAL_OK       2UL
#define HCD_SERIAL_REFUSED  3UL
#define HCD_SERIAL_FAILED   4UL
ULONG HcdDeviceReadSerial(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* A root port's deferred arrival read again in place, after
 * HcdDeviceReadSerial and before anything is configured; HCD_SDEFER_*
 * (hcd_enum.c). Thread only, powered. */
#define HCD_SDEFER_GO       0UL
#define HCD_SDEFER_FAIL     1UL
#define HCD_SDEFER_CANCEL   2UL
ULONG HcdDeviceSerialDefer(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* The identity record of port p's place: a root port's own, or for a hub's
 * port the IdPlaces entry of its place's instance key - found, or with `take`
 * taken (XhciFuncIdPlaceTake). NULL when a hub port's place is not known, or
 * not found without `take`. Thread only. */
PXHCI_ID_PLACE HcdIdPlace(PXHCI_CORE hc, PHCD_PORT p, ULONG take);
/* (idVendor << 16) | idProduct from the device descriptor. Context: any. */
ULONG HcdDeviceVidPid(PHCD_USB_DEVICE dev);
/* What one enumeration's text reads carry from PDO to PDO: the language id,
 * once read, and the string indexes that gave nothing. */
typedef struct _HCD_TEXT_READ {
    ULONG LangidRead;
    ULONG Langid;
    ULONG Failed[8];            /* bit (index & 31) of word index >> 5 */
} HCD_TEXT_READ, *PHCD_TEXT_READ;
ULONG HcdDeviceReadText(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                        const ULONG *indexes, ULONG count, ULONG flags,
                        PHCD_TEXT_READ state, WCHAR *out);
VOID HcdEnumCycle(PXHCI_CORE hc, ULONG port, ULONG serial);
/* Ask the thread to re-present in place the let-go function PDOs of the device
 * on `port` whose group is `serial` (a composite FDO's start;
 * HcdDevicePdoRepresentFunctions). Context: deferred or work. */
VOID HcdEnumRepresent(PXHCI_CORE hc, ULONG port, ULONG serial);
/* HcdCfgQemuStreamResync's outcomes (the test build's stream resync). */
#define HCD_RESYNC_CLEAN        0UL /* done, or nothing to do             */
#define HCD_RESYNC_RESTOPPED    1UL /* done after stopping it again        */
#define HCD_RESYNC_FAILED       2UL /* given up; the controller reset asked */
/* The test build's stage fault bit 20 (RdcUsbQemuStageFault), which the
 * invalidation reads (hcdInvalidate). */
#define HCD_STAGE_QEMU_DRAINLATE 0x00100000UL
/* Bit 21 adds a drain between reporting the removal and the claim. */
#define HCD_STAGE_QEMU_DRAINGAP  0x00200000UL
/* The wait after Address Device before the device is spoken to at its
 * address. */
#define HCD_SETADDRESS_MS      2UL

/* The calls the moved code makes to the host. */

struct _HCD_CONTROLLER;
struct _HCD_PIPE;

/* The bytes of the host's part laid out after a device record, which the
 * core allocates and zeroes with the record (record 0050, section 3, host
 * part). Context: any. */
ULONG HcdDeviceHostBytes(VOID);
/* The start and recovery's drains (record 0039): a drain asked for when an
 * event stands and the drain is admitted. Context: work; no lock held. */
ULONG HcdCommandDrain(struct _HCD_CONTROLLER *hc);
ULONG HcdDrainPending(struct _HCD_CONTROLLER *hc);
/* The host's transfer layer: the default pipe's records set up, a
 * device's requests ended with it (nonzero when none was kept), the
 * completion pass. Context: work; no lock held. */
VOID HcdIoPipeInitEp0(PHCD_USB_DEVICE dev);
ULONG HcdIoDeviceGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev);
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc);
/* Bulk-Only's remaining host reopening and restore of a kept device.
 * Context: work; no lock held on entry; may wait (record 0079 step 4). */
/* The tolerance clock, in XHCI_TOL_TICK_MS ticks. Context: any. */
ULONG HcdTolNow(struct _HCD_CONTROLLER *hc);
/* The low word of the system time, in 100 ns units, for the settle's
 * trace (no service gives it; record 0050, section 6). Context: any. */
ULONG HcdEnumSettleClock(VOID);
/* A device presented, withdrawn, its withdrawal asked after, its let-go
 * functions presented again, every device kept dormant (the presentation
 * upcalls from pair 6). HcdDevicePdoCreate answers the kit's status, a
 * success when it is not negative. Thread only. */
LONG HcdDevicePdoCreate(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev);
ULONG HcdDevicePdoGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev);
ULONG HcdDevicePdoExists(struct _HCD_CONTROLLER *hc, ULONG serial);
ULONG HcdDevicePdoRepresentFunctions(struct _HCD_CONTROLLER *hc,
                                     PHCD_USB_DEVICE dev);
VOID HcdDevicePdoDormantAll(struct _HCD_CONTROLLER *hc);
/* The door's pass (the door stays the host's, G16). Thread only. */
VOID HcdDoorService(struct _HCD_CONTROLLER *hc, ULONG serve);
/* The proof that the controller's DMA has stopped (record 0039). Thread
 * only. */
ULONG HcdCtlProveDmaStopped(PXHCI_EXTENSION ext);

#endif /* XHCI_ENUMCTL_H */
