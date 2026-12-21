/*
 * xhci_xferio.h - the transfer path's edge with its host (xhci_xferio.c):
 * the functions of the pipe engine the host calls, and the calls the
 * engine makes to the host, the interim seam of this move
 * (rdc-usb-windows's executor note, sections 12.7 and 12.10), each to be
 * replaced by the contract's own form when what it reaches moves. A host
 * function takes the host's own controller structure, an incomplete type
 * here, which the core passes as its handle (XHCI_CORE.Host). Written new.
 */

#ifndef XHCI_XFERIO_H
#define XHCI_XFERIO_H

#include "xhci.h"
#include "xhci_core.h"

/* The engine's functions the host calls. */

/* A bulk data record; whether a request may need several TDs. Context:
 * any. */
ULONG hcdIsData(PHCD_XFER x);
ULONG hcdMulti(PXHCI_CORE hc, PHCD_XFER x);
/* With RdcUsbDmaStaging 0: a record's next chunk planned against the
 * grant in MapGrant and the record's SG room, 0 when it cannot be mapped
 * (context: any, no lock held); a record that may be pipelined given a
 * free wide entry (context: deferred or work, no lock held). The host
 * writes StagePage, the page offset of the request's first byte, before
 * either (design record 0058, step 2). */
ULONG hcdPlanChunk(PXHCI_CORE hc, PHCD_XFER x);
VOID hcdWideClaim(PXHCI_CORE hc, PHCD_XFER x);
/* The wide entry's promotion (design record 0058, step 3), called by the
 * host's channel routine around its mapping of the whole request: the
 * decision, XHCI_XFER_PROMOTE_NONE for a record that claimed no wide
 * entry, else XhciXpipePromote's verdict, the host mapping the whole
 * request on XHCI_XPIPE_PROMOTE; then the end, given the decision and
 * whether the whole request mapped, which returns 1 for a promoted
 * record. Context: deferred, no lock held. */
#define XHCI_XFER_PROMOTE_NONE 0xFFFFFFFFUL
ULONG XhciXferPromoteDecide(PXHCI_CORE hc, PHCD_XFER x, PVOID MapRegisterBase);
ULONG XhciXferPromoteEnd(PXHCI_CORE hc, PHCD_XFER x, ULONG decision,
                         ULONG promoted);
/* The wide pool's open and close (design record 0058, step 4): at a
 * start, the reset before the host's verdict, then the pool made on a
 * passed check and published, or with staging on the promotion
 * withdrawn; at a stop, the close, which returns 1 when an entry is
 * still owned and the pool is left kept. Context: work, no lock held. */
VOID XhciXferWideReset(PXHCI_CORE hc);
VOID XhciXferWideFinish(PXHCI_CORE hc, ULONG check);
VOID XhciXferWideWithdraw(PXHCI_CORE hc);
ULONG XhciXferWideClose(PXHCI_CORE hc);
/* A record started (staged, mapped or published) once its fill is done
 * and its pipe's turn has come. Context: deferred or work, no lock held. */
VOID hcdIoStart(PXHCI_CORE hc, PHCD_XFER x);
/* A record staged, mapped or refused: published, held or ended. Context:
 * deferred or work, no lock held. */
VOID HcdIoMapped(PXHCI_CORE hc, PHCD_XFER x, ULONG ok);
/* A record's wide entry given back. Context: deferred or work, no lock
 * held. */
VOID hcdWideRelease(PXHCI_CORE hc, PHCD_XFER x);
/* A client's pipe handle checked against the device's open pipes; a
 * stream's pipe. Context: any. */
PHCD_PIPE hcdPipeFromHandle(PHCD_USB_DEVICE dev, PVOID handle);
PHCD_PIPE hcdStreamAt(PHCD_PIPE pipe, ULONG id);
/* A retired or removed TD's record to the done list; the refills the walk
 * collected published; a wide record stopped; whether a TD's record is
 * being truncated. Context: deferred; controller lock held. */
VOID HcdIoRetired(PXHCI_CORE hc, PXHCI_TRANSFER t);
VOID HcdIoRemoved(PXHCI_CORE hc, PXHCI_TRANSFER t);
VOID HcdIoRefillFlush(PXHCI_CORE hc);
/* The endpoint's doorbell rung again after a completion with another TD
 * queued on the ring, when nothing withholds it (design record 0070,
 * section 5); 1 when rung. Context: deferred; controller lock held. */
ULONG HcdIoRingAgainLocked(PXHCI_CORE hc, PHCD_PIPE pipe,
                           const XHCI_XFER_EVENT_RESULT *result);
VOID HcdIoWideStop(PXHCI_CORE hc, PHCD_XFER x, LONG usbd);
ULONG HcdIoTruncating(PXHCI_TRANSFER t);
/* A pipe's next held record started; a pipe paused and resumed; whether a
 * device is idle. Context: deferred or work, but the Locked forms:
 * controller lock held. */
VOID HcdIoPipeRelease(PXHCI_CORE hc, PHCD_PIPE pipe);
VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe);
VOID HcdIoPipePauseLocked(PHCD_PIPE pipe);
ULONG HcdIoDeviceIdleLocked(PHCD_USB_DEVICE dev);
VOID HcdIoPipeUnpauseLocked(PHCD_PIPE pipe);
VOID HcdIoPipeResume(PXHCI_CORE hc, PHCD_PIPE pipe);
/* A pipe's records marked cancelled, with its stream pipes; the wait for
 * them to complete, with or without a budget of rounds. Context: work; the
 * waits at the lowest level. */
ULONG HcdIoPipeMarkAll(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd);
ULONG HcdIoPipeCancelAll(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd);
VOID HcdIoPipeWaitCancelled(PXHCI_CORE hc, PHCD_PIPE pipe);
ULONG HcdIoPipeWaitCancelledFor(PXHCI_CORE hc, PHCD_PIPE pipe,
                                PULONG rounds);
/* A pipe's and a device's records drained with a status; every device's
 * at shutdown. Context: work, controller lock not held: each takes it
 * itself. */
VOID HcdIoDrainPipe(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd);
ULONG HcdIoDeviceDrain(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
VOID HcdIoShutFlush(PXHCI_CORE hc);

/* Isochronous transfers (record 0047, slice 2), on the transfer the
 * record carries: the pipe-dependent half of the admission, which writes
 * the packets' lengths, and the record's end, which writes each packet's
 * Actual and Status and its exact USBD status into the host's list the
 * transfer's Core[HCD_XFER_ISO_USBD] names (one 32-bit word a packet), set
 * by the host with the packets at its fill. Context: deferred or work, no
 * lock held. */
#define HCD_XFER_ISO_USBD 6
PUSBPORT_ISO_TRANSFER hcdIsoBlock(PHCD_XFER x);
ULONG hcdIsoFill(PHCD_XFER x);
/* Work at open, or fixture setup, before the pipe is shared. */
ULONG HcdIsoMaxRuns(ULONG payload, ULONG staged);
ULONG hcdIsoRunBlockBytes(ULONG packets, ULONG payload, ULONG staged);
LONG hcdIsoAdmit(PXHCI_CORE hc, PHCD_XFER x);
LONG hcdIsoComplete(PHCD_XFER x, ULONG engine, LONG status,
                    PULONG bytesOut);

/* A record's fill from the transfer it carries (record 0047, slice 3): its
 * staging, wide and refill state cleared before the request is read; the
 * engine's fields from the transfer once the host has written it, with an
 * isochronous transfer's admission; a staged request's bounds once the
 * host has taken its buffer. Each fill step returns the USBD status that
 * refuses the request, or success. Context: deferred or work, no lock
 * held; the record is the caller's. */
VOID hcdIoFillReset(PHCD_XFER x);
LONG hcdIoFill(PXHCI_CORE hc, PHCD_XFER x);
LONG hcdIoFillStaged(PXHCI_CORE hc, PHCD_XFER x);

/* A record's claim and start (record 0047, slice 5): a free record of the
 * pipe claimed, or NULL when every record is out, the controller lock held by
 * the caller across its admission's checks and the claim, the caller giving
 * the record its request in the same hold; a filled record started, its
 * request's cancel routine armed by the host first (context: deferred or
 * work, no lock held). */
PHCD_XFER XhciXferClaimLocked(PHCD_PIPE pipe);
VOID XhciXferStart(PXHCI_CORE hc, PHCD_XFER x);

/* The completion pass over the done list (record 0047, slice 6), called by
 * the host with every completion pass excluded from kept notices, passes
 * running concurrently or nested where the host states
 * RDCU_CAP_PASS_AT_ONCE: each
 * record's end written into its transfer, the host's ending step asked
 * before the record's release, the transfer's callback called with a copy
 * taken before the release. Context: deferred or work, no lock held. */
VOID XhciXferDonePass(PXHCI_CORE hc);

/* A function PDO's requests (record 0047, slice 7): a record the host
 * found its PDO's marked cancelled as its cancel routine would mark it
 * (context: any the controller lock is taken in; controller lock held);
 * the wait until a pipe's records, its streams' included, are free, no
 * request waits for one and no cancel routine runs; a going device's
 * records drained and its references waited out, 0 when the drain keeps
 * the device (context: work, the lowest level, no lock held). */
VOID XhciXferMarkLocked(PXHCI_CORE hc, PHCD_XFER x);
VOID HcdIoWaitPipe(PXHCI_CORE hc, PHCD_PIPE pipe);
ULONG XhciXferDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev);

/* A record whose transfer names DevAddr, which the contract ends rather
 * than holds, retired in software once where an unproven halt asks for its
 * hold (XhciCtlHoldLocked; design record 0061, section 6): marked
 * cancelled, off its pipe's held list or its TD off the engine's queue,
 * the ring not touched, and onto the done list. Context: any the
 * controller lock is taken in; controller lock held; the record neither
 * free nor done. */
VOID HcdIoRetireLocked(PXHCI_CORE hc, PHCD_XFER x);

/* The calls the engine makes to the host. */

struct _HCD_CONTROLLER;

/* The completion pass over the done list. Context: deferred or work; lock
 * not held. */
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc);
/* The completion pass's calls (record 0047, slice 6): a record's end
 * before its release, the host's ending step of its request (its notes, a
 * Bulk-Only drive's machine told, the request written from the transfer
 * and its own objects let go; context: deferred or work, no lock held);
 * the record released, handed to the request that waits first on its
 * pipe, which returns 1, or freed (controller lock held); after the
 * callback, the device's reference returned and the record that went to a
 * waiting request, else NULL, launched for it (no lock held). The chunk's
 * map registers given back (staging off; the direct path's, the DMA
 * layer's own move); the next chunk's plan is the core's since design
 * record 0058, step 2 (hcdPlanChunk, above). */
VOID HcdIoXferEnding(struct _HCD_CONTROLLER *hc, PHCD_XFER x,
                     PHCD_USB_DEVICE dev, LONG status);
ULONG HcdIoRecordReleaseLocked(PHCD_PIPE pipe, PHCD_XFER x);
VOID HcdIoReleased(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev,
                   PHCD_XFER next);
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x);
/* Whether a request's cancel routine runs (record 0047, slice 7), which a
 * pipe's wait and a device's departure wait out. Context: any. */
ULONG HcdIoCancelsRunning(struct _HCD_CONTROLLER *hc);
/* The processor's time-stamp count and its processor, for the transfer
 * statistics (clock_fine's interim form). Context: any. */
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s);
/* A record's chunk to the host's DMA mapping, which answers through
 * HcdIoMapped; the host reckons the chunk's map registers from it (design
 * record 0058, step 2). Context: deferred or work, no lock held. */
VOID HcdDmaMapQueue(struct _HCD_CONTROLLER *hc, PHCD_XFER x);
/* A pipe's waiting requests taken onto `out`; those taken refused with
 * `usbd` at the next tick, or parked when contained. Context: the take:
 * controller lock held; the refusal: no lock held. */
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out);
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd,
                      ULONG contained);
/* One millisecond's wait of the calling thread (sleep's interim form).
 * Context: work, the lowest level, no lock held. */
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc);
/* A kept device's uncarried transfers failed, and a departing device's
 * doorbell queue flushed. Context: work; called with the controller lock
 * not held (the device drain releases it first). */
VOID HcdCfgFailDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev);
VOID HcdDoorFlushDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev);

#endif
