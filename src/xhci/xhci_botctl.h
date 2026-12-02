/*
 * xhci_botctl.h - Bulk-Only orchestration (record 0079).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#ifndef XHCI_BOTCTL_H
#define XHCI_BOTCTL_H
#include "rdcuhost.h"
#include "rdcuxhc.h"
#include "xhci_core.h"
/* Context: work; no lock held; takes controller lock, never waits. */
void XhciBotSleepClass(XHCI_CORE *core, RDCU_U32 keepMask);
void XhciBotValues(XHCI_CORE *core, RDCU_U32 enabled,
                   RDCU_U32 keepMask, RDCU_U32 testDelayMs);
/* Context: deferred/work; controller lock held; never waits. */
void XhciBotAdmit(PHCD_USB_DEVICE dev, PHCD_PIPE pipe, RDCU_XFER *xfer,
                   RDCU_XHCI_BOT_BYTES *bot);
/* Context: deferred/work; no lock held; takes controller lock; never waits. */
void XhciBotEnd(PXHCI_CORE core, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                 RDCU_XHCI_BOT_BYTES *bot, ULONG result, ULONG requested,
                 ULONG moved, const UCHAR *setup, const UCHAR *head,
                 ULONG headBytes);
/* Context: work; no lock held; takes controller lock; never waits. */
void XhciBotSlowEnd(PXHCI_CORE core, PHCD_USB_DEVICE dev, ULONG event,
                     PHCD_PIPE pipe, ULONG result);
/* Context: deferred/work; no lock held; takes controller lock; never waits. */
ULONG XhciBotFlags(PXHCI_CORE core, PHCD_USB_DEVICE dev);
ULONG XhciBotLatch(PXHCI_CORE core, PHCD_USB_DEVICE dev);
/* Context: powered work under the power gate; no lock held; may wait. */
VOID XhciBotCaptureSleep(PXHCI_CORE core);
/* Context: work, controller lock held; drops only the capture's pause. */
VOID XhciBotReplayPauseLocked(PHCD_USB_DEVICE dev);
VOID XhciBotFinishSleep(PXHCI_CORE core, PHCD_USB_DEVICE dev);
/* Context: work on controller work sequence; no lock held; may sleep.
   Reopen takes serial hold then controller lock, releases in reverse. */
ULONG XhciBotRestore(PXHCI_CORE core, PHCD_USB_DEVICE dev);
ULONG XhciBotReopen(PXHCI_CORE core, PHCD_USB_DEVICE dev);
/* Context: deferred/work; controller lock held; takes no lock, never waits. */
VOID XhciBotXferRetired(PXHCI_CORE core, PHCD_USB_DEVICE dev);
#endif
