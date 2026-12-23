/*
 * xhci_rec.h - the transfer layer's records, which the core owns: the
 * records of the bus driver's I/O, staging and device layers
 * (rdc-usb-windows's src/wdm, rdcu_hcd.h) that hold no object of an
 * operating system, moved under their names by
 * scripts/arrival/hcd-ranges.json (rdc-usb-windows's note on the
 * executor's move, section 12.3). A block of DMA memory keeps its address
 * as the contract's 32-bit device address, RDCU_DEVADDR (record 0006,
 * principle 2), where the bus driver kept the kit's PHYSICAL_ADDRESS. The
 * comments of the moved lines are the bus driver's, where they say why.
 * A record's fields that are objects of the host's system (a transfer's
 * request, its buffer's description and its map; a pipe's list of the
 * requests no record holds yet; a device's object in the host's system
 * and its deferred requests) are not here: the host
 * keeps them in a host part the record points to (Host), which it
 * allocates with the record. xhci_core.h includes this header.
 */

#ifndef XHCI_REC_H
#define XHCI_REC_H

#include "xhci.h"
#include "xhci_list.h"
#include "xhci_usbport.h"
#include "xhci_xfer.h"
#include "xhci_xpipe.h"
#include "xhci_stream.h"
#include "xhci_xstat.h"
#include "xhci_tol.h"
#include "xhci_func.h"
#include "xhci_pipe.h"
#include "xhci_bot.h"
#include "xhci_susp.h"
#include "rdcuhost.h"

/* USBD statuses the bus driver sets, where usbdi.h is not included:
 * DEVICE_GONE and BUFFER_TOO_SMALL as WDK 7.1's inc\api\usb.h:459 and :451
 * define them (absent from the Windows 2000 DDK), the rest as the Windows
 * 2000 DDK's inc\usbdi.h does (lines 255, 263 and 279). */
#define HCD_USBD_DEVICE_GONE        ((LONG)0xC0007000L)
#define HCD_USBD_BUFFER_TOO_SMALL   ((LONG)0xC0003000L)
#define HCD_USBD_NO_MEMORY          ((LONG)0x80000100L)
#define HCD_USBD_ERROR_BUSY         ((LONG)0x80000400L)
#define HCD_USBD_INTERNAL_HC_ERROR  ((LONG)0x80000800L)
#define HCD_USBD_INVALID_PIPE       ((LONG)0x80000600L)
#define HCD_USBD_INVALID_PARAMETER  ((LONG)0x80000300L)
/* Windows 2000 DDK inc\usbdi.h:232. */
#define HCD_USBD_STALL_PID          ((LONG)0xC0000004L)
#define HCD_USBD_ERROR_SHORT_TRANSFER ((LONG)0x80000900L)
/* Windows 2000 DDK inc\usbdi.h:290 and :294. */
#define HCD_USBD_BAD_START_FRAME    ((LONG)0xC0000A00L)
#define HCD_USBD_ISOCH_REQUEST_FAILED ((LONG)0xC0000B00L)
/* Windows 2000 DDK inc\usbdi.h:312: a success-class value there. */
#define HCD_USBD_CANCELED           ((LONG)0x00010000L)
/* What a record marked CancelRequested completes with: the status of the
 * abort that marked it (HcdIoPipeCancelAll, HcdIoPipeMarkAll) - a resume's
 * DEV_NOT_RESPONDING, say - or CANCELED for its IRP's own cancel. */
#define HCD_XFER_CANCEL_STATUS(x)                                           \
    ((x)->CancelStatus != 0 ? (x)->CancelStatus : HCD_USBD_CANCELED)

/* The records a pipe carries: a fixed set, so no transfer allocates. */
#define HCD_PIPE_XFERS      4UL
/* A stream's pipe carries fewer: one request per stream at a time is UAS's
 * whole use of one (a tag per stream), and one more lets the next be
 * mapped while the first is on the ring. */
#define HCD_STREAM_XFERS    2UL
/* An isochronous pipe carries more: every record is a request a client
 * has handed over, so a stream of short requests is held on the ring
 * rather than waiting unmapped. The event budget counts one underrun for
 * each (XHCI_ISO_EVENTS_OVER_TRBS). */
#define HCD_ISO_WIDE(x) ((x)->Isoch && (x)->Pipe->Ep.MaxEsitPayload > RDCU_PAGE_SIZE)
#define HCD_ISO_PIPE_XFERS  8UL
#define HCD_ISO_DEEP_XFERS  24UL
/* The packet targets of a private ring (record 0063, sections 15.1.1 and
 * 15.7): up to XHCI_XFER_MAX_ISO_QUEUE_PACKETS at an interval of one
 * microframe, HCD_ISO_DEEP_PACKETS at a longer one. A ring for no more than
 * the smaller target has at most HCD_ISO_DEEP_TRBS TRBs and its pipe
 * HCD_ISO_DEEP_XFERS records. The larger one holds two TRBs a packet, the
 * wrap padding, the spare and the Link, and its pipe HCD_ISO_DEEP_MOST_XFERS
 * records, so that 1,024 packets fit in requests of 32. */
#define HCD_ISO_DEEP_MOST_XFERS 32UL
#define HCD_ISO_DEEP_PACKETS    512UL
#define HCD_ISO_DEEP_TRBS       1024UL
#define HCD_ISO_DEEP_MOST_TRBS  (2UL * XHCI_XFER_MAX_ISO_QUEUE_PACKETS + 3UL)
/* No other pipe has as many records. */
#define HCD_ISO_DEEP(pipe) ((pipe)->XferCount >= HCD_ISO_DEEP_XFERS)
/* An opted-in, unstaged narrow pipe reads only the DMA pages its packets
 * touch, including when gaps make the request span exceed the SG table. */
#define HCD_ISO_NARROW_DIRECT(hc, x) \
    ((hc)->IsoQueueMs != 0 && !(hc)->Staging && (x)->Isoch && \
     (x)->Pipe->Ep.MaxEsitPayload <= RDCU_PAGE_SIZE && \
     ((x)->Client->Pages != RDCU_NULL || (x)->Client->DevAddr != 0))

typedef struct _HCD_ISO_ARENA {
    ULONG Free;
    USHORT Head;
    XHCI_ISO_INDEXED Records[HCD_ISO_DEEP_MOST_XFERS];
    XHCI_ISO_SLOT Slots[1];
} HCD_ISO_ARENA, *PHCD_ISO_ARENA;

#define HCD_ISO_ARENA_OF(pipe) ((PHCD_ISO_ARENA)(PVOID)(pipe)->Iso)
#define HCD_ISO_RECORD(x) \
    (&HCD_ISO_ARENA_OF((x)->Pipe)->Records[(x) - (x)->Pipe->Xfers])

/* Data elements per chunk (xhci_pipe.h XHCI_PIPE_CHUNK_ELEMENTS), and the
 * one slot the SG list's own declaration already holds beyond them. */
#define HCD_SG_ELEMENTS     32UL

/* Every transfer's data is staged through DMA memory the driver owns. A TD
 * holds at most HCD_STAGE_TD_SLABS slabs of 64 KiB, two elements each at
 * most (cut at the 64 KB line), so HCD_SG_ELEMENTS covers it. */
#define HCD_STAGE_TD_SLABS  16UL
/* A record's staging state, and the kind of staging it holds. */
#define HCD_STAGE_S_NONE        0UL
#define HCD_STAGE_S_WAITING     1UL /* on StageQueue                      */
#define HCD_STAGE_S_FILLING     2UL /* its OUT copy running               */
#define HCD_STAGE_S_READY       3UL /* filled, or an IN, not published    */
#define HCD_STAGE_S_PUBLISHED   4UL /* on the ring                        */
#define HCD_STAGE_S_DRAINING    5UL /* its IN copy-out running            */
#define HCD_STAGE_S_COPY_PENDING 6UL /* a copy-out that could not map, on
                                      * StageCopyQueue                    */
#define HCD_STAGE_K_NONE        0UL
#define HCD_STAGE_K_SMALL       1UL /* the record's own small buffer      */
#define HCD_STAGE_K_SHARED      2UL /* slabs of the shared pool           */
#define HCD_STAGE_K_RESERVE     3UL /* its pipe's reserve                 */
#define HCD_STAGE_K_CONTROL     4UL /* the controller's control slab      */
#define HCD_STAGE_K_ISO         5UL /* its isochronous share              */

/* An isochronous record's request in the transfer engine's input format
 * (xhci_usbport.h), which the engine was written against and no usbport
 * builds here: one per record of an isochronous pipe, allocated with the
 * pipe, so no transfer allocates. */
typedef struct _HCD_ISO_BLOCK {
    USBPORT_ISO_TRANSFER Block;
    USBPORT_ISO_PACKET More[XHCI_XFER_MAX_ISO_PACKETS - 1];
} HCD_ISO_BLOCK, *PHCD_ISO_BLOCK;

/* The engine indexes Packet[] past its declared one into More[], so More
 * must start exactly where Packet[1] would: no padding between them on
 * either architecture. Block is the first member; MSVC 6.0 takes no nested
 * member in a constant offset. */
XHCI_C_ASSERT(hcd_iso_block_tail,
              XHCI_OFFSET_OF(HCD_ISO_BLOCK, More) ==
                  XHCI_OFFSET_OF(USBPORT_ISO_TRANSFER, Packet) +
                      sizeof(USBPORT_ISO_PACKET));

#define HCD_XFER_FREE       0UL
#define HCD_XFER_MAPPING    1UL     /* in staging or the map pump         */
#define HCD_XFER_ON_RING    2UL     /* published; the engine owns it      */
#define HCD_XFER_DONE       3UL     /* retired, on the done list          */
#define HCD_XFER_HELD       4UL     /* staged or not, waiting for its pipe */

/* A pipe's transfer record: a fixed set per pipe, so no transfer allocates.
 * Host is the record's host part, the host's own structure (an incomplete
 * type here), set when the record's pipe is made and never read by the
 * core: the request's objects and the map of its buffer. */
typedef struct _HCD_XFER {
    XHCI_TRANSFER Xfer;             /* first: CONTAINING_RECORD target    */
    LIST_ENTRY Link;                /* the map queue, then the done list  */
    struct _HCD_PIPE *Pipe;
    struct _HCD_XFER_HOST *Host;
    struct RdcuXfer *Client;        /* the accepted transfer, from the
                                     * claim to the callback; else NULL */
    ULONG State;                    /* HCD_XFER_*                          */
    ULONG Control;                  /* a control transfer (Setup used)    */
    ULONG In;                       /* data moves device to host          */
    XHCI_SETUP_PACKET Setup;
    ULONG Length;                   /* the URB's TransferBufferLength      */
    ULONG Offset;                   /* bytes of it moved by earlier chunks */
    ULONG Chunk;                    /* this chunk's bytes                  */
    LONG Status;                    /* USBD status before the engine's    */
    ULONG Engine;                   /* published: the engine's status and
                                     * byte count are the outcome          */
    ULONG CancelRequested;          /* its request was cancelled         */
    LONG CancelStatus;              /* an abort's own status for it, 0 for
                                     * CANCELED (HCD_XFER_CANCEL_STATUS) */
    ULONG ShortOk;                  /* USBD_SHORT_TRANSFER_OK was set     */
    ULONG Isoch;                    /* URB_FUNCTION_ISOCH_TRANSFER        */
    ULONG Asap;                     /* USBD_START_ISO_TRANSFER_ASAP       */
    ULONG Seq;                      /* its pipe's submission order        */
    ULONG Mapped;                   /* held with its chunk mapped         */
    /* The chunks of this request published; the stamp at which software
     * retired its last chunk with data still to move, and the one at which
     * the next chunk was queued for mapping, each cleared when used or
     * when the URB ends; controller lock. */
    ULONG ChunksPublished;
    XHCI_XSTAT_STAMP Retire;
    XHCI_XSTAT_STAMP MapQueued;
    /* An isochronous record's: the stamp at its claim, and whether its
     * request had waited for a record; controller lock. */
    XHCI_XSTAT_STAMP IsoClaim;
    ULONG IsoWaited;
    /* Controller lock: the wide
     * entry an eligible record claimed when it was filled (hcdFill), given
     * back when its first mapping does not promote or at its completion;
     * Promoted once that mapping covered the whole URB, from when its TDs
     * are cut from the entry's list (Cursor) two at a time and its life is
     * Rec's - slot 0 is Xfer, slot 1 the entry's. A refill that could not
     * be published waits (RefillHeld, HCD_REFILL_*) for the pipe's resume
     * or another TD's retirement; RefillNext links the controller's list of
     * refills to publish after a completion pass (HcdIoRefillFlush). Probe
     * marks the register-free check's own two records. */
    struct _HCD_WIDE_ENTRY *Wide;
    ULONG Promoted;
    ULONG RefillHeld;
    ULONG RefillQueued;
    struct _HCD_XFER *RefillNext;
    ULONG PipeCounted;
    ULONG Probe;
    XHCI_XPIPE_CURSOR Cursor;
    XHCI_XPIPE_REC Rec;
    struct _HCD_XFER_SG {
        USBPORT_SCATTER_GATHER_LIST List;
        USBPORT_SCATTER_GATHER_ELEMENT More[HCD_SG_ELEMENTS];
    } Sg;
    /* The TD's
     * staging, StageState HCD_STAGE_S_* and StageKind HCD_STAGE_K_* under
     * StageLock; StageSeg the addresses of its segments, StageSegBytes
     * each one's size (the last may be shorter); StageSlab the pool's
     * indices of the slabs it holds. SysVa: the URB's TransferBuffer, NULL
     * for an MDL. SmallVa and SmallPa: the record's own small buffer,
     * given with its pipe. StageEvent: the TD retired by its Transfer
     * Event, not taken off (controller lock). StageCopied: the IN chunk's
     * copy-out done; StageAbandon: a copy-out ended by a cancel or a drain
     * before it could map; StageFailAt: the first failed mapping of this
     * chunk (StageMapFails of them), on the controller's tolerance clock,
     * which no wall-clock change moves. StagePage: an isochronous share's
     * page offset, hcdIsoFill's fragment cut; with staging off, the page
     * offset of the request's first byte, which the host's fill writes and
     * the chunk plan and the wide claim read (xhci_xferio.c). */
    ULONG StageState;
    ULONG StageKind;
    ULONG StageCount;
    ULONG StageSegBytes;
    PUCHAR StageSeg[HCD_STAGE_TD_SLABS];
    ULONG StageSegPa[HCD_STAGE_TD_SLABS];
    USHORT StageSlab[HCD_STAGE_TD_SLABS];
    ULONG StageEvent;
    ULONG StageCopied;
    ULONG StageAbandon;
    ULONG StageWaited;              /* counted once as waiting            */
    ULONG StageMoved;               /* bytes its copies moved, failed or
                                     * not: the passes' 1 MiB bound      */
    ULONG StageMapFails;
    ULONG StageFailAt;              /* the tolerance clock's tick (100 ms) */
    ULONG StageIsoBase;             /* isochronous: packet 0's offset, the
                                     * share's byte 0                     */
    PUCHAR SysVa;
    PUCHAR SmallVa;
    ULONG SmallPa;
    ULONG IsoRunCount;              /* populated runs beyond inline pairs */
    ULONG StagePage;
    /* Held by the core (record 0038's helper; record 0039): set under the
     * controller lock when the core holds the record's transfer (Client,
     * the request's own: record 0047, slice 6, question 303), which the
     * helper queues and tells; never cleared, since a held record is
     * neither completed nor reused for the rest of the run. Zero with its
     * pipe. */
    ULONG Kept;
} HCD_XFER, *PHCD_XFER;

#define HCD_REFILL_NONE     0UL
#define HCD_REFILL_PAUSE    1UL     /* the pipe paused, or a truncation   */
#define HCD_REFILL_BUSY     2UL     /* the ring had no room               */

/* The record a TD of the URB path belongs to: both TDs of a pipelined
 * record carry it as their TransferParameters. */
#define HcdIoXferOf(t)      ((PHCD_XFER)(t)->TransferParameters)

/*
 * The wide entries: HCD_WIDE_ENTRIES of them, allocated with the
 * controller at its start when promotion is enabled and freed at its
 * stop. Each holds one request's whole mapping - up to
 * XHCI_XPIPE_WIDE_ELEMENTS page elements, a 2 MiB request at any
 * alignment - its second TD and that TD's own list. Owner under the
 * controller lock.
 */
#define HCD_WIDE_ENTRIES    8UL

/* A wide entry: the second TD and the whole mapping's list of a transfer
 * promoted to wide publication, one of the controller's pool (WidePool).
 * Owner is a transfer record of the pipe's, named by its structure tag. */
typedef struct _HCD_WIDE_ENTRY {
    struct _HCD_XFER *Owner;        /* NULL: free                         */
    ULONG Count;                    /* Wide's elements in use             */
    XHCI_TRANSFER Xfer;             /* slot 1's TD                        */
    struct _HCD_WIDE_SG {
        USBPORT_SCATTER_GATHER_LIST List;
        USBPORT_SCATTER_GATHER_ELEMENT More[XHCI_XPIPE_TD_ELEMENTS];
    } Sg;                           /* slot 1's TD list                   */
    /* The request's whole mapping, offsets from 0, as a list: on a big
     * ring it can be the TD's own list. The planner cuts larger aligned
     * requests and requests on ordinary rings into TDs. */
    struct _HCD_WIDE_LIST {
        USBPORT_SCATTER_GATHER_LIST List;
        USBPORT_SCATTER_GATHER_ELEMENT More[XHCI_XPIPE_WIDE_ELEMENTS - 2];
    } WideList;
} HCD_WIDE_ENTRY, *PHCD_WIDE_ENTRY;

/* The wide list's elements run on from the list's own two, as a transfer
 * record's do. */
XHCI_C_ASSERT(hcd_wide_list_tail,
              XHCI_OFFSET_OF(struct _HCD_WIDE_LIST, More) ==
                  XHCI_OFFSET_OF(USBPORT_SCATTER_GATHER_LIST, SgElement) +
                      2 * sizeof(USBPORT_SCATTER_GATHER_ELEMENT));

/* TRB scratch for big stream rings, beside the entries in the pool's
 * allocation. Packet alignment adds a sliced SG list after the scratch. */
#define HCD_WIDE_SCRATCH_TRBS (XHCI_XPIPE_WIDE_ELEMENTS + 2UL)

/* The same for a transfer record's list: SgElement[n] is written for n up
 * to HCD_SG_ELEMENTS - 1, past the two the list declares. The list is
 * 8-aligned on amd64 (its CurrentVa), so a size that were not a multiple
 * of 8 there would leave a hole before More. List is the first member, so
 * its own offset of SgElement is the one that counts. */
XHCI_C_ASSERT(hcd_sg_list_tail,
              XHCI_OFFSET_OF(struct _HCD_XFER_SG, More) ==
                  XHCI_OFFSET_OF(USBPORT_SCATTER_GATHER_LIST, SgElement) +
                      2 * sizeof(USBPORT_SCATTER_GATHER_ELEMENT));

/* A pipe: one endpoint of one device, or one stream of an endpoint, with
 * its fixed set of transfer records (Xfers, the last member: a pipe is
 * allocated for XferCount of them). Host is the pipe's host part, the
 * host's own structure (an incomplete type here), set when the pipe is
 * made and never read by the core: the requests that wait for a record. */
typedef struct _HCD_PIPE {
    ULONG Signature;
    struct _HCD_USB_DEVICE *Device;
    struct _HCD_PIPE_HOST *Host;
    ULONG Dci;
    ULONG EndpointAddress;
    ULONG TransferType;             /* XHCI_PIPE_XFER_*                    */
    ULONG MaxPacketSize;
    ULONG Interval;                 /* bInterval, as reported to clients  */
    ULONG Interface;                /* bInterfaceNumber it belongs to     */
    PXHCI_RING Ring;                /* EP0: the device's; else OwnRing    */
    PXHCI_TRANSFER_QUEUE Queue;     /* EP0: the device's; else OwnQueue   */
    XHCI_RING OwnRing;
    XHCI_TRANSFER_QUEUE OwnQueue;
    ULONG PoolIndex;
    ULONG Closed;                   /* deconfigured: no more submissions  */
    ULONG Halted;                   /* a STALL; the client resets the pipe */
    /* The device's sequence (an endpoint's pipe, never a stream's; under
     * the controller lock): a TD was published, or a surviving TD
     * restarted, on the endpoint or any stream of it since both ends last
     * restarted its sequence - the select that opened it, a RESET_PIPE or
     * RESET_PORT that succeeded, or a streams open or close whose
     * CLEAR_FEATURE(ENDPOINT_HALT) the device took.
     * A streams open or close of a used endpoint owes the device that
     * clear (hcdCfgStreamsSequence). */
    ULONG SeqUsed;
    /* An endpoint's pipe, never a stream's; the thread's: a
     * RESET_PIPE's Reset Endpoint restarted the host's toggle and left the
     * endpoint Stopped, and the device did not take its
     * CLEAR_FEATURE(ENDPOINT_HALT), so the device's half is owed. The pipe
     * holds one pause for it (Paused counts it) until the half is done
     * (hcdCfgReset) or the endpoint's context is replaced
     * (hcdCfgConfigureAdd: RESET_PORT, a recycle, a streams open or close),
     * either of which ends it (hcdCfgOwedEnd); a select or the device's
     * going frees the pipe with it. */
    ULONG ClearOwed;
    ULONG CancelPending;            /* a record of it was cancelled      */
    ULONG DrainPending;             /* a refused retire: stop and drain  */
    ULONG Paused;                   /* the thread is stopping or editing
                                     * it: nothing is published meanwhile */
    LIST_ENTRY Held;                /* records mapped while Paused, or
                                     * behind Exclusive                   */
    ULONG SuspendPause;             /* one of Paused is selective
                                     * suspend's gate; controller lock     */
    ULONG SuspStopWatch;            /* the suspend's Stop Endpoint is out:
                                     * its Stopped event is read for     */
    ULONG SuspStopUntouched;        /* positive evidence that the head TD
                                     * moved nothing; both controller
                                     * lock                               */
    struct _HCD_XFER *Exclusive;    /* a request split into chunks: none
                                     * other is published until it ends   */
    ULONG BigRing;                  /* a stream's ring of
                                     * XHCI_STREAM_BIG_RING_TRBS - a
                                     * promoted request goes as one TD    */
    ULONG TruncHeld;                /* a pipelined record's
                                     * successor waits for the thread to
                                     * take it off - nothing rings this
                                     * pipe's doorbell; controller lock   */
    ULONG Seq;                      /* the last submission's order         */
    XHCI_PIPE_EP Ep;                /* its descriptor, decoded (xhci_pipe) */
    PHCD_ISO_BLOCK Iso;             /* isochronous: XferCount blocks,
                                     * IsoBlockBytes apart (hcdIsoBlock)  */
    ULONG IsoBlockBytes;            /* one block at IsoMaxPackets          */
    ULONG IsoMaxPackets;            /* a request's packet bound: 62 on a
                                     * pool ring, up to 128 on a page     */
    ULONG IsoRecordsPeak;           /* the most records out at once
                                     * (the counter iso.recs);
                                     * controller lock                    */
    XHCI_ISO_TIMING IsoTiming;      /* the stream's timing;
                                     * controller lock                    */
    /* The thread's; read under the controller lock: the ring page this
     * pipe's ring lives in, NULL on a pool ring, and what the pipe adds to
     * the event budget's IsoCapOut - its ring's capacity plus
     * XHCI_ISO_EVENTS_OVER_TRBS - given back once, when it can publish no
     * more (hcdCfgIsoCountReturn). */
    PVOID IsoPageVa;
    RDCU_DEVADDR IsoPagePa;
    ULONG IsoPageBytes;
    ULONG IsoWideRing;
    ULONG IsoPublished;             /* producer needs an ERDP fence on close */
    ULONG IsoCount;
    ULONG IsoOptional;              /* private ring credits above IsoCount */
    ULONG IsoNext;                  /* the frame after the last queued
                                     * packet's; controller lock          */
    ULONG IsoFlowFresh;             /* the next isochronous request
                                     * starts a data flow (a new context, or
                                     * the ring ran dry), so may carry a
                                     * first-TD Frame ID without CFC
                                     * (XhciXferIsoFlowNext); controller
                                     * lock                               */
    ULONG RingWait;                 /* a record waits for ring room;
                                     * controller lock                    */
    /* The stamp at which software found this ring empty with a request
     * unfinished, until the next publication on it or that request's end;
     * controller lock. */
    XHCI_XSTAT_STAMP Empty;
    /* Streams. An endpoint with streams open
     * has Streams, and takes no transfer itself; each stream is a pipe of
     * its own with Parent the endpoint's and StreamId 1..31, on a ring in
     * the endpoint's stream block. Streams and its Live under the
     * controller lock. */
    ULONG StreamId;                 /* 0: not a stream                    */
    ULONG StreamFault;              /* a stream's own event halted or
                                     * errored the endpoint: its recovery
                                     * owes it a Set TR Dequeue
                                     * (hcdCfgRecoverDequeue); controller
                                     * lock                               */
    /* On an endpoint pipe:
     * StreamContract, its streams opened by a declaring client on a flagged
     * controller and acknowledged; DeqDebt, a stream's position withheld,
     * owning exactly one pause reference of this object until a successful
     * command gives it a new context. Thread, controller lock. */
    ULONG StreamContract;
    ULONG DeqDebt;
    /* Short IN transfers completed as an error (the client asked that a
     * short transfer be one) on this pipe, the first
     * XHCI_USBDX_NOTE_SHORT_MAX noted; interlocked. */
    volatile LONG ShortRefused;
    struct _HCD_PIPE *Parent;       /* a stream's endpoint pipe           */
    struct _HCD_STREAMS *Streams;   /* the endpoint's open streams        */
    /* The thread's: a closed pipe
     * whose ring an Endpoint Context may still name is held on its
     * device's Retained list, not freed, until a proof releases it - a
     * successful Configure Endpoint dropping its DCI, a Reset Device, the
     * slot's going (hcdCfgRetain). Pinned: held after a command
     * whose outcome was never seen, until the slot goes (the HCRST that
     * outcome requested). */
    struct _HCD_PIPE *RetainNext;
    ULONG Pinned;
    /* The pipe's staging, taken when it opens and given back when it is freed.
     * StageVa: its block - the records' small buffers, then its page
     * reserve, or an isochronous pipe's shares - StageOwn when the pipe
     * allocated it (a stream's is a slice of its endpoint's block).
     * ReserveKind HCD_STAGE_RES_*: a page (ReserveVa, inside the block) or
     * a slab, the pool's ReserveSlab or one allocated for it (ReserveOwnVa).
     * ReserveBusy: a TD holds it, StageBlockPass: the admission pass that
     * found its head unable to move, both under StageLock. IsoShareBytes:
     * an isochronous record's share. */
    PUCHAR StageVa;
    RDCU_DEVADDR StagePa;
    ULONG StageBytes;
    ULONG StageOwn;
    ULONG ReserveKind;
    PUCHAR ReserveVa;
    ULONG ReservePa;
    ULONG ReserveBytes;
    ULONG ReserveSlab;
    PUCHAR ReserveOwnVa;
    RDCU_DEVADDR ReserveOwnPa;
    ULONG ReserveBusy;
    ULONG StageBlockPass;
    ULONG IsoShareBytes;
    ULONG XferCount;                /* records in Xfers: a stream's pipe is
                                     * allocated short (HCD_STREAM_XFERS),
                                     * an isochronous one long
                                     * (eight, 24 or 32 records)          */
    HCD_XFER Xfers[HCD_PIPE_XFERS]; /* last: see XferCount                */
} HCD_PIPE, *PHCD_PIPE;

/* hcdCfgCancelPipe's walk holds two TDs a record of an ordinary pipe; an
 * isochronous record is one TD group. */
XHCI_C_ASSERT(hcd_cancel_tds, HCD_ISO_DEEP_XFERS >= 2UL * HCD_PIPE_XFERS);

/* A retired isochronous ring page: the allocation of a pipe freed while
 * its endpoint's context may still name the ring, on its device's
 * IsoPagesRetired until a proof frees it. Pool, the thread's. Pa is the
 * block's device address. */
typedef struct _HCD_ISO_PAGE {
    struct _HCD_ISO_PAGE *Next;
    ULONG Dci;
    PVOID Va;
    RDCU_DEVADDR Pa;
    ULONG Bytes;
} HCD_ISO_PAGE, *PHCD_ISO_PAGE;

/*
 * An endpoint's open streams: the plan, the one DMA block holding the
 * Primary Stream Context Array and every stream's ring (xhci_stream.h,
 * XhciStreamLayout), and the pipes. Ring and Pipe are indexed by Stream
 * ID, [0] unused. Live is set once the Configure Endpoint that installs
 * the array has succeeded: only then does a stream's handle resolve.
 * Allocated and freed by the thread; read by the event handler and the
 * dispatch under the controller lock. Pa and StagePa are the two blocks'
 * device addresses.
 */
typedef struct _HCD_STREAMS {
    ULONG Count;                    /* granted: Stream IDs 1..Count       */
    ULONG Dci;                      /* the endpoint's, for a retired block */
    ULONG Entries;
    ULONG MaxPStreams;
    ULONG Live;
    PVOID Va;
    RDCU_DEVADDR Pa;
    XHCI_STREAM_LAYOUT Layout;
    ULONG RingTrbs;                 /* each stream's ring (1024 on a big
                                     * block, else the pool's 64)        */
    PXHCI_RING Ring[XHCI_STREAM_MAX_ENTRIES];
    struct _HCD_PIPE *Pipe[XHCI_STREAM_MAX_ENTRIES];
    struct _HCD_STREAMS *Next;      /* the device's StreamsRetired list    */
    /* Every stream's staging - its records' small buffers and its page
     * reserve - in one block of the endpoint's. */
    PUCHAR StageVa;
    RDCU_DEVADDR StagePa;
    ULONG StageBytes;
} HCD_STREAMS, *PHCD_STREAMS;

/* A device the bus has addressed: the bus's record of it, one per device,
 * made at enumeration. Controller is the host's handle for the device's
 * controller and Host the record's host part, the host's own structures
 * (incomplete types here), neither read by the core: on the host's side
 * are the device's object in the host's system and the requests deferred
 * while the device is suspended. */
typedef struct _HCD_USB_DEVICE {
    struct _HCD_CONTROLLER *Controller;
    struct _HCD_DEVICE_HOST *Host;
    ULONG Port;             /* root port, 1-based: the path starts there */
    ULONG Location;         /* its port object, hc->Ports[Location - 1]:
                             * the root port itself, or a hub's port     */
    ULONG SlotId;
    ULONG Speed;            /* the Protocol Speed ID: PORTSC's on a root
                             * port, looked up for its class behind a hub */
    ULONG SpeedFallback;    /* Speed is the default ID, given behind
                             * a hub where the root port's USB 2.0 table
                             * names no such speed (HcdHubPlace); every
                             * decode of it asks HcdDeviceSpeedClass     */
    /* Its place behind hubs, fixed
     * at Enable Slot and written into every Slot Context it is given
     * (HcdDeviceSlotParams): all 0 on a root port. */
    ULONG Route;            /* Route String                               */
    ULONG Tier;             /* hubs above it                              */
    ULONG TtSlot;           /* Parent (TT) Hub Slot ID, FS/LS behind HS   */
    ULONG TtPort;           /* Parent (TT) Port Number                    */
    ULONG TtMulti;          /* that hub runs its multi-TT interface       */
    /* A hub the bus serves: its hub object, and what its own
     * Slot Context says of it once configured (Hub = 1). The status-change
     * transfer's record lives here, not in the hub object, because it is
     * the device's queue that holds it until the slot goes. */
    struct _HCD_HUB *Hub;
    ULONG HubMarked;        /* Configure Endpoint carries the hub fields  */
    ULONG HubPorts;         /* Number of Ports: bNbrPorts                 */
    ULONG HubTtt;           /* TT Think Time                              */
    ULONG HubMtt;           /* its multi-TT interface is enabled          */
    XHCI_TRANSFER HubXfer;
    ULONG HubXferArmed;     /* on the ring; controller lock               */
    ULONG HubXferDone;      /* retired, not yet looked at; controller lock */
    ULONG Mps0;
    XHCI_RING Ep0;
    /* EP0 through the transfer engine (xhci_xfer.c): its queue, the one
     * record the thread's control transfers use, and that record's end,
     * under the controller lock. */
    XHCI_TRANSFER_QUEUE Ep0Queue;
    XHCI_TRANSFER Ep0Xfer;
    ULONG Ep0Done;
    UCHAR DeviceDesc[18];
    PUCHAR Config;          /* the whole configuration descriptor       */
    ULONG ConfigLength;
    /* SuperSpeed: the link rate the port trained at, in
     * kbit/s, whether it is SuperSpeedPlus, and the BOS descriptor, kept
     * whole (pool; NULL when none was read) with what XhciPipeParseBos
     * made of it - for the endpoint rules and the snapshot. */
    ULONG RateKbps;
    ULONG Plus;
    /* Its own SuperSpeed link's rank (XHCI_SS_RANK_*, xhci_sshub.h): on a
     * root port from the PSI rate and PORTLI at Address Device,
     * behind a SuperSpeed hub from that hub's extended port
     * status (HcdHubPlace); 0 unknown, and 0 for a USB 2.0 device. And,
     * for an SS/SSP device behind a hub that outranks its link, that hub's
     * Slot ID and port for the Slot Context's Parent Hub Slot ID and Parent
     * Port Number (xHCI Table 6-6) - kept apart from TtSlot/TtPort, which
     * name a transaction translator that CLEAR_TT_BUFFER is sent to. */
    ULONG SsLinkRank;
    ULONG SsParentSlot;
    ULONG SsParentPort;
    PUCHAR Bos;
    ULONG BosLength;
    XHCI_PIPE_BOS BosInfo;
    ULONG PdoGroup;         /* the Group of its PDO(s)                   */
    ULONG Split;            /* configured by the bus for function PDOs
                             * (HcdCfgParentConfigure)                   */
    ULONG IfaceUsed;        /* split: interfaces (bit n) whose endpoints
                             * were opened since the device last restarted
                             * their toggles; a function's re-select owes
                             * them SET_INTERFACE                        */
    ULONG Abandoned;        /* off its port with the slot still enabled:
                             * the next powered pass disables it        */
    /* Its Disable
     * Slot met a left command's debt (HCD_CMD_LEFT), so it is quarantined
     * as one that failed is - off its port, kept in SlotDevice[] - but
     * owed: no reset was requested, and the thread's settlement pass
     * stops its endpoints and disables its slot through hcdCmdSettle.
     * Thread only. */
    ULONG OwedQuarantine;
    /* The verdict survives the wrappers: the TRB type
     * of a command naming its slot that was
     * aborted cleanly (AbortVerdict) or left (CmdLeft),
     * set by hcdCommand under the controller lock, persistent until its
     * record is freed. 0 none. AdmitRefused:
     * the TRB type of the first command naming its
     * slot that ordinary admission refused because another command's
     * debt stood (hcdAdmitRefusedMark; nothing of it was submitted, but
     * its caller may have paused the device for it), so that the
     * device is owned and reconciled as a left command's is - frozen,
     * failed alone by its caller's hcdCfgFault or at the debt's
     * clearing (hcdMarkedService) - never left paused awaiting a reset.
     */
    ULONG AbortVerdict;
    ULONG CmdLeft;
    ULONG AdmitRefused;
    /* The device failed
     * alone (HcdEnumFailAlone), set under the controller lock, persistent
     * until its record is freed; with either mark above it freezes the
     * device (HCD_DEV_FROZEN). AloneCycled: its cycle is queued
     * (HcdCfgCycleAlone), so a second fault for the same failure requests
     * nothing. Thread only. */
    ULONG FailedAlone;
    ULONG AloneCycled;
    ULONG ResumeRef;        /* the temporary pool reference
                             * its rings are held under while kept across
                             * a resume, before its new slot; 0 none;
                             * thread                                     */
    ULONG QuietMark;        /* its function's quiet declaration,
                             * valid while it equals the controller's
                             * MarkGen + 1; 0 none. Cleared by any transfer
                             * taken or parked off EP0 (HcdIoSubmit).
                             * Controller lock                           */
    ULONG ResumeEpoch;      /* one more at each restore across a
                             * re-initialization; controller
                             * lock                                       */
    /* A Bulk-Only
     * drive's transport as the bus sees it, fed only with
     * the resume keep's Bulk-Only switch on (BotShape 1: one interface,
     * one SCSI
     * Bulk-Only setting, its two bulk pipes' DCIs); controller lock.
     * BotConfigured: a select has been served since the enumeration.
     * BotLatch: set by the keep's decision, cleared by any admission of a
     * function request; BotKeeping: a Bulk-Only keep in progress, its
     * identity read on the live slot for this sleep. BotXfer: the medium check's own transfer (no request),
     * armed and done under the controller lock. */
    XHCI_BOT Bot;
    ULONG BotShape;
    ULONG BotDciIn;
    ULONG BotDciOut;
    ULONG BotConfigured;
    ULONG BotLatch;
    ULONG BotKeeping;
    XHCI_BOT_ID BotRecorded;
    ULONG BotCaptureGen;
    ULONG BotCaptureConnect;
    ULONG BotCaptureWhy;
    ULONG BotFenced;
    ULONG BotCapturePaused;
    ULONG BotCapturing;
    ULONG BotProbeFault;
    ULONG ResumePortFence;
    XHCI_TRANSFER BotXfer;
    ULONG BotXferArmed;
    ULONG BotXferDone;
    ULONG LinkKeepCount;    /* kept across a link's recovery this
                             * many times since LinkKeepFirst, a tolerance-
                             * clock tick (XhciEnumLinkKeepRecent); thread */
    ULONG LinkKeepFirst;
    ULONG HoldAsked;        /* a send-back to USB 2.0 was accepted for it
                             * (HcdHoldRequestUsb2): no PDO, Present until
                             * the hold service disconnects or refuses it */
    ULONG HoldRefused;      /* that request was refused late: refused in
                             * place, never asked again                  */
    /* The serial number string as an instance id (HcdDeviceReadSerial),
     * read once per enumeration before its first
     * PDO: HCD_SERIAL_*, and SerialId non-empty only when HCD_SERIAL_OK. */
    ULONG SerialState;
    char SerialId[XHCI_SERIAL_ID_BYTES];
    ULONG SerialLang;            /* language that returned the serial */
    /* The transfer path. Refs counts the requests that hold the record,
     * taken under PdoListLock while the PDO still names it; Gone, under
     * the controller lock, refuses new submissions once the thread has
     * begun freeing it (hcdDeviceFree waits Refs out). */
    volatile LONG Refs;
    ULONG Gone;
    ULONG AbortAll;         /* the PDO is being removed: abort every pipe */
    ULONG Ep0Stuck;         /* the thread's EP0 record timed out, or its
                             * wait was abandoned for a cycle, and may
                             * still be queued: no control transfer until
                             * the device's slot is taken back            */
    /* CycleMark: the cycle
     * wanted, set by the event path and taken by the thread under the
     * controller lock (HcdTolCycleMark). CycleAbandon: the thread gave its
     * own EP0 work on the device up for that cycle (HCD_CTL_ABANDONED);
     * Ep0Abandoned: and a TD of it was outstanding, so the scratch is held
     * (ScratchHeld) until the slot is taken back. Thread only. */
    XHCI_TOL_MARK CycleMark;
    /* An event on the slot carried a slot-fatal code (XhciXferSlotFatal):
     * set by the event DPC, taken by the thread (hcdSlotFatalService),
     * both under the controller lock. */
    ULONG SlotFatal;
    ULONG CycleAbandon;
    ULONG Ep0Abandoned;
    ULONG Ep0Halted;        /* a URB's control transfer stalled: the
                             * thread owes Reset Endpoint + Set TR
                             * Dequeue, controller lock                  */
    HCD_PIPE Ep0Pipe;
    /* The configuration (the thread's): the open pipes by DCI,
     * read by the event DPC under the controller lock, the pool rings they
     * hold, and the configuration value SET_CONFIGURATION sent. */
    PHCD_PIPE Pipes[32];
    ULONG PoolRings;
    ULONG ConfigValue;
    PUCHAR Selected;                /* the client's configuration, copied
                                     * at SELECT_CONFIGURATION, for
                                     * SELECT_INTERFACE                   */
    ULONG SelectedLength;
    ULONG Stale;                    /* endpoints (DCI bits) enabled on the
                                     * controller with no pipe, after a
                                     * failed select; the next Configure
                                     * Endpoint drops them                */
    struct _HCD_PIPE *Retained;     /* closed pipes whose rings
                                     * the controller may still hold, the
                                     * stale endpoints' and the pinned
                                     * (HCD_PIPE.RetainNext); thread      */
    UCHAR Alternate[32];            /* each interface's alternate setting
                                     * by bInterfaceNumber, as the last
                                     * select left it: RESET_PORT replays
                                     * the nonzero ones                   */
    ULONG FuncRelease;              /* split: interfaces (bit n) of
                                     * function PDOs removed, whose pipes
                                     * and alternates the thread owes a
                                     * release; controller
                                     * lock                               */
    UCHAR FuncReleaseTries[32];     /* each interface's failed release
                                     * passes in a row, so a refused one
                                     * is retried, but not forever; reset
                                     * when its debt is settled or taken
                                     * over; thread                       */
    struct _HCD_ISO_PAGE *IsoPagesRetired; /* the
                                     * isochronous ring pages of pipes
                                     * freed while their endpoint was not
                                     * Disabled, freed by the proof that
                                     * frees a retired stream block; thread */
    struct _HCD_STREAMS *StreamsRetired; /* stream blocks of pipes closed
                                     * while their endpoint was still
                                     * enabled: the controller may hold
                                     * the array until the slot goes
                                     * thread                             */
    /* Selective suspend: the link machine, written by the thread alone and
     * read under the controller lock, and a wake event whose sequence the
     * pass owes. The slow requests deferred while SUSPENDED are the
     * host's (its part of the record). */
    XHCI_SUSP_LINK Susp;
    ULONG SuspWakeDue;
    /* The idle notification's batch count: the last
     * batch formed for the device, 0 before the first; thread, under the
     * controller lock. */
    ULONG IdleBatch;
    /* Function wake: the first interface of every USB 3
     * function of the active configuration (bit n: bInterfaceNumber n), and
     * those whose GetStatus(interface) answered Function Remote Wake
     * Capable. Written by the thread under the controller lock, cleared at
     * a configuration change's entry and written at its exit
     * (XhciSuspCfgExit); 0 for a new device and with the switch at 0. The
     * notification latch lives in Susp (FwPending). */
    ULONG FwFirsts;
    ULONG FwCapable;
    ULONG FwArmedAll;       /* the union of its PDOs' FwArmed, kept by the
                             * thread under the controller lock for the
                             * snapshot, which walks no PDO chain        */
    /* Its storage transport decision, kept for the snapshot and the
     * query, which walk no PDO chain: the interfaces with a mass-storage
     * decision seen (bit n: interface n below 31, bit 31 a device PDO or
     * a higher number) and their count, and the lowest-numbered one's
     * decision. Written by the thread under the controller lock
     * (hcdXportKeep); XportCount 0: none. */
    ULONG XportSeen;
    ULONG XportCount;
    ULONG XportIface;       /* bInterfaceNumber, 0xFF a device PDO       */
    ULONG XportTransport;
    ULONG XportWhy;
    ULONG XportAlternate;
    ULONG XportInputs;      /* XHCI_XPORT_F_*                            */
    ULONG XportTriple;      /* class 7:0, subclass 15:8, protocol 23:16  */
    /* Whether the host presents the device: set where its PDO is made or
     * revived and cleared where it is withdrawn, kept dormant or released,
     * each beside the pointer in the same ownership and synchronization
     * interval (the host's writers). The core tests this word, never the
     * host's PDO. */
    ULONG Presented;
} HCD_USB_DEVICE, *PHCD_USB_DEVICE;
/* A failed device is frozen: from the moment one of its marks is set,
 * under the controller lock, the device takes no further work until its
 * teardown - no command but the teardown's Stop Endpoint and Disable Slot
 * (XhciTolFrozenAdmits; any other refused before it is built, answered
 * 25), no configuration request but answered gone, nothing from the door,
 * no selective suspend, no doorbell. The marks are set only where that
 * handling applies. Read under the controller lock or by the thread. */
#define HCD_DEV_FROZEN(d)                                                  \
    ((d)->FailedAlone != 0 || (d)->AbortVerdict != 0 || (d)->CmdLeft != 0 || \
     (d)->AdmitRefused != 0)

/* A slab of staging's shared pool. State HCD_STAGE_SLAB_*, under the
 * staging lock. Pa is the slab's device address. */
typedef struct _HCD_STAGE_SLAB {
    PUCHAR Va;
    RDCU_DEVADDR Pa;
    ULONG State;
} HCD_STAGE_SLAB, *PHCD_STAGE_SLAB;
#define HCD_STAGE_SLAB_FREE     0UL
#define HCD_STAGE_SLAB_TD       1UL     /* a TD holds it                   */
#define HCD_STAGE_SLAB_RESERVE  2UL     /* a bulk pipe's reserve           */
/* A pipe's reserve: none, a page, or a slab. */
#define HCD_STAGE_RES_NONE      0UL
#define HCD_STAGE_RES_PAGE      1UL
#define HCD_STAGE_RES_SLAB      2UL
/* The test build's limit of the shared pool's slabs (RdcUsbQemuStagePool;
 * none when absent) and its window mappings failed (RdcUsbQemuStageFault
 * bits 15:8, 255 all of them), which staging's open reads (record 0047,
 * slice 8). */
#define HCD_STAGE_QEMU_POOL_NONE 0xFFFFFFFFUL
#define HCD_STAGE_QEMU_MAPFAIL(v) (((v) >> 8) & 0xFFUL)
/* The test build's switches of staging (RdcUsbQemuStageFault): bit 2, the
 * hold arms the injection of all ones without the proof as it takes its
 * record; bits 19:16, the state the hold keeps; and the hold's states. */
#define HCD_STAGE_QEMU_CONTAIN   0x00000004UL
#define HCD_STAGE_QEMU_HOLD(v)   (((v) >> 16) & 0xFUL)
#define HCD_STAGE_HOLD_NONE      0UL
#define HCD_STAGE_HOLD_WAITING   1UL
#define HCD_STAGE_HOLD_FILLING   2UL
#define HCD_STAGE_HOLD_READY     3UL
#define HCD_STAGE_HOLD_DRAINING  4UL
#define HCD_STAGE_HOLD_COPY      5UL
#define HCD_STAGE_HOLD_DPC       6UL
#define HCD_STAGE_HOLD_IDLE      0UL
#define HCD_STAGE_HOLD_HELD      1UL
#define HCD_STAGE_HOLD_SPENT     2UL

/* The DMA bytes of a private ring. A controller that prefetches past a
 * segment's end reads the driver's own memory for one page more
 * (XHCI_QK_RING_PAD). Pure. */
static __inline ULONG HcdIsoDeepBytes(ULONG trbs, ULONG pad)
{
    return ((trbs * XHCI_TRB_BYTES + RDCU_PAGE_SIZE - 1UL) &
            ~(RDCU_PAGE_SIZE - 1UL)) + (pad ? RDCU_PAGE_SIZE : 0UL);
}

/* Set up the arena before exposing its pipe. Work context. */
static __inline VOID HcdIsoSlotsInit(PHCD_ISO_ARENA arena, ULONG packets)
{
    ULONG i;

    arena->Free = packets;
    arena->Head = 0;
    for (i = 0; i < packets; i++) {
        arena->Slots[i].Next = (USHORT)(i + 1UL);
    }
    arena->Slots[packets - 1UL].Next = XHCI_ISO_SLOT_END;
    for (i = 0; i < HCD_ISO_DEEP_MOST_XFERS; i++) {
        arena->Records[i].Block.Signature = XHCI_ISO_INDEXED_SIGNATURE;
        arena->Records[i].Slots = arena->Slots;
        arena->Records[i].Head = XHCI_ISO_SLOT_END;
        arena->Records[i].CursorIndex = 0;
        arena->Records[i].CursorSlot = XHCI_ISO_SLOT_END;
        arena->Records[i].Block.SgElementCount = 0;
        arena->Records[i].Block.Reserved = 0;
    }
}

/* Reserve a chain in submission order before releasing the lock. The
 * caller has already checked PacketCount against the pipe's grant.
 * Controller lock held. */
static __inline VOID HcdIsoSlotsTakeLocked(PHCD_XFER x, ULONG count)
{
    PHCD_ISO_ARENA arena;
    PXHCI_ISO_INDEXED record;
    USHORT tail;
    ULONG i;

    arena = HCD_ISO_ARENA_OF(x->Pipe);
    record = HCD_ISO_RECORD(x);
    record->Head = tail = arena->Head;
    record->CursorIndex = 0;
    record->CursorSlot = record->Head;
#if defined(XHCI_HOST_TEST)
    record->CursorLinkReads = 0;
#endif
    for (i = 1; i < count; i++) {
        tail = arena->Slots[tail].Next;
    }
    record->Tail = tail;
    record->Block.NumberOfPackets = count;
    arena->Head = arena->Slots[tail].Next;
    arena->Slots[tail].Next = XHCI_ISO_SLOT_END;
    arena->Free -= count;
}

/* Called after packet status writeback and before giving the record to
 * another request. Cancellation can return any chain. Controller lock held. */
static __inline VOID HcdIsoSlotsGiveLocked(PHCD_XFER x)
{
    PHCD_ISO_ARENA arena;
    PXHCI_ISO_INDEXED record;

    arena = HCD_ISO_ARENA_OF(x->Pipe);
    record = HCD_ISO_RECORD(x);
    if (record->Head == XHCI_ISO_SLOT_END) {
        return;
    }
    arena->Slots[record->Tail].Next = arena->Head;
    arena->Head = record->Head;
    arena->Free += record->Block.NumberOfPackets;
    record->Head = XHCI_ISO_SLOT_END;
    record->CursorIndex = 0;
    record->CursorSlot = XHCI_ISO_SLOT_END;
}

#endif
