/*
 * xhci_adapt.h - the xHCI core's adapter to the host contract (design
 * record 0061): the table RdcuCoreXhci over the core's entries, the
 * handles a host of the contract is given, and the interim host names the
 * core asks for (scripts/rules/xhci-host-names.txt), each defined over the
 * contract's services. Linked only by a host of the contract; rdc-usb-
 * windows's bus driver defines the interim names itself and links none of
 * it (record 0061, section 2). Written new.
 *
 * Step 1 (record 0061, section 7): the controller object and its
 * register, the host parts of a device, a pipe and a transfer record with
 * the heads, the table with the create and the destroy (every other
 * member answering as refused), and the interim names of the record's
 * section 5, way 1, with the four that lay out the host parts.
 *
 * Step 2 (record 0061, section 6): a transfer's node on its pipe's
 * outstanding list, the submit, the cancel in both forms with its set, its
 * gate and its hardware part, the completion gate, the deferred entry
 * less the timers, and the transfer model's names (section 5, way 2).
 *
 * Step 3, its first part (record 0061, "Step 3 as built"): the start, the
 * interrupt's claim, the deferred entry with the event drain and the
 * logical timers, the work entry's pre-pass and enumeration, the stop, the
 * close and the release; the lifecycle's host steps (section 5, way 3) and
 * the features off that they reach (way 4); the timer table's lock on the
 * contract's (gap T1).
 *
 * Step 3, its second part (record 0061, "Step 3 as built: its second
 * part"): the power entries, the shutdown, the halt from the host's own
 * thread, the delivery's move, the hand-back to the firmware and the
 * snapshot; the rest of the host names (section 5, ways 3 and 4).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_ADAPT_H
#define XHCI_ADAPT_H

#include "xhci_core.h"
#include "rdcucore.h"
#include "rdcuxhc.h"

/* The controllers one image's adapter serves at once (record 0061,
 * section 3, the register). */
#define XHCI_ADAPT_MAX          16UL

/* The tick the timer table is opened with until a start gives the host's
 * (RDCU_START.TickMs): its lateness bins only (record 0034, section 4.7),
 * the bus driver's 16 ms. */
#define XHCI_ADAPT_TICK_MS      16UL

/* The milliseconds RDCU_STARTED states (record 0061, "Step 3 as built"):
 * the host's periodic deferred call, as the UHCI, OHCI and EHCI cores state
 * it, and the work entry's latest call after RDCU_WORK_IDLE, the bus
 * driver's controller thread's period (its HCD_POLL_MS). */
#define XHCI_ADAPT_DEFERRED_MS  10UL
#define XHCI_ADAPT_WORK_MS      100UL

/* A pipe's host part's signature in HCD_PIPE.Signature, the value rdc-usb-
 * windows's host writes ('PIPE'); the core does not read it. */
#define XHCI_ADAPT_PIPE_SIGNATURE 0x45504950UL

/*
 * A transfer's node (record 0061, section 6, the outstanding list): one
 * for each transfer the adapter accepts, allocated before the submit takes
 * the controller lock and freed after it lets the lock go, never under it.
 * Link is its place on its pipe's outstanding list, in the order of
 * acceptance, from the accepted submit until its callback has returned or
 * its transfer is held; Queue its place on the pipe's waiting or gated
 * list, or on the controller's list of the adapter's own ends; Seq the
 * pipe's number of its acceptance; State one of XHCI_ADAPT_N_*; Marked set
 * by a cancel that ended it while it waited or was gated; Status and Usbd
 * the adapter's own end of it; Done the owner's callback, kept from the
 * pass's ending step (HcdIoXferEnding) while the transfer names the
 * adapter's own in its place, so that the callback's copy leads back to
 * its node (design record 0067, the pairing). While the core owns the transfer, its
 * Core[XHCI_ADAPT_NODE_WORD] names the node. Controller lock.
 */
typedef struct _XHCI_ADAPT_NODE {
    LIST_ENTRY          Link;
    LIST_ENTRY          Queue;
    RDCU_XFER          *Xfer;
    struct _HCD_PIPE_HOST *Ph;
    ULONG               Seq;
    ULONG               State;
    ULONG               Marked;
    RDCU_STATUS         Status;
    LONG                Usbd;
    RDCU_XFER_DONE      Done;
    RDCU_XHCI_BOT_BYTES Bot; /* base transfers own their bounded snapshots here */
} XHCI_ADAPT_NODE, *PXHCI_ADAPT_NODE;

/* The word of RDCU_XFER.Core[] that names a transfer's node: the core uses
 * Core[1] to Core[6] and record 0038's helper Core[7]. */
#define XHCI_ADAPT_NODE_WORD    0

#define XHCI_ADAPT_N_WAITING    1UL     /* on the waiting list: no record yet */
#define XHCI_ADAPT_N_GATED      2UL     /* at the pipe's gate                 */
#define XHCI_ADAPT_N_RECORD     3UL     /* a record carries it                */
#define XHCI_ADAPT_N_ENDING     4UL     /* its end begun; its callback next   */
#define XHCI_ADAPT_N_ENDED      5UL     /* ended by the adapter, callback owed */
#define XHCI_ADAPT_N_FLUSHED    6UL     /* taken off the waiting list by a
                                         * drain (hcdWaitingFlush), its end
                                         * the drain's (hcdWaitingRefuse)    */

/*
 * The controller object (record 0061, section 3): the RDCU_CTL a host is
 * given is its address, so its first member is the head, whose Core is
 * &RdcuCoreXhci, set by the create before the handle is given out and not
 * changed until the destroy. Host is the host's own handle, which the core
 * keeps as XHCI_CORE.Host and passes to every service; Id is the identity
 * the create was given; Core the core's state; Entry the register's entry
 * the object holds. Context: any, read; written by the create and the
 * destroy alone.
 *
 * Step 2's words, each under the controller lock: GateRunning and GateOwed,
 * the completion gate (record 0061, section 6); InDeferredDrain, set
 * through event drain and staging and cleared before gate admission
 * for serialized entries (AtOnce read once per entry, record 0090);
 * Ended, the nodes the adapter ended itself, their
 * callbacks owed to the next pass inside the gate; HwOwed, the pipes whose
 * request-form cancel owes its hardware part to the work entry. StopWork,
 * set by the stop for its own work context (step 3), lets HcdIoDeferred
 * run the gate there; otherwise it asks a deferred run, so that a callback
 * runs in deferred context alone (rdcuhost.h, the completion callback). That
 * is the model of a host that does not state RDCU_CAP_PASS_AT_ONCE; with it
 * a pass runs at once inside a counted completion pass of the work context
 * that asked it (record 0067).
 *
 * Step 3's (record 0061, its section 7, "Step 3 as built"): IrqMode, the
 * start's RDCU_IRQ_*; Common, CommonPa and CommonBytes, the controller
 * block the start allocates, the enumeration's scratch being the
 * core's own ScratchVa; Mapped, the start's register window given, until the release
 * (HcdCtlWindowsMapped); Started, from a start that answered RDCU_OK to its
 * stop (HcdCtlStarted); Gone, the stop's gone or the cancel word's
 * RDCU_CANCEL_GONE (HcdCtlPresent), set under the controller lock with the
 * core's RemovedLatch, which withholds its doorbells (xhciAdaptGoneLocked;
 * design record 0070, section 5), and cleared by the start. StopWork is set by the stop and kept to
 * the release's end, both the stop order's work context. Written by the
 * start, the stop and the release alone, which the host never runs beside
 * each other or beside the work entry; read anywhere.
 */
typedef struct _XHCI_ADAPT_CTL {
    RDCU_CTL_HEAD       Head;
    RDCU_HOST          *Host;
    PXHCI_CORE          Core;
    RDCU_PCI_ID         Id;
    ULONG               Entry;
    RDCU_U32            CtlBytes;   /* step 4: the bytes the last
                                     * RdcuDevControl brought into the
                                     * scratch, 0 unless it was an IN
                                     * that the device took; work      */
    ULONG               GateRunning;
    ULONG               GateOwed;
    ULONG               InDeferredDrain;
    LIST_ENTRY          Ended;
    LIST_ENTRY          HwOwed;
    ULONG               StopWork;
    RDCU_U32            IrqMode;
    PVOID               Common;
    RDCU_DEVADDR        CommonPa;
    ULONG               CommonBytes;
    ULONG               Mapped;
    ULONG               Started;
    ULONG               Gone;
    /* Step 3's second part (record 0061, "Step 3 as built: its second
     * part"): Suspended, from a suspend that answered RDCU_OK to the
     * resume (HcdCtlPowered 0 meanwhile); HaltKept, exchanged to 1 by the
     * first RdcuCtlHalt that did not see the halt, which alone tells the
     * host RdcuSvcDmaKeep; PciCommand and PciCommandValid, the start's
     * RDCU_START.PciCommand kept for the hand-back; BiosOwed, set by a start
     * whose take-over found the USB Legacy Support capability, BiosCap
     * then its offset and BiosOpOffset the operational registers' offset
     * that start decoded, kept until the hand-back that relinquishes it;
     * BiosNone, set by a start that answered RDCU_OK with no capability
     * found, cleared by the next start; BiosOutcome, the hand-back's
     * RDCU_BIOS_*, kept until the next start; HostPolled, set by the
     * host's move of the delivery to polling (RdcuCtlDelivery with
     * RDCU_IRQ_NONE) and cleared by its move back and by a start. Written
     * by the start and the power, delivery, halt and hand-back entries,
     * which the host never runs beside each other but the halt, whose
     * word is HaltKept alone (rdcuhost.h); read anywhere. */
    ULONG               Suspended;
    volatile ULONG      HostPolled;
    volatile RDCU_U32   HaltKept;
    RDCU_U32            PciCommand;
    RDCU_U32            PciCommandValid;
    ULONG               BiosOwed;
    ULONG               BiosCap;
    ULONG               BiosOpOffset;
    ULONG               BiosNone;
    RDCU_U32            BiosOutcome;
    /* Design record 0073 (the firmware's record given by the host),
     * appended: BiosTaken, set by the start that took a firmware record
     * (RDCU_START.Firmware), whatever it held, so that no second record is
     * taken; BiosGiven, the record's Owed, the firmware's debt kept apart
     * from the offsets a start's decode sets (BiosOwed, BiosCap,
     * BiosOpOffset), cleared only with BiosOwed when the hand-back
     * relinquishes the controller; BiosCmdGiven, set where the record's
     * PCI Command value was taken into PciCommand, after which no start
     * copies RDCU_START.PciCommand; StartSeen, set by every start past its
     * own checks, which RdcuCtlBiosRecord asks for. Written by the start
     * and the hand-back alone, never cleared but BiosGiven; read by
     * RdcuCtlBiosRecord, which the host never runs beside them. */
    ULONG               BiosTaken;
    ULONG               BiosGiven;
    ULONG               BiosCmdGiven;
    ULONG               StartSeen;
    ULONG               StartUnreleased; /* includes failed admitted starts */
    /* Design record 0067 (the completion pass in the asking context):
     * AtOnce, the start's RDCU_CAP_PASS_AT_ONCE, written by the start
     * alone; under the controller lock, Passes, the completion passes
     * running at once; TellBusy, a kept notice or the kept queue's end
     * running, alone; TellOwed, a notice asked while passes ran, made by
     * the next deferred run; PassOwed, a pass asked while a notice ran or
     * was owed, made by the deferred run after it; Closed, set by the close
 * under the lock, read under it with each kick these words ask, so that
 * none is asked once the close has returned; and Submitting, the
     * submits and request cancels running, changed by RdcuSvcAtomicAdd
     * alone, so that a pass asked inside one of them asks a deferred run
     * instead. */
    ULONG               AtOnce;
    ULONG               Passes;
    ULONG               TellBusy;
    ULONG               TellOwed;
    ULONG               PassOwed;
    ULONG               Closed;
    volatile RDCU_U32   Submitting;
    /* Design record 0071, section 3.1: the start's RDCU_START.Caps,
     * written by the start alone, read by the presentation (whether the
     * host selects its devices' configurations, RDCU_CAP_SELECTS_CONFIG). */
    RDCU_U32            StartCaps;
    /* Design record 0075: RootPortsAtStart, cleared by each start before it
     * asks the start's settings (HcdCtlStartSettings) and set there by a
     * host without the xHCI part's root hub (xhci_adapt_off.c), so that
     * the start then takes the root hub as started and marks every root
     * port; a host of the part, which defines its own settings and starts
     * its root hub through HcdEnumAttach, leaves it clear. Written by the
     * start alone. */
    ULONG               RootPortsAtStart;
    /* Record 0114: the host never sets PortPdoRemoved; written by the start. */
    ULONG               RemovalNotSignalled;
} XHCI_ADAPT_CTL, *PXHCI_ADAPT_CTL;

/*
 * A transfer record's host part (xhci_rec.h, HCD_XFER.Host): an
 * isochronous pipe's packet lists for the record, as rdc-usb-windows's
 * host part has them (record 0047, slice 2); NULL on every other record.
 * Set when the pipe is laid out and never moved.
 */
struct _HCD_XFER_HOST {
    RDCU_ISO_PACKET    *IsoPackets;
    PULONG              IsoUsbd;
};
typedef struct _HCD_XFER_HOST HCD_XFER_HOST, *PHCD_XFER_HOST;

/*
 * A pipe's host part (xhci_rec.h, HCD_PIPE.Host): the RDCU_PIPE a host is
 * given is its address, so its first member is the head, whose Ctl is the
 * pipe's controller's RDCU_CTL; Pipe the core's record. Laid out after the
 * pipe's records' host parts and set before the pipe is used.
 *
 * Step 2's (record 0061, section 6), under the controller lock: Waiting,
 * the nodes no record carries yet, in order; Outstanding, every node of the
 * pipe in the order of acceptance; Gated, the nodes accepted while the gate
 * is closed; NextSeq, the number the next accepted transfer takes, and so a
 * cancel's cutoff; Gate, the cancels whose hardware part has not ended;
 * HwCount, the request-form cancels whose hardware part the work entry
 * owes, Owed the pipe's place on the controller's list of them while
 * OwedLinked; Users, the cancels whose hardware part or wait runs outside
 * the lock; Left, set whenever a node leaves the outstanding list. While a
 * node is listed, a hardware part is owed or Users is not zero, the pipe
 * reports a transfer waiting (HcdPipeWaiting), so the core's wait before a
 * pipe is freed (HcdIoWaitPipe) waits for them.
 */
struct _HCD_PIPE_HOST {
    RDCU_OBJ_HEAD       Head;
    PHCD_PIPE           Pipe;
    LIST_ENTRY          Waiting;
    LIST_ENTRY          Outstanding;
    LIST_ENTRY          Gated;
    LIST_ENTRY          Owed;
    ULONG               NextSeq;
    ULONG               Gate;
    ULONG               HwCount;
    ULONG               OwedLinked;
    ULONG               Users;
    RDCU_EVENT          Left;
    /* Design record 0071, section 3.2: Opened, the contract's open of the
     * record, set by RdcuPipeOpen and cleared by RdcuPipeClose, a select
     * or a reset of the device, read by the open alone (work, the
     * controller's work sequence); KeptSeen, counted under the controller
     * lock each time the work form's wait finds a transfer of the pipe
     * kept, so that a close tells RDCU_E_KEPT. */
    ULONG               Opened;
    ULONG               KeptSeen;
    /* Record 0123: Fenced, under the controller lock, from the start of a
     * streams open until the endpoint is an ordinary one again, when the
     * pipe itself takes no transfer; Declaration, what the open was given,
     * compared at a port reset's Restore (work). */
    ULONG               Fenced;
    RDCU_U32            Declaration;
    /* Design record 0122: the pipe's own transfer node, taken at its open
     * with the pipe, so that a pipe with one transfer out at a time takes
     * no memory to submit; SpareBusy claimed by an exchange. */
    XHCI_ADAPT_NODE     Spare;
    volatile RDCU_U32   SpareBusy;
};
typedef struct _HCD_PIPE_HOST HCD_PIPE_HOST, *PHCD_PIPE_HOST;

/*
 * A device's host part (xhci_rec.h, HCD_USB_DEVICE.Host), laid out after
 * the record by the core: the RDCU_DEV a host is given is its address, so
 * its first member is the head, whose Ctl is the device's controller's
 * RDCU_CTL; Dev the core's record. After it, the host parts of the default
 * pipe's records and the default pipe's own (XHCI_ADAPT_EP0_HOSTS). Set by
 * HcdIoPipeInitEp0 before the record is published.
 *
 * Step 4's (record 0061, "Step 4 as built"), each written by the
 * presentation upcalls in work context before the host is told and read
 * by RdcuDevInfo in any context: Absent, set as the absence notice begins
 * (HcdDevicePdoGone) and cleared by a presentation; Generation, a number
 * given at each presentation, never 0, which a presentation the host took
 * also gives the record's PdoGroup (step 5); Serial and SerialLength, the serial number's
 * string descriptor made again from the core's serial id at the
 * presentation, 0 bytes for none.
 */
#define XHCI_ADAPT_SERIAL_BYTES (2UL + 2UL * XHCI_SERIAL_ID_CHARS)

struct _HCD_DEVICE_HOST {
    RDCU_OBJ_HEAD       Head;
    PHCD_USB_DEVICE     Dev;
    volatile ULONG      Absent;
    ULONG               Generation;
    ULONG               SerialLength;
    UCHAR               Serial[XHCI_ADAPT_SERIAL_BYTES];
    /* Design record 0071, section 3, each the adapter's, written on the
     * controller's work sequence: Unsettled, a device whose last
     * selection failed after a change, and UnsettledIf, one bit for each
     * interface whose last select did (3.0), both cleared by a selection
     * of the device or a port reset that succeeds; Reset, a reset of the
     * device running (RdcuDevReset to its return), and Gate, its gate
     * (XHCI_ADAPT_GATE_*), read by the submit and the cancels in any
     * context; AbsentTold and AbsentTicket, the absence the adapter told
     * the host inside a reset or a cycle with its ticket, which the
     * teardown's HcdDevicePdoGone answers once (3.5, question 1454);
     * Calls, the device layer's calls running, nested in a reset's
     * upcalls; Usbd, the USBD status of the last outermost one (3.6;
     * RdcuXhciDevUsbd); ResRec, ResAlt and ResIf, for each DCI, the record
     * a selection of the adapter made there with the interface and the
     * alternate its pair named, valid while dev->Pipes holds that record
     * (3.2); Reopen, the DCIs open at a port reset's Begin. */
    ULONG               Unsettled;
    ULONG               UnsettledIf;
    ULONG               Reset;
    volatile ULONG      Gate;
    ULONG               AbsentTold;
    ULONG               AbsentTicket;
    ULONG               Calls;
    RDCU_U32            Usbd;
    ULONG               Reopen;
    struct _HCD_PIPE   *ResRec[32];
    UCHAR               ResAlt[32];
    UCHAR               ResIf[32];
};

/* HCD_DEVICE_HOST.Gate: open, a reset's Begin (the host's cancels and
 * closes pass), the core's port reset (nothing passes), its Restore (the
 * host's selects, opens and control transfers pass). End lifts it. */
#define XHCI_ADAPT_GATE_OPEN    0UL
#define XHCI_ADAPT_GATE_BEGIN   1UL
#define XHCI_ADAPT_GATE_CORE    2UL
#define XHCI_ADAPT_GATE_RESTORE 3UL
typedef struct _HCD_DEVICE_HOST HCD_DEVICE_HOST, *PHCD_DEVICE_HOST;

#define XHCI_ADAPT_EP0_HOSTS(dev) \
    ((PHCD_XFER_HOST)((PHCD_DEVICE_HOST)((dev) + 1) + 1))

/* An isochronous record's packet lists: the largest request a pipe takes
 * (XHCI_XFER_MAX_ISO_PAGE_PACKETS) in the contract's packets and in USBD
 * statuses, one pair a record after the pipe's host parts. */
#define XHCI_ADAPT_ISO_LIST_BYTES \
    ((ULONG)(XHCI_XFER_MAX_ISO_PAGE_PACKETS * \
             (sizeof(RDCU_ISO_PACKET) + sizeof(ULONG))))

/*
 * The controller object of the host handle the core passes as its
 * struct _HCD_CONTROLLER * (XHCI_CORE.Host), found by the register; NULL
 * when none is live for it (a call after the destroy: the core's error).
 * Context: any; no lock.
 */
PXHCI_ADAPT_CTL XhciAdaptFind(const void *host);

/*
 * Step 4, the device layer's members (record 0061, section 4; "Step 4 as
 * built"), in xhci_adapt_dev.c: RdcuDevControl, RdcuDevControlData,
 * RdcuDevInfo and RdcuDevPipe0 for the table, each with the context and
 * the answers of the entry it is named after (rdcuhost.h).
 */
RDCU_U32 XhciAdaptDevControl(RDCU_DEV *dev, const RDCU_U8 *setup,
                             RDCU_U32 length, RDCU_U32 policy,
                             RDCU_U32 *bytes);
RDCU_U32 XhciAdaptDevControlData(RDCU_DEV *dev, void *buffer, RDCU_U32 max);
RDCU_STATUS XhciAdaptDevInfo(RDCU_DEV *dev, RDCU_DEV_INFO *info);
RDCU_PIPE *XhciAdaptDevPipe0(RDCU_DEV *dev);

/* The limits RdcuDevInfo states (P9) and the submit holds a transfer to:
 * the largest transfer and page list, 2 MiB, the bus driver's largest
 * command size (XHCI_XPOL_MAX_KB); the largest data stage of a control
 * transfer, wLength's range. */
#define XHCI_ADAPT_MAX_TRANSFER (XHCI_XPOL_MAX_KB * 1024UL)
#define XHCI_ADAPT_MAX_CONTROL  0xFFFFUL

/* The submit's refusal of a transfer past those limits: RDCU_E_PARAM, or
 * RDCU_OK. Context: any. */
static __inline RDCU_STATUS XhciAdaptXferLimits(PHCD_PIPE pipe, const RDCU_XFER *xfer)
{
    if (xfer->Length > (RDCU_SIZE)XHCI_ADAPT_MAX_TRANSFER) {
        return RDCU_E_PARAM;
    }
    /* A page list: its offset inside the first page, the bytes it covers
     * from there within SgMax, and enough pages listed for them. Length is
     * bounded above, so no sum here overflows. */
    if (xfer->Pages != RDCU_NULL &&
        (xfer->PageOffset >= RDCU_PAGE_SIZE ||
         (RDCU_SIZE)xfer->PageOffset + xfer->Length >
             (RDCU_SIZE)XHCI_ADAPT_MAX_TRANSFER ||
         ((RDCU_SIZE)xfer->PageOffset + xfer->Length + RDCU_PAGE_SIZE - 1) /
                 RDCU_PAGE_SIZE >
             (RDCU_SIZE)xfer->PageCount)) {
        return RDCU_E_PARAM;
    }
    if (pipe->TransferType == XHCI_PIPE_XFER_CONTROL &&
        xfer->Length > (RDCU_SIZE)XHCI_ADAPT_MAX_CONTROL) {
        return RDCU_E_PARAM;
    }
    /* An isochronous transfer (design record 0063, step 2x): a policy the
     * contract lists, a packet list, and no more packets than the pipe's
     * MaxPackets (RdcuPipeIsoInfo), refused before the transfer is
     * accepted, so that no ownership is kept and no callback runs; the
     * core's admission (hcdIsoAdmit) keeps its own check behind it. */
    if (pipe->TransferType == XHCI_PIPE_XFER_ISOCH &&
        ((xfer->StartPolicy != RDCU_ISO_ASAP &&
          xfer->StartPolicy != RDCU_ISO_AT_FRAME) ||
         xfer->Packets == RDCU_NULL || xfer->PacketCount == 0 ||
         xfer->PacketCount > pipe->IsoMaxPackets)) {
        return RDCU_E_PARAM;
    }
    return RDCU_OK;
}

/* The device's presentation about to be asked (HcdDevicePdoCreate) and its
 * absence notice about to begin (HcdDevicePdoGone): step 4's words of its
 * host part. Context: work. */
VOID XhciAdaptDevPresenting(PHCD_USB_DEVICE dev);
VOID XhciAdaptDevAbsenting(PHCD_USB_DEVICE dev);

/*
 * Design record 0071, section 3, in xhci_adapt_dev.c: the device layer's
 * RdcuPipeOpen, RdcuPipeClose, RdcuDevSelectAlt, RdcuPipeReset,
 * RdcuDevReset and RdcuDevSelectConfig for the table, each with the
 * context and the answers of the entry it is named after (rdcuhost.h) and
 * of the record's section 3.
 */
RDCU_STATUS XhciAdaptPipeOpen(RDCU_DEV *dev, const RDCU_U8 *endpoint,
                              RDCU_PIPE **pipe);
RDCU_STATUS XhciAdaptPipeClose(RDCU_PIPE *pipe);
RDCU_STATUS XhciAdaptDevSelectAltSource(RDCU_DEV *dev, RDCU_U32 number,
                                      RDCU_U32 alternate,
                                      const RDCU_XHCI_CFG_OP *op,
                                      const RDCU_XHCI_CFG_PREP *prep);
RDCU_STATUS XhciAdaptDevSelectAlt(RDCU_DEV *dev, RDCU_U32 interface_number,
                                  RDCU_U32 alternate);
RDCU_STATUS XhciAdaptPipeReset(RDCU_PIPE *pipe);
/* RdcuPipeStreamsQuery, Open and Close (rdcuhost.h, 0.49; record 0123).
 * Context: work. */
RDCU_STATUS XhciAdaptStreamsQuery(RDCU_PIPE *pipe, RDCU_U32 *count,
                                  RDCU_U32 *answer);
RDCU_STATUS XhciAdaptStreamsOpen(RDCU_PIPE *pipe, RDCU_U32 count,
                                 RDCU_U32 declaration, RDCU_PIPE **streams,
                                 RDCU_U32 *answer);
RDCU_STATUS XhciAdaptStreamsClose(RDCU_PIPE *pipe);
RDCU_STATUS XhciAdaptDevReset(RDCU_DEV *dev, RDCU_U32 kind);
RDCU_STATUS XhciAdaptDevSelectConfig(RDCU_DEV *dev, const RDCU_U8 *config,
                                     RDCU_U32 length, const RDCU_U8 *select,
                                     RDCU_U32 count);

/*
 * The presentation's configuration (record 0071, section 3.1): for a host
 * whose start did not state RDCU_CAP_SELECTS_CONFIG, the device's
 * enumerated configuration selected with every interface at alternate 0
 * (XhciAdaptDevSelectConfig), a hub excepted, which the core configures
 * itself; RDCU_OK for a host that selects, or a hub. Called by
 * HcdDevicePdoCreate after XhciAdaptDevPresenting and before the host is
 * told; any other answer presents nothing. Context: work.
 */
RDCU_STATUS XhciAdaptDevConfigure(PHCD_USB_DEVICE dev);

/*
 * The work form of the cancel on a pipe (RdcuXferCancel's core part, in
 * xhci_adapt.c), for RdcuPipeClose: RDCU_OK, RDCU_E_CANCELLED when the
 * cancel word ended its wait, RDCU_E_KEPT when the wait found a transfer
 * of the pipe kept. Context: work; no lock held. May wait.
 */
RDCU_STATUS XhciAdaptPipeDrain(RDCU_PIPE *pipe);

#endif /* XHCI_ADAPT_H */
