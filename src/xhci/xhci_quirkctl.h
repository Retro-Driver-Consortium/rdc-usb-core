/*
 * xhci_quirkctl.h - the controller quirks' entries that reach the
 * extension's quirk state alone (xhci_quirkctl.c), which the host's start,
 * interrupt choice, poll, test hooks and transfer paths call
 * (rdc-usb-windows's rdcu_hcd_ctl.c, rdcu_hcd_log.c, rdcu_hcd_inj.c,
 * rdcu_hcd_quirk.c, rdcu_hcd_enum.c, rdcu_hcd_io.c). Made from the bus
 * driver's private header, rdc-usb-windows's rdcu_hcd.h (four
 * declarations), by scripts/arrival/hcd-ranges.json; the names are kept.
 * Each function states its context where it is defined.
 */

#ifndef XHCI_QUIRKCTL_H
#define XHCI_QUIRKCTL_H

#include "xhci.h"
#include "xhci_counters.h"
#include "xhci_core.h"

VOID HcdQuirkStartBegin(PXHCI_EXTENSION ext);
VOID HcdQuirkMsiRefused(PXHCI_EXTENSION ext);
VOID HcdQuirkPublishLocked(PXHCI_EXTENSION ext, PXHCIHC_COUNTERS c);
VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded);

/* The pieces of record 0025. Context: work, no contract lock held, but
 * HcdQuirkLinkNoOp: any. The quirk's word noted and published (lock not
 * held); the ASMedia write with its wait (in D0); the AMD bit before a
 * suspend and the shutdown's body (G13), using private adapter lifetime and actual-power facts and, for the
 * shutdown, whether the port switchover allows the routing write; the
 * stuck-link arming after a resume (restoresBefore: the restore count
 * before it); the link no-op test. */
VOID hcdQuirkPublish(PXHCI_CORE hc);
VOID hcdQuirkNote(PXHCI_CORE hc, ULONG quirk);
VOID HcdQuirkAsmFlow(PXHCI_CORE hc);
VOID HcdQuirkSuspendRun(PXHCI_CORE hc);
/* Exclusive lifecycle work, no lock, nonwaiting; mapping/reset excluded.
 * Borrows core for call only; ignored if unmapped, else owns power fact. */
VOID HcdQuirkPowerAccess(PXHCI_CORE hc, ULONG allowed);
ULONG HcdQuirkShutdownRun(PXHCI_CORE hc, ULONG pswAllowed);
VOID HcdQuirkResumed(PXHCI_CORE hc, ULONG restoresBefore);
ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev);

/* Exclusive start work; no contract lock held; may wait for PCI access. */
typedef struct _XHCI_QUIRK_ID_READ {
    ULONG Identity;
    ULONG Known;
    ULONG Fresh;
} XHCI_QUIRK_ID_READ;

/* Exclusive start work, no contract lock; PCI access may wait. The
 * call-owned identity is updated by value; no pointer is retained. */
ULONG HcdQuirkMsiAvoidRun(PXHCI_CORE core, ULONG found, ULONG value,
                          ULONG mode, ULONG strips, XHCI_QUIRK_ID_READ *id);
VOID HcdQuirkStartRun(PXHCI_CORE hc);

#endif
