/*
 * hcd_svc.h - the services the adapted controller files call, which the
 * miniport reached through usbport's registration packet and the HCD provides
 * itself, so that the controller sequence of xhci_init.c, xhci_cmd.c and
 * xhci_evt.c runs with the usbport services replaced. Implemented in
 * hcd_svc.c.
 *
 * Each keeps the contract of the usbport service it replaces where the
 * adapted code depends on it, and says where it does not:
 *
 *   HcdSvcWaitMs        UsbPortWait. PASSIVE_LEVEL only, as before; the
 *                       callers already stall instead below PASSIVE
 *                       (ext->InitBelowPassive).
 *   HcdSvcConfigSpace   UsbPortReadWriteConfigSpace: IRP_MN_READ_CONFIG or
 *                       IRP_MN_WRITE_CONFIG to the PCI PDO, as Windows 98
 *                       SE's uhcd.sys and NUSB's usbport send them. PASSIVE_LEVEL;
 *                       refuses above it rather than blocking.
 *   HcdSvcArmTimer      UsbPortRequestAsyncCallback: the callback runs once,
 *                       at DISPATCH_LEVEL from a timer DPC, on a private copy
 *                       of the context, and cannot be cancelled by the caller
 *                       (the stale-callback rule of the command watchdog is
 *                       unchanged). Unlike usbport's, a refusal is reported:
 *                       the slots are preallocated, and when none is free the
 *                       arm is refused rather than lost. A pending arm of
 *                       the same callback is superseded, unless the new
 *                       context is the older one: that arm is dropped.
 *   HcdSvcRequestReset  UsbPortInvalidateController(RESET): the controller is
 *                       declared failed and the recovery runs from the HCD's
 *                       PASSIVE-level thread rather than a usbport DPC.
 *   HcdSvcDmaNotStopped UsbPortBugCheck. The HCD owns its common buffer, so it
 *                       does not need to crash the machine to keep a live bus
 *                       master off freed memory: the block is never freed
 *                       (the free at close is skipped and counted). No
 *                       KeBugCheckEx import. The core's own since record
 *                       0034, step 5 (xhci_staging.c): the pin, staging's
 *                       admission closed, then the host told through the
 *                       contract's RdcuSvcDmaKeep.
 *
 * READING THE KEPT FILES. xhci_init.c, xhci_cmd.c, xhci_evt.c and xhci_pci.c
 * were the miniport's and their comments still speak of usbport, its
 * callbacks and its locks - in the present tense, as the design argument for
 * each step. The steps are kept, and so are the arguments; what changed is
 * who plays usbport's part. Read the comments with this key:
 *
 *   usbport / "the port driver"   the HCD's own code in hcd_*.c
 *   StartController               HcdStartController (hcd_ctl.c), at
 *                                 IRP_MN_START_DEVICE, after zeroing the
 *                                 extension as usbport did
 *   StopController                HcdStopController, at stop, surprise
 *                                 removal and remove
 *   EnableInterrupts / Disable-   XhciEnableInterrupts / XhciDisableInterrupts
 *     Interrupts                  called by HcdStartController / Stop in
 *                                 usbport's order
 *   ISR / InterruptDpc            hcdIsr / hcdIsrDpc, on the HCD's own
 *                                 IoConnectInterrupt and KDPC
 *   CheckController (500 ms)      the controller thread's health poll (100 ms)
 *   ResetController               HcdSvcRequestReset
 *   SuspendController /           IRP_MN_SET_POWER Dx / D0 (hcd_power.c)
 *     ResumeController
 *   MiniportSpinLock              the DISPATCH_LEVEL the thread raises to
 *                                 around the calls whose contract is it
 *   UsbPort* services             the HcdSvc* functions below
 *   the root hub's RH_* callbacks the device layer (hcd_dev.c); there is no
 *     and "usbport's root hub"    usbport root hub, and the HCD's own root hub
 *                                 is hcd_rh.c's
 *   UsbPortCompleteTransfer /     the URB records' completion (HcdIoDeferred,
 *     InvalidateEndpoint          hcd_io.c, through XhciSlotDeferredWork)
 *
 * The kept files, and the pure core beside them, also cite miniport files
 * that are no longer in the tree. Read those names with this key:
 *
 *   xhci_dispatch.c               DriverEntry and dispatch (hcd_entry.c,
 *                                 hcd_pnp.c), the log's DDK half and its
 *                                 flush (hcd_log.c), the pass-through
 *                                 (hcd_door.c, hcdDoorSnapshot), the common
 *                                 buffer (hcd_dma.c)
 *   xhci_slot.c                   the device layer the core calls (hcd_dev.c),
 *                                 enumeration (hcd_enum.c), configurations
 *                                 and pipes (hcd_cfg.c), the URB path
 *                                 (hcd_io.c, hcd_urb.c)
 *   xhci_rh.c                     the ports, read by the controller thread
 *                                 (hcd_enum.c) and answered by the root hub
 *                                 (hcd_rh.c)
 *   xhci_vhub.c, xhci_probe.c     nothing: the HCD has no virtual hub and no
 *                                 probe
 *
 * A comment that cites a usbport binary (a hint, an offset, a measured
 * ordering) is history: it records why the step exists, not a dependency.
 *
 * DDK-free declarations, so the host suites can link stubs of their own.
 */

#ifndef HCD_SVC_H
#define HCD_SVC_H

#include "xhci.h"


VOID HcdSvcWaitMs(PXHCI_EXTENSION ext, ULONG milliseconds);
MPSTATUS HcdSvcConfigSpace(PXHCI_EXTENSION ext, BOOLEAN read, PVOID buffer,
                           ULONG offset, ULONG length);
#if defined(XHCI_FLAVOUR_QEMU)
/* A read through the same IRP whose trace lines for D0h to DCh carry the
 * reader's own operation code (HCD_PSW_ACC_DIAG or HCD_PSW_ACC_SCAN, hcd.h)
 * in place of HCD_PSW_ACC_PCI_READ. The qemu flavour only. */
MPSTATUS HcdSvcConfigReadAs(PXHCI_EXTENSION ext, PVOID buffer, ULONG offset,
                            ULONG length, ULONG readOp);
#endif
/* The same IRP, answering the bytes the bus driver reports it moved
 * (IoStatus.Information) on a success, 0 on a failure: RdcUsbInterruptMode
 * 4's configuration routines, on NT 5.x alone. */
ULONG HcdSvcConfigBytes(PXHCI_EXTENSION ext, BOOLEAN read, PVOID buffer,
                        ULONG offset, ULONG length);
/* A controller reset requested with its reason (XHCI_WHY_*), the slot and
 * root port involved (0 for none; a slot's device names its own place) and
 * the reason's extra byte. The decision is HcdSvcRequestReset's of before,
 * unchanged; the reason is recorded. IRQL: <= DISPATCH_LEVEL, controller
 * lock released. */
VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra);
/* The same request with the place a staging site copied under the lock
 * (HcdSvcWhyStageLocked, taken by XhciTolWhyTake): the drain's, made after
 * it lets the lock go, so nothing is read from a slot then. `place` NULL
 * names none. IRQL: <= DISPATCH_LEVEL, controller lock released. */
VOID HcdSvcRequestResetPlaced(PXHCI_EXTENSION ext, ULONG reason, ULONG extra,
                              const XHCI_RESET_REC *place);
/* A request outside a reset site that marks the controller failed by a
 * direct assignment (the failed resume), recorded the same way. IRQL:
 * <= DISPATCH_LEVEL, controller lock held. */
VOID HcdSvcRecordWhyLocked(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra, ULONG begins);
/* An engine escalation's reason staged for the drain's request, with the
 * device of `slot` copied now; `slot` only when the event was matched to
 * that device's TD or to the outstanding command, 0 otherwise. IRQL:
 * DISPATCH_LEVEL, controller lock held. */
VOID HcdSvcWhyStageLocked(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                          ULONG extra);
/* The place of a slot's device read for a reset the debt defers
 * (XhciLeftDebtDefer) - its slot, root port, route and VID:PID while the
 * lock keeps its record valid; slot 0 or a free slot names none. IRQL:
 * <= DISPATCH_LEVEL, controller lock held. */
VOID HcdSvcWhyPlaceLocked(PXHCI_EXTENSION ext, ULONG slot,
                          PXHCI_RESET_REC place);
/* The DMA retention, the core's (xhci_staging.c; record 0034, step 5): the
 * controller could not be proven to have stopped mastering. Deferred or
 * work; the controller lock not held. */
VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext);
/* The event ring's segment for this start - the larger ring's window when
 * HcdDmaOpen got one, the controller block's own page otherwise - and its
 * TRB count. Fixed from HcdDmaOpen to HcdDmaClose. IRQL: any. */
ULONG HcdSvcEventRing(PXHCI_EXTENSION ext, volatile XHCI_TRB **va,
                      PULONG pa);
/* Every doorbell, after the write (xhci_pci.c): under a poll delivery the
 * poller's promotion and peek (hcd_poll.c), nothing otherwise.
 * DISPATCH_LEVEL, controller lock held. */
VOID HcdSvcDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value);

#if defined(XHCI_FLAVOUR_QEMU)
/* The qemu flavour's test aids, never in a published image: the
 * speed-table override, latched by the start (hcd_ctl.c), and the fault
 * injection hooks (xhci_testctl.c): the endpoint doorbell and the event
 * drain's swallowed Stopped event and injected Transfer Event
 * (xhci_evt.c). */
ULONG HcdSvcQemuPsiE460(PXHCI_EXTENSION ext);
/* The command doorbell (xhci_pci.c), withheld once for a command the hang
 * faults chose; the watchdog's abort written (xhci_cmd.c,
 * rung 1), where the chosen outcome is acted out. Controller lock held. */
/* The command ring given up or rebuilt (every invalidation, the ring's
 * setup at start and recovery, the restore): the layer's addresses on it
 * and its undelivered events dropped. IRQL: <= DISPATCH_LEVEL, the
 * controller lock held or not. */
#endif

#endif /* HCD_SVC_H */
