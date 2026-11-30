/*
 * xhci_staging.h - staging's edge with its host (xhci_staging.c): its
 * constants, its core routines and the interim calls it still makes to
 * the host (rdc-usb-windows's executor note, sections 12.5 and 12.10).
 * Typed host entries for staging are declared in rdcuxhc.h.
 */

#ifndef XHCI_STAGING_H
#define XHCI_STAGING_H

#include "xhci.h"
#include "xhci_core.h"

/* A mapping that has failed for this long ends its request NO_MEMORY. */
#define HCD_STAGE_MAP_GIVEUP_MS 5000UL
/* The retry timer's first period and its ceiling. */
#define HCD_STAGE_RETRY_FIRST_MS 10UL
#define HCD_STAGE_RETRY_LAST_MS 1000UL
/* Bytes one pass copies before it owes another deferred pass. */
#define HCD_STAGE_PASS_BYTES 0x100000UL
#define HCD_STAGE_HOLD_POLL_MS 20UL
#define HCD_STAGE_HOLD_POLLS   500UL

/* Staging's routines in the core. */

/* A record's request to staging's admission; an isochronous record's own
 * share filled; a record published; a record's end (its IN copied out
 * within the pass's budget); a cancelled record taken off staging. Context:
 * deferred or work, no lock held, but the Locked forms, controller lock
 * held. */
VOID HcdStageSubmit(PXHCI_CORE hc, PHCD_XFER x);
ULONG HcdStageIsoFill(PXHCI_CORE hc, PHCD_XFER x);
VOID HcdStagePublishedLocked(PXHCI_CORE hc, PHCD_XFER x);
ULONG HcdStageComplete(PXHCI_CORE hc, PHCD_XFER x, PULONG budget);
VOID HcdStageCancelLocked(PXHCI_CORE hc, PHCD_XFER x, LONG usbd);
/* Whether a request may need several TDs. Context: any. */
ULONG HcdStageMulti(PHCD_XFER x);
/* A pipe's and a stream set's staging, made and given back; admission
 * closed. Context: work, but the close of admission: deferred or work. */
LONG HcdStagePipeOpen(PXHCI_CORE hc, PHCD_PIPE pipe);
VOID HcdStagePipeClose(PXHCI_CORE hc, PHCD_PIPE pipe);
ULONG HcdStageStreamsOpen(PXHCI_CORE hc, PHCD_STREAMS st);
VOID HcdStageStreamsClose(PXHCI_CORE hc, PHCD_STREAMS st);
VOID HcdStageCloseAdmission(PXHCI_CORE hc);
/* An admission pass, the copy-outs that waited retried, a copy-out's wait
 * decided, an OUT's fill: from the core's deferred pass, the retry's
 * timer and the hold's letting go. Context: deferred, no lock held. */
VOID hcdStagePass(PXHCI_CORE hc);
VOID hcdStageRetryCopies(PXHCI_CORE hc);
ULONG hcdStageCopyWait(PXHCI_CORE hc, PHCD_XFER x, ULONG failed);
/* The copies (record 0047, slice 4), through the host's mapping of the
 * client's buffer, RdcuSvcXbufMap, at most XHCI_STAGE_XBUF_BYTES at a time
 * (the contract's bound): a span between the client's buffer and the TD's
 * staging, and an IN's bytes back to its client. Each returns 0 when the
 * host had no mapping now. Context: deferred or work, no lock held. */
#define XHCI_STAGE_XBUF_BYTES 0x10000UL
ULONG hcdStageCopy(PXHCI_CORE hc, PHCD_XFER x, ULONG toStage,
                   ULONG clientOff, ULONG stageOff, ULONG bytes);
ULONG hcdStageCopyOut(PXHCI_CORE hc, PHCD_XFER x);
ULONG hcdStageFill(PXHCI_CORE hc, PHCD_XFER x, ULONG pass,
                   PULONG ended, PULONG moved);
/* Work, no lock held, before publication. */
void XhciStageInit(PXHCI_CORE hc);

/* Work, no lock held. Apply the saved options after the extension reset;
 * end the options' active lifetime only after releasing the start. */
void XhciStageApplyStart(PXHCI_CORE hc);
void XhciStageEnd(PXHCI_CORE hc);
/* Open around the pool allocation, drain at stop or failed start, and
 * report and close at release. Context: work, no lock held. */
ULONG XhciStageOpen(PXHCI_CORE hc);
VOID XhciStageOpenPool(PXHCI_CORE hc);
RDCU_STATUS XhciStageOpenEnd(PXHCI_CORE hc, ULONG capacity);
VOID XhciStageDrain(PXHCI_CORE hc);
VOID XhciStageNotes(PXHCI_CORE hc);
VOID XhciStageClose(PXHCI_CORE hc);
/* Run a pending staging pass. Context: serialized deferred entry, no lock held. */
VOID XhciStageRun(PXHCI_CORE hc);
#if defined(XHCI_FLAVOUR_QEMU)
/* The hold let go, from its poll (xhci_ctltimers.c). Context: deferred,
 * no lock held. */
VOID hcdStageHoldLetGo(PXHCI_CORE hc, ULONG point, PHCD_XFER x, ULONG closed,
                       ULONG pass);
/* The test build's hold: taken at a point, whether it stands (staging
 * lock held), a pass it took ended. Context: deferred. */
ULONG hcdStageHoldTake(PXHCI_CORE hc, ULONG point, PHCD_XFER x);
ULONG hcdStageHoldsLocked(PXHCI_CORE hc, ULONG point, PHCD_XFER x);
VOID hcdStageHoldPassEnd(PXHCI_CORE hc);
#endif

/* The calls the layer makes to the host. */

struct _HCD_CONTROLLER;

/* The processor's time-stamp count, low and high words, for the copies'
 * cost (clock_fine's interim form). Context: any. */
VOID HcdTscRead(PULONG lo, PULONG hi);
/* The completion pass. Context: deferred or work, no lock held. */
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc);
/* A block of common buffer below 4 GB and its device address, and its
 * return (dma_alloc's and dma_free's interim form). Context: work. */
PVOID HcdDmaStreamAlloc(struct _HCD_CONTROLLER *hc, ULONG bytes,
                        RDCU_DEVADDR *pa);
VOID HcdDmaStreamFree(struct _HCD_CONTROLLER *hc, ULONG bytes,
                      RDCU_DEVADDR pa, PVOID va);
/* The tolerance clock, in XHCI_TOL_TICK_MS ticks (clock_ms's). Context:
 * any. */
ULONG HcdTolNow(struct _HCD_CONTROLLER *hc);
#endif
