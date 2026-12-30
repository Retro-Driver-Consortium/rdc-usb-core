/*
 * rdcuhost.h - the host contract of rdc-usb-core, first form (design
 * record 0006, "Adopted for the work, open to the maintainers" and "What
 * must be fixed before the executor move").
 *
 * UNSTABLE: version 0.x. Record 0006 is a proposed draft; this first form
 * is adopted for the work, so that the move of the xHCI executor out of
 * rdc-usb-windows's src/wdm can be done against real declarations. None of
 * it is a maintainers' decision unless a comment quotes one, and any of it
 * may change between drafts without counting as a change of the contract
 * (record 0006, "How the contract is versioned and changed"). The signature
 * details this header had to choose are listed in record 0006, "The
 * header's first form".
 *
 * What it holds:
 *   - the types that cross the boundary (principle 6: handles, pointers and
 *     sizes pointer-sized; device addresses, register values, settings,
 *     clock words, reason codes and the pending word 32 bits);
 *   - the services a core asks of its host, prefixed RdcuSvc: each is
 *     defined by the host and bound at link time (principle 1), the
 *     upcalls of G15 among them;
 *   - the entries a host calls into a core, prefixed Rdcu without Svc:
 *     since 0.10 each is defined once, by the front in src/common, which
 *     serves the entries of a controller, device or pipe through the
 *     table of the core that made it (rdcucore.h; record 0057, section
 *     4). The controller, device and pipe entries are defined by the
 *     front, src/common/rdcufront.c (record 0056's step 5a); no core
 *     fills a table yet. The log entries are defined in
 *     src/common/usblogx.c.
 *
 * This file includes no header at all: nothing under src/ reaches an
 * operating system's header (AGENTS.md), and a host file may include its
 * kit's headers, the shared layer's usbnt.h and this file together: every
 * name here is RDCU_ or Rdcu, so none clashes with a kit's ULONG or the
 * Os* spellings usbhsvc.h keeps. Record 0008's interim seam (usbos.h) and
 * this contract converged by design record 0056, whose step 11 ended the
 * seam.
 *
 * The words of contexts (record 0006, "The context vocabulary"):
 *   any        every context below, the interrupt entry included, with
 *              interrupts masked or not; never waits, never takes the
 *              controller lock.
 *   interrupt  inside RdcuCtlInterrupt (or a function RdcuSvcIrqSync runs);
 *              never waits, takes no lock.
 *   deferred   inside RdcuCtlDeferred, a completion callback or a timer's
 *              callback; never nested in itself for one controller; never
 *              waits; may take the controller lock.
 *   work       inside RdcuCtlWork or a start, stop or power entry; the one
 *              context where RdcuSvcSleep and RdcuSvcEventWait may give up
 *              the processor; never nested in itself, and no two work
 *              entries of one controller run at once: the host runs no work
 *              entry during suspend, resume, stop or recovery (decided, G4;
 *              maintainers: "The host guarantees it").
 *   request    (0.18; record 0065, question 1360) a path of the host's own,
 *              inside no entry of the controller, that never waits, holds
 *              no lock of the contract and runs where no deferred or work
 *              entry of the controller can run on its processor until it
 *              returns (rdc-usb-windows: a URB's dispatch or an IRP's
 *              cancel routine raised to DISPATCH_LEVEL). It counts as
 *              deferred context for RdcuXferSubmit, RdcuXferCancelRequest
 *              and RdcuXferCancelOne alone, and may make them beside a
 *              deferred or work entry of the controller on another
 *              processor and beside other request paths, as a work entry
 *              makes them beside a deferred run; the cores take the
 *              controller lock for what these three touch. It is no
 *              context for any other entry or service.
 *   test producer (0.36; rdcuxhc.h) a nonwaiting host path outside
 *              controller entries. Only the test feed uses it. Only
 *              the test leaf and work wake services are available to
 *              the producer. A delay between completed calls
 *              does not turn this path into work context.
 * "lock held" and "lock not held" name the controller lock. "wait
 * degrades": a work function is also correct where the host has no thread
 * (its waits stall and run the deferred entry within the call's budget,
 * and park the work entry on its own stack beyond it; record 0007).
 *
 * The lock order (record 0006, "The lock hierarchy"): the serial hold
 * (outermost, work only, no wait inside it), then the controller lock,
 * then the poll lock or the staging lock (never both, never the reverse),
 * then the timer lock (innermost: taken alone or inside any of the three,
 * nothing taken inside it; 0.13, record 0061, gap T1). The xHCI test leaf
 * can be taken alone or inside the controller, poll or staging lock in that
 * order, and is never nested with the timer lock in either direction. No
 * shared lock:
 * per-controller state and locks (choice 4 (b), adopted for the work). No lock is held at a wait, and no completion callback
 * runs under any of them.
 *
 * C89, ASCII. Builds with MSVC 6.0 (with the NT 4.0 DDK or the Windows 2000
 * DDK), WDK 7.1 for amd64 and Open Watcom 2 (tests/compile,
 * build-contract.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUHOST_H
#define RDCUHOST_H

/* ------------------------------------------------------------------ */
/* The version                                                        */
/* ------------------------------------------------------------------ */

/* Major and minor (record 0006, "How the contract is versioned and
   changed"). 0.x: unstable until record 0006 is agreed. A host states the
   version it implements in RDCU_START.Version; a core answers its own from
   RdcuCoreVersion. */
#define RDCU_CONTRACT_MAJOR     0UL
#define RDCU_CONTRACT_MINOR     51UL    /* 0.2: RdcuSvcBusMasterOff, RdcuCtlHalt (record 0018); 0.3: RdcuSvcAtomicAdd one step (record 0025); 0.4: RdcuSvcXferKept, RdcuSvcKeptDone, RDCU_E_KEPT (record 0038); 0.5: RdcuSvcCtlStep, the failed start's handshake (record 0039); 0.6: RDCU_XFER_ZERO_PACKET, and the cancel's guarantees, the callback's argument and DevAddr outside retention stated (record 0045); 0.7: the connection manager's part, rdcutbt.h (record 0051); 0.8: RDCU_E_NOBW, RDCU_E_LOST, RdcuSvcClockMs's bound on an elapsed time, the settings table's version 3 (record 0057, step 4a); RdcuCtlDelivery, the poll path's call of RdcuCtlInterrupt, RdcuCtlResume's answers, RdcuCtlBiosReturn with RDCU_BIOS_* and RDCU_START's PciCommand (record 0057, step 4b); 0.9: the log's text ring and export, RdcuLogSetup, RdcuLogPut, RdcuLogExport, RdcuLogClear and RdcuLogRead's form (record 0037, step 1); 0.10: RdcuCtlCreate given the identity, RDCU_PCI_CLASS_*, the cores' tables RDCU_CORE and the image's RdcuCoreList, and the handles' head (record 0057, step 4c); 0.11: the device layer, RdcuDevInfo with RDCU_DEV_INFO and RDCU_SPEED_*, RdcuPipeOpen, RdcuPipeClose, RdcuDevSelectAlt, RdcuPipeReset, RdcuDevReset with RDCU_RESET_* and its three upcalls, RdcuDevPipe0 and a client's control transfer through RdcuXferSubmit (record 0057, step 4d); 0.12: PCI Express hot plug done by the driver, rdcutbt.h's RDCU_PCIHP part, RdcuSvcPciWriteAt, and RdcuSvcPciReadAt's reach for a grant (record 0059, step 2); 0.13: the timer lock, RdcuSvcTimerLock and RdcuSvcTimerUnlock, innermost (record 0061, gap T1); 0.14: RdcuDevSelectAlt and RdcuDevReset on the controller's work sequence, a select's reservations taken by RdcuPipeOpen, a cycle's port reset made by the work entry, a port reset whose device did not come back dropped (record 0056, step 7's rest); 0.15: the log's controller sections, the cores' parts of the export, RDCU_LOG_CORE_* and RDCU_LOG_IDENT_NONE, RdcuLogExport and RdcuLogClear restated (record 0060, step 2a); 0.16: the isochronous slice, RdcuCtlFrame with RDCU_FRAME, RdcuPipeIsoInfo with RDCU_ISO_INFO, RDCU_E_FRAME, an explicit start frame's window and late packets, StartFrame written back (record 0063, step 1); 0.17: the connection manager's view, RdcuTbtView, and its settings table's version 2 with RDCU_TBT_SET_PCIE_TUNNEL, rdcutbt.h (record 0064); 0.18: RdcuXferCancelOne, the request path counted as deferred context for the submit and the cancels that mark, RDCU_PRESENT_DEFERRED, RdcuSvcDevDormantAll ending the host's hold of the handles, and the xHCI part, rdcuxhc.h (record 0065); 0.19: RDCU_DEV_INFO's HubMtt and TtPort, a hub's multiple-TT setting and a device's transaction translator (record 0066); 0.20: RDCU_CAP_PASS_AT_ONCE, a completion pass at once in the context that asked it, callbacks in that work context, beside or inside one another, never inside a submit or a request cancel's call chain (record 0067); 0.21: the dormant keep restated, every device still presented told absent after it, the host answering 0 for one it kept (record 0065, question 1414); 0.22: the xHCI part's hold of a device around the core's own function release, HcdCfgReleaseEnter and HcdCfgReleaseLeave, services of its list (a) (record 0065, section 14); 0.23: RdcuDevSelectConfig and RDCU_CAP_SELECTS_CONFIG, RDCU_DEV_INFO's Config until the next selection, RdcuPipeOpen taking an endpoint a selection reserved, and a port reset that keeps the pipes' endpoints for a core that states it (record 0071); 0.24: the snapshot's image, RDCU_SNAP*, and the shared layer's counters, RDCU_CTLC_*, RdcuCtlSnapshot restated, the log's kinds RDCU_LOG_KIND_CTL_COUNTERS and RDCU_LOG_KIND_HOST_STATE, RdcuLogExport and RdcuLogClear restated for the UHCI, OHCI and EHCI cores (record 0072); 0.25: the firmware's record given by the host, RDCU_BIOS_RECORD, RdcuCtlBiosRecord and RDCU_START's Firmware, and RdcuCtlBiosReturn restated (record 0073); 0.26: the xHCI poll settings input, tick policy and application reports, and connected delivery interval (record 0076); 0.27: RdcuSvcClockUnits, RdcuSvcRetryFacts and the retry burst part entries, Setup/StatusLocked in step 1 and ResumeAdmitLocked/ResumeCommitLocked in step 4, all at this minor before integration (record 0078); 0.28: Bulk-Only request-idle service, portable values and sleep class, and bounded transfer snapshots (record 0079); 0.29: shared clock accumulator (record 0082, E1); 0.30: the xHCI readers' stream milestone and synchronous log sink/host publication services (record 0082, Q1/Q4);
                                     0.31: xHCI staging map permission and observation, staging options, lifecycle snapshot and test-flavour invalidation gap (record 0081, steps 1 and 2);
                                     0.32: xHCI configuration queue, request-context entries, embedded queue links, host arbitration and completion (record 0080);
                                     0.33: the mode-4 helpers and watchdog with the live predicate (record 0082, M1 and M2);
                                     0.34: xHCI selective suspend configuration, host facts, actions and receipts, and HcdSuspDelay (record 0083);
                                     0.35: RdcuSvcDevClientState and RDCU_DEV_CLIENT_* (record 0082, R1);
                                     0.36: the xHCI test producer, injection entries, independent leaf and bounded delivery and rendezvous wait services (record 0082, T1-T4);
                                     0.37: RDCU_E_PCI_UNCOUNTED for an uncounted PCI write (record 0086);
                                     0.38: RdcuXferCancel reports xHCI hardware abort failure without a drain wait (record 0095);
                                     0.39: RdcuXhciPswBind and its callback phases (record 0107);
                                     0.40: RDCU_CAP_XHCI_RESTORE_BME, the xHCI start's Bus Master Enable set by the core on the host's grant (record 0108);
                                     0.41: RdcuCtlStop quiesces a present controller's interrupt source, RdcuCtlDelivery to RDCU_IRQ_NONE accepted for a failed or stopped present controller and answering RDCU_OK only with source masks proven, UHCI declining after NONE, and the UHCI, OHCI and EHCI interrupt watchdog in RdcuCtlWork with RdcuSvcDeliveryPolled, and RDCU_CAP_INTX_OWNED granting the UHCI, OHCI and EHCI cores the PCI Command Interrupt Disable bit as a second mask (record 0109);
                                     0.42: UHCI and OHCI RdcuCtlSuspend and RdcuCtlResume (record 0110);
                                     0.43: RdcuCtlDmaNeed and RDCU_CAP_DMA_ZEROED (record 0116),
                                     queued bulk and interrupt pipes (record 0117);
                                     0.44: wide xHCI isochronous pipes and settings table version 4 (record 0063, A5);
                                     0.45: per-pipe isochronous queue grants and settings table version 5 (record 0063, section 15);
                                     0.46: EHCI deep isochronous queue limits (record 0063, section 16);
                                     0.47: xHCI packet alignment and endpoint doorbell read-back settings (record 0121);
                                     0.48: RdcuPciHpClaim, the button's stop asked of a function the host drives and did not start (record 0059);
                                     0.49: RdcuPipeStreamsQuery, RdcuPipeStreamsOpen and RdcuPipeStreamsClose (record 0123);
                                     0.50: RdcuPciHpStopRefused and RDCU_PCIHP_EV_KEPT, a host refusing a stop and the slot kept powered (record 0124);
                                     0.51: RDCU_DEV_INFO's Address, the device's address on its bus, to be shown (record 0127);
                                     0.51: RdcUsbIsoBeforeInterrupt, settings table version 7 (record 0129) */
#define RDCU_CONTRACT_VERSION   ((RDCU_CONTRACT_MAJOR << 16) | RDCU_CONTRACT_MINOR)
#define RDCU_CONTRACT_UNSTABLE  1

/* ------------------------------------------------------------------ */
/* The types                                                          */
/* ------------------------------------------------------------------ */

/* Fixed widths. long is 32 bits on the four toolchains (amd64 Windows is
   LLP64); where long is 64 bits (an LP64 build host), int is taken. */
#if defined(_WIN64)
typedef unsigned long       RDCU_U32;
typedef long                RDCU_I32;
typedef unsigned __int64    RDCU_UPTR;
#elif defined(__LP64__) || defined(_LP64)
typedef unsigned int        RDCU_U32;
typedef int                 RDCU_I32;
typedef unsigned long       RDCU_UPTR;
#else
typedef unsigned long       RDCU_U32;
typedef long                RDCU_I32;
typedef unsigned long       RDCU_UPTR;
#endif
typedef unsigned char       RDCU_U8;
typedef unsigned short      RDCU_U16;

typedef RDCU_UPTR           RDCU_SIZE;      /* a size or count of bytes in memory */
typedef RDCU_U32            RDCU_DEVADDR;   /* a device (DMA) address, below 4 GB */
typedef RDCU_U32            RDCU_BOOL;      /* 0 false, any other value true */
typedef RDCU_I32            RDCU_STATUS;    /* RDCU_OK or RDCU_E_* */
typedef RDCU_UPTR           RDCU_TOKEN;     /* what a lock returns to its unlock */

#define RDCU_TRUE           1UL
#define RDCU_FALSE          0UL
#define RDCU_NULL           ((void *)0)

/* Compile-time checks: a negative array size stops the compile. Name each
   after the property it states and keep it on its own line. */
#define RDCU_C_ASSERT(name, cond)   typedef char rdcu_assert_##name[(cond) ? 1 : -1]
#if defined(__GNUC__)
#define RDCU_OFFSET(type, field)    ((RDCU_U32)__builtin_offsetof(type, field))
#else
#define RDCU_OFFSET(type, field)    ((RDCU_U32)(RDCU_UPTR)&(((type *)0)->field))
#endif

RDCU_C_ASSERT(U8Is8, sizeof(RDCU_U8) == 1);
RDCU_C_ASSERT(U16Is16, sizeof(RDCU_U16) == 2);
RDCU_C_ASSERT(U32Is32, sizeof(RDCU_U32) == 4);
RDCU_C_ASSERT(I32Is32, sizeof(RDCU_I32) == 4);
RDCU_C_ASSERT(UptrIsPointerWide, sizeof(RDCU_UPTR) == sizeof(void *));

/* The handles. Each is an incomplete type to the side that does not own
   it, so it is opaque there and checked by the compiler.
   RDCU_HOST   the host's per-controller handle, given to RdcuCtlCreate and
               kept by the core, which passes it to every service about
               that controller (G19). The host defines struct RdcuHost, or
               casts a pointer of its own to RDCU_HOST *.
   RDCU_CTL    the core's state for one controller, its own structure and
               not one embedded in the host's (G19); the host keeps the
               pointer RdcuCtlCreate gave it, across every start, and
               passes it to every entry until RdcuCtlDestroy.
   RDCU_DEV    a device of the core's device layer, given to the host by
               RdcuSvcDevPresent and, when the host answered RDCU_OK,
               valid until RdcuSvcDevAbsent has been called for it; for
               a presentation deferred or refused, for the length of that
               upcall alone (0.21, which states it: RDCU_PRESENT_DEFERRED
               and a failure are owed no RdcuSvcDevAbsent). What a host
               reads of it is
               RdcuDevInfo's answer (0.11; record 0057, section 5).
   RDCU_PIPE   an endpoint of a device: its default pipe from
               RdcuDevPipe0, any other from RdcuPipeOpen until
               RdcuPipeClose, an RdcuDevSelectAlt of its interface or an
               RdcuDevReset, whichever is first (0.11).
   The head (0.10; record 0057, section 4, question 555): every RDCU_CTL a
   core gives out begins with a pointer to that core's table (RDCU_CORE,
   below), and every RDCU_DEV and RDCU_PIPE begins with a pointer to its
   controller's RDCU_CTL, so that the front reaches the core of any handle
   by one load or two. The head is the front's and the cores'
   (rdcucore.h); a host neither reads nor writes it, and the handles stay
   opaque to it. */
typedef struct RdcuHost     RDCU_HOST;
typedef struct RdcuCtl      RDCU_CTL;
typedef struct RdcuDev      RDCU_DEV;
typedef struct RdcuPipe     RDCU_PIPE;
typedef struct RdcuXfer     RDCU_XFER;

/* ------------------------------------------------------------------ */
/* Status, outcomes and codes                                          */
/* ------------------------------------------------------------------ */

/* Status. The first nine keep WINUSB 1.4's values (usbnt.h's USB_ERR_*), so
   that the interim seam's cores converge without renumbering. */
#define RDCU_OK                 0L
#define RDCU_E_STALL            (-1L)   /* the device answered with a STALL */
#define RDCU_E_IO               (-2L)   /* another error on the bus */
#define RDCU_E_TIMEOUT          (-3L)
#define RDCU_E_CANCELLED        (-4L)   /* cancelled, or ended by the cancel word */
#define RDCU_E_GONE             (-5L)   /* the device or controller is no longer there */
#define RDCU_E_NOMEM            (-6L)
#define RDCU_E_PARAM            (-7L)
#define RDCU_E_BABBLE           (-8L)
#define RDCU_E_BUSY             (-9L)   /* also: a refused timer arm (no logical timer free) */
#define RDCU_E_REFUSED          (-10L)  /* admission closed (stop order, step 1) */
#define RDCU_E_NOT_SUPPLIED     (-11L)  /* an optional service the host has no route for */
#define RDCU_E_SHORT            (-12L)  /* fewer bytes moved than asked */
#define RDCU_E_FAILED           (-13L)
#define RDCU_E_NOBW             (-14L)  /* a periodic endpoint does not fit the schedule's bandwidth (0.8; record 0057) */
#define RDCU_E_KEPT             (-15L)  /* held by the controller for the rest of the run (record 0038) */
#define RDCU_E_LOST             (-16L)  /* the controller lost its state across a suspend: the resume
                                           stopped it, every device told absent, for the host to release
                                           and start again (0.8; record 0057; record 0042, section 3.3) */
#define RDCU_E_FRAME            (-17L)  /* a frame outside what the pipe takes: a StartFrame refused,
                                           or a packet not sent because its frame had passed (0.16;
                                           record 0063, section 4.3) */
#define RDCU_E_PCI_UNCOUNTED    (-18L)  /* write dispatched without a completion count (0.37; record 0086) */
/* The one success other than RDCU_OK, RdcuSvcDevPresent's alone (0.18;
   record 0065, question 1361): nothing presented, the device left
   enumerated (rdc-usb-windows's device sent back to USB 2.0, which the
   core's hold then disconnects). A core reads every status of that upcall
   that is not negative as a success. */
#define RDCU_PRESENT_DEFERRED   1L

/* The result of RdcuSvcSleep and RdcuSvcEventWait, with the precedence of
   "Waits that end early": cancelled over signalled over timed out. */
#define RDCU_WAIT_SIGNALLED     0UL
#define RDCU_WAIT_ELAPSED       1UL     /* sleep: the time passed */
#define RDCU_WAIT_TIMED_OUT     1UL     /* event wait: the time passed first */
#define RDCU_WAIT_CANCELLED     2UL     /* the controller's cancel word is set */

/* The cancel word: set once; "gone" replaces "stopping", never the other
   way; cleared only when the controller is released. */
#define RDCU_CANCEL_NONE        0UL
#define RDCU_CANCEL_STOPPING    1UL
#define RDCU_CANCEL_GONE        2UL

/* The result of RdcuCtlWork (record 0007; maintainers: "Accept all
   four"). */
#define RDCU_WORK_IDLE          0UL     /* nothing owed, nothing parked */
#define RDCU_WORK_PASS_DONE     1UL     /* a pass ended; call again at or after not_before */
#define RDCU_WORK_PARKED        2UL     /* a sequence waits; call again at or after not_before */

/* The run-time store of G11 (decided: "boot" and "persistent"; the
   refinement adopted for the work). */
#define RDCU_KEEP_BOOT          1UL     /* until the system restarts */
#define RDCU_KEEP_PERSISTENT    2UL
#define RDCU_STORE_VALUE        0UL     /* read: the value */
#define RDCU_STORE_CREATED      1UL     /* boot write: stored, none was there */
#define RDCU_STORE_EXISTS       2UL     /* boot write: one was there; nothing changed */
#define RDCU_STORE_KEPT         3UL     /* persistent write: kept */
#define RDCU_STORE_NOT_KEPT     4UL     /* persistent write: not kept */
#define RDCU_STORE_ABSENT       5UL     /* read: no value */
#define RDCU_STORE_INVALID      6UL     /* read: present but not a 32-bit value */
#define RDCU_STORE_FAILED       7UL     /* read or write: the store failed, or a boot
                                           value's lifetime was not proved */

/* The outcome of RdcuDevControl (xHCI98's values, HCD_CTL_*). */
#define RDCU_CTL_DONE           0UL     /* the device took it */
#define RDCU_CTL_STALLED        1UL     /* the device answered with a STALL */
#define RDCU_CTL_FAILED         2UL     /* it completed with another error */
#define RDCU_CTL_NOT_SENT       3UL     /* never went out: endpoint 0 busy, the device
                                           going, or the deadline first */
#define RDCU_CTL_ABANDONED      4UL     /* a recovery cycle claimed the device */

/* What a control transfer past its deadline does (G14). */
#define RDCU_CTL_POLICY_RECOVER     0UL /* the controller's recovery is asked */
#define RDCU_CTL_POLICY_WITHDRAW    1UL /* taken off endpoint 0 without a recovery
                                           where that can be done; NOT_SENT */

/* ------------------------------------------------------------------ */
/* What crosses the boundary                                          */
/* ------------------------------------------------------------------ */

/* An event, opaque to the core: storage of RDCU_EVENT_SIZE bytes aligned
   as a pointer, inside the core's objects. The host keeps its own event in
   it through a wrapper type of its own and asserts at compile time that
   the wrapper fits in size and alignment (as record 0008, section 6, item
   4, does for the interim seam's OS_EVENT). */
#define RDCU_EVENT_SIZE         32

typedef union RdcuEvent {
    void       *Align;
    RDCU_U32    AlignU32;
    RDCU_U8     Storage[RDCU_EVENT_SIZE];
} RDCU_EVENT;

RDCU_C_ASSERT(EventSizeIsStated, sizeof(RDCU_EVENT) == RDCU_EVENT_SIZE);

/* One isochronous packet (choice 1: WINUSB 1.4's packet list, restated). Packet
   i goes in the i-th service interval after the transfer's start (frames:
   the transfer description below). The core sets Actual and Status at
   completion. All 32-bit: no pointer. */
typedef struct RdcuIsoPacket {
    RDCU_U32    Offset;         /* byte offset in the transfer's buffer */
    RDCU_U32    Length;         /* OUT: bytes to send; IN: room */
    RDCU_U32    Actual;         /* bytes moved */
    RDCU_I32    Status;         /* RDCU_OK or RDCU_E_* */
} RDCU_ISO_PACKET;

/* The completion callback: runs exactly once per accepted transfer,
   completed, failed or cancelled, unless the transfer is told kept
   instead (RdcuSvcXferKept), outside every lock, and may not wait: in
   deferred context or, during a stop, from the stop's own work context;
   for a host that states RDCU_CAP_PASS_AT_ONCE (0.20), also in the work
   context whose call completed it, as that capability says.
   It may not call into the stopping controller except to read a status.
   xfer's Context is the value the owner set for that submission, and its
   Status, Actual and Core[1] are the transfer's (and, for an isochronous
   one, StartFrame, 0.16), whether xfer is the
   owner's transfer or a copy of it (the transfer description below): an
   owner finds its own request by Context, never by xfer's address. */
typedef void (*RDCU_XFER_DONE)(RDCU_XFER *xfer);

/* Isochronous start policy. */
#define RDCU_ISO_ASAP           0UL     /* the core picks the first frame it can */
#define RDCU_ISO_AT_FRAME       1UL     /* at StartFrame (xHCI98's Frame ID policy) */

/* Direction of the data stage. */
#define RDCU_DIR_OUT            0UL
#define RDCU_DIR_IN             1UL

/* Flags. Bits 16 to 31 are a part's (0.18; record 0065): rdcuxhc.h's
   RDCU_XFER_XHCI_USBD; a core reads only its own part's. */
#define RDCU_XFER_SHORT_OK      0x00000001UL    /* a short IN is not an error */

/* One zero-length packet after the data, in the same transfer, for a bulk
   or interrupt OUT whose Length is not 0 and is a whole number of the
   endpoint's packets: a receiver that does not know the length in advance
   sees the transfer's end (USB 2.0, sections 5.7.3 and 5.8.3). The
   transfer completes once, after that packet, with Actual its Length.
   Accepted with no effect everywhere else: an IN, a control or an
   isochronous transfer, a Length of 0 (one zero-length packet already) or
   one not a whole number of packets (its last packet is short). A
   zero-length packet that fails fails the transfer with its status, Actual
   the whole Length. An owner that splits a transfer into several sets it
   on the last one only. Added in 0.6 (record 0045, section 2.6); no core
   on the contract builds it yet. */
#define RDCU_XFER_ZERO_PACKET   0x00000002UL

/*
 * The transfer description (choice 1, adopted for the work; "What must be
 * fixed before the executor move", item 1). Controller-neutral; a host may
 * wrap it in a request of its own, and xHCI98's scheduling information
 * passes through StartPolicy, StartFrame and StreamId unchanged.
 *
 * Ownership: from an accepted RdcuXferSubmit until its callback starts,
 * the transfer belongs to the core; before and after, to its owner. A
 * refused submit runs no callback. The buffer is the owner's again only
 * when the callback has returned. After an unproven halt (choice 6, the
 * stop order's step 3), a transfer that gave the controller client pages
 * directly, one with Pages, is held: its callback does not run and its
 * pages stay pinned and mapped for the rest of the run. So is a transfer
 * with Pages that a core holds in any other retention state it states
 * (record 0038, section 2). A transfer on a contiguous buffer (DevAddr) is
 * never held: it is ended, its callback run, even where a controller whose
 * unlink or halt was not proven may still reach that buffer, so an owner
 * whose buffer must outlive such a controller gives it as Pages, where the
 * controller takes a page list, or keeps the buffer for the rest of the
 * run by its own means (record 0045, section 5). Each held transfer is told once through RdcuSvcXferKept, in place of its
 * callback, and nothing of it comes back to the owner: the transfer's
 * storage, its buffer, its page list and every page it names stay the
 * controller's for the rest of the run.
 *
 * The argument of a callback and of RdcuSvcXferKept (record 0045, section
 * 4): the owner's transfer or, only where a core's record says so, a copy
 * of it, valid for the call only. Guaranteed in either: Context, the value
 * the owner set for that submission, and Status, Actual and Core[1], the
 * transfer's, and for an isochronous transfer StartFrame, the frame of its
 * packet 0 as scheduled (0.16; record 0063, section 4.4). For an
 * isochronous transfer each packet's Actual and Status
 * are in the owner's packet list, the one Packets named at the submit,
 * before a callback starts, whichever argument is given; a copy's Packets
 * may not be read. A copy's address is never the owner's transfer. Every
 * other member of a copy is unspecified but for the interim's words below,
 * and nothing written into it reaches the owner's transfer. A copy is
 * given today only by xHCI98's engine while the executor's move is in its
 * interim (rdc-usb-windows's executor note, section 12.4; record 0025),
 * taken before the owner's storage is reused for its next request; there
 * Core[2] to Core[5] carry that interim's words for the host's callback
 * (the park's handle and parent, the containment, whether the ring had
 * it), which no other owner reads.
 *
 * The owner fills: Pipe, Buffer, Length, Direction, Flags; DevAddr or
 * Pages with PageCount and PageOffset; Setup for control; Packets,
 * PacketCount, StartPolicy and StartFrame for isochronous; StreamId (0
 * none); Complete and Context. The core fills Status and Actual (and each
 * packet's Actual and Status, and for an isochronous transfer StartFrame,
 * 0.16) before the callback. Core[] is the core's
 * alone while it owns the transfer; pointer-sized, so it may hold a
 * pointer (principle 6).
 *
 * Pages: each entry of Pages is the device address of one page of
 * RDCU_PAGE_SIZE bytes, aligned to it; the data begins PageOffset bytes
 * (less than a page) into the first entry and runs through the following
 * entries in order, so PageCount covers PageOffset + Length bytes. The list
 * is the owner's, read by the core; it and every page it names stay valid,
 * unchanged and mapped for the controller from an accepted submit until
 * the callback starts (or, after an unproven halt, for the rest of the
 * run, as above). DevAddr, used when Pages is RDCU_NULL, names one
 * contiguous buffer below 4 GB, valid, unchanged and mapped for the
 * controller from an accepted submit until the callback starts, and
 * outside retention (the ownership, above).
 *
 * Frames: StartFrame, and the frame an isochronous packet is scheduled
 * for, are frame numbers of 1 ms on the controller's frame axis
 * (RdcuCtlFrame, below): a 32-bit count that wraps from 0xFFFFFFFF to 0
 * and is compared modulo 2^32. The packets are spaced by the endpoint's
 * service interval, RDCU_ISO_INFO.IntervalUframes microframes apart.
 * Wide xHCI packets can span several pages. Use the limits from
 * RdcuPipeIsoInfo and the frame axis at submit (record 0063, section 4.4).
 * A position is a frame and a microframe. Now's microframe is the
 * reading's where the controller counts microframes, else 0, and now + n
 * means n frames on at now's microframe. A transfer of more than
 * MaxPackets packets is refused RDCU_E_PARAM.
 *   RDCU_ISO_ASAP: after the pipe's last packet queued while that is not
 *   before now + Lead (a stream continues with no gap), else at now + the
 *   core's restart lead rounded up to the interval's boundary, at most a
 *   frame; a last packet after now + Span (Span not 0) refused
 *   RDCU_E_BUSY.
 *   RDCU_ISO_AT_FRAME: packet 0 at microframe 0 of StartFrame; a
 *   StartFrame after now + Ahead or before now - Behind refused
 *   RDCU_E_FRAME, nothing queued. Then, on a core whose RdcuPipeIsoInfo
 *   does not set RDCU_ISOF_MOVES, also refused RDCU_E_FRAME: a last packet
 *   after now + Span (Span not 0); every packet late; a start before the
 *   pipe's next position while the pipe has packets at or after now +
 *   Lead. Otherwise accepted, its leading packets whose positions are
 *   before now + Lead not sent, each answered RDCU_E_FRAME with Actual 0.
 *   A core that sets RDCU_ISOF_MOVES (the xHCI core) drops no packet as
 *   late and refuses no overlap: it places the transfer by frame where its
 *   controller can be told the frame, and otherwise sends it at its next
 *   service, after the packets queued.
 *   At the end, before the callback, StartFrame is the frame of packet 0
 *   as scheduled, for both policies; for a transfer the core moved, its
 *   estimate.
 * The transfer's Status is RDCU_OK when it ran to its end, whatever its
 * packets' statuses; its Actual the sum of theirs. A packet's Status:
 * RDCU_OK moved (an IN short or not); RDCU_E_IO a bus error;
 * RDCU_E_BABBLE; RDCU_E_FRAME late at the submit; RDCU_E_CANCELLED not
 * sent when a cancel, a suspend or the stop ended the transfer, or sent
 * and its result not collected by then, its Actual 0; RDCU_E_GONE. UHCI's
 * and OHCI's RdcuCtlSuspend collects the results of the packets sent.
 */
#define RDCU_PAGE_SIZE          4096UL

/* For wide staged xHCI isochronous IN, the core writes successful
   Actual ranges through the writable CPU view before completion.
   Keep that view authoritative through completion and teardown. DMA
   unmap, flush or copy-back must preserve these writes, gaps, failed
   packets and the buffer tail. Controller DMA uses the private share.
   The device-address fields must still be valid for submit. */
struct RdcuXfer {
    RDCU_PIPE          *Pipe;
    void               *Buffer;         /* CPU address of the data; RDCU_NULL for none */
    const RDCU_DEVADDR *Pages;          /* device address of each page, or RDCU_NULL */
    RDCU_XFER_DONE      Complete;
    void               *Context;        /* the owner's */
    RDCU_ISO_PACKET    *Packets;        /* isochronous: the packet list, else RDCU_NULL */
    RDCU_SIZE           Length;
    RDCU_SIZE           Actual;         /* bytes done */
    RDCU_UPTR           Core[8];        /* the core's private words */
    RDCU_DEVADDR        DevAddr;        /* one device address of a contiguous buffer,
                                           used when Pages is RDCU_NULL */
    RDCU_U32            PageCount;
    RDCU_U32            PageOffset;     /* offset of the data in the first page */
    RDCU_U32            Direction;      /* RDCU_DIR_* */
    RDCU_STATUS         Status;
    RDCU_U32            PacketCount;
    RDCU_U32            StartPolicy;    /* RDCU_ISO_* */
    RDCU_U32            StartFrame;
    RDCU_U32            StreamId;       /* 0: none */
    RDCU_U32            Flags;          /* RDCU_XFER_* */
    RDCU_U8             Setup[8];       /* control: the SETUP packet */
};

/* The frame axis (0.16; record 0063, section 4.1). One frame number per
   controller from its RdcuCtlCreate to its RdcuCtlDestroy, kept by these
   rules: it never goes back (two answers in turn, a then b, have b - a
   below 2^31); while the controller's counter runs it advances by the
   counter's delta and its low bits are the counter's frame bits (UHCI 11,
   OHCI 16, EHCI and xHCI 11), so that a StartFrame names the frame the
   controller's list or ring is indexed by; while the counter does not run
   (not started, suspended, halted, failed, gone) each answer is one more
   than the last; the first reading after it runs again moves forward to
   the next value whose low bits are the counter's; and a reading a half
   lap or more after the one before, by RdcuSvcClockMs, advances by the
   elapsed time (at most 2^30 ms) set to the nearest value whose low bits
   are the counter's, a tie going forward, so that a stalled deferred run
   loses no lap. Microframe:
   the microframe of the same reading, 0 to 7, where the controller counts
   microframes (EHCI, xHCI); RDCU_NO_MICROFRAME where it does not and
   while the counter does not run. */
#define RDCU_NO_MICROFRAME      0xFFFFFFFFUL

typedef struct RdcuFrame {
    RDCU_U32    Frame;
    RDCU_U32    Microframe;     /* 0 to 7, or RDCU_NO_MICROFRAME */
} RDCU_FRAME;

/* An isochronous pipe's limits, from its open to its close, with the
   frame read in the same call (0.16; record 0063, sections 4.2 and 5).
   IntervalUframes: microframes between two packets, 2^(bInterval-1) at
   high and SuperSpeed, 8 times 2^(bInterval-1) at full speed. MaxPackets:
   the granted packet count for this pipe. The count bounds a single
   transfer and describes the pipe's storage across transfers. A narrow
   xHCI ring uses one TRB per packet, and a packet needing two TRBs counts
   twice against ring capacity. MaxPackets is based on one TRB per packet,
   so a request at the limit whose packets split can be refused with
   status. A deeper ring that RdcUsbIsoQueueMs gives has room for two TRBs
   per packet when contiguous or page-listed DMA can split it. For the same
   opens and the same memory left, that setting never lowers an xHCI
   pipe's MaxPackets. Wide xHCI pipes derive their grant
   from the worst-case ring and staging share. A transfer of more is refused
   RDCU_E_PARAM. MaxPacketBytes: wMaxPacketSize times its transactions,
   or the actual Max ESIT Payload on an admitted SuperSpeed or
   SuperSpeedPlus xHCI endpoint, up to 524,288 bytes. Lead, Ahead, Behind, Span: frames, as the transfer
   description's "Frames" uses them; Span 0, no bound but MaxPackets.
   Flags: RDCU_ISOF_*. */
#define RDCU_ISOF_MOVES         0x00000001UL    /* a start the core cannot place by frame
                                                   goes at its next service (question 1314) */

/* The pipe has room for MaxPackets packets across its accepted requests,
   however they are divided, and more when several share a frame. The room
   is descriptors: Lead, Ahead and Span still bound the frames. Each request
   is limited to MaxPackets and 256 KiB, and one that does not fit now
   returns RDCU_E_BUSY. */
#define RDCU_ISOF_DEEP          0x00000002UL
#define RDCU_ISO_DEEP_MAX_BYTES 0x00040000UL

typedef struct RdcuIsoInfo {
    RDCU_U32    Frame;
    RDCU_U32    Microframe;
    RDCU_U32    IntervalUframes;
    RDCU_U32    MaxPackets;
    RDCU_U32    MaxPacketBytes;
    RDCU_U32    Lead;
    RDCU_U32    Ahead;
    RDCU_U32    Behind;
    RDCU_U32    Span;
    RDCU_U32    Flags;
} RDCU_ISO_INFO;

/* A register window the host mapped at start (record 0006, "Registers"):
   a memory BAR mapped uncached, its CPU address in Base; or an I/O BAR,
   its first port in Port. Mapped until RdcuCtlRelease returns, or, where
   the host hands the controller back, until its last RdcuCtlBiosReturn
   has (0.8; record 0057, step 4b). */
#define RDCU_WINDOW_NONE        0UL
#define RDCU_WINDOW_MEMORY      1UL
#define RDCU_WINDOW_IO          2UL
#define RDCU_WINDOWS_MAX        6

typedef struct RdcuWindow {
    volatile void  *Base;       /* memory: the mapped address; else RDCU_NULL */
    RDCU_SIZE       Length;
    RDCU_U32        Kind;       /* RDCU_WINDOW_* */
    RDCU_U32        Port;       /* I/O: the first port; else 0 */
} RDCU_WINDOW;

/* The controller's PCI identity. */
typedef struct RdcuPciId {
    RDCU_U32    Vendor;
    RDCU_U32    Device;
    RDCU_U32    Class;          /* (base class << 16) | (subclass << 8) | interface */
    RDCU_U32    Revision;
} RDCU_PCI_ID;

/* The class codes the cores serve, in RDCU_PCI_ID.Class's form: base
   class 0Ch (serial bus), subclass 03h (USB) and the programming
   interface of each controller type (0.10; record 0057, section 4).
   RdcuCtlCreate matches the whole word. */
#define RDCU_PCI_CLASS_UHCI     0x000C0300UL
#define RDCU_PCI_CLASS_OHCI     0x000C0310UL
#define RDCU_PCI_CLASS_EHCI     0x000C0320UL
#define RDCU_PCI_CLASS_XHCI     0x000C0330UL

/* How interrupts are delivered at start. */
#define RDCU_IRQ_NONE           0UL     /* polled: no line or message delivered; RdcuCtlInterrupt
                                           only from the poll path (0.8: its rule beside it) */
#define RDCU_IRQ_LINE           1UL
#define RDCU_IRQ_MESSAGE        2UL     /* MSI, unaffected by PCI Command Interrupt Disable */

/* Capabilities stated by meaning (G12: no host identity). */
#define RDCU_CAP_WORK_THREAD    0x00000001UL    /* sleep and event waits give up the
                                                   processor; else they degrade */
#define RDCU_CAP_IRQ_STEERABLE  0x00000002UL    /* the line is routed through the 8259
                                                   and may be steered (XHCI_PIRQ_IO) */
/* The host takes a completion pass at once in the context that asked it
   (0.20; record 0067): a core that honours it (the xHCI adapter; the
   others ignore it) runs each pass a deferred or work path of its own asks
   in that context, passes in any number at once, so a callback may also
   run in the work context whose call completed it, beside another callback
   on another processor or inside one on its own; never inside the call
   chain of RdcuXferSubmit, RdcuXferCancelOne or RdcuXferCancelRequest,
   though it may run beside such a call on another processor (the request
   context, above). RdcuCtlDeferred stays never nested in itself, and
   RdcuSvcXferKept and RdcuSvcKeptDone keep their contexts and never run
   beside a callback. Without it a pass a work path asks is a deferred
   run's, one at a time. */
#define RDCU_CAP_PASS_AT_ONCE   0x00000004UL
/* The host selects its devices' configurations itself (0.23; record 0071,
   question 1450): a core whose table gives DevSelectConfig presents each
   device unconfigured to a host that states it, which selects through
   RdcuDevSelectConfig; to a host that does not, it presents each device
   configured with its first configuration, every interface at alternate
   0. A core whose table leaves DevSelectConfig RDCU_NULL configures each
   device at enumeration whatever the bit, and so do the shared layer's
   cores, which give it (record 0071, section 10, question 1482) and read
   no bit of it: a host's RdcuDevSelectConfig replaces the configuration
   set at enumeration. */
#define RDCU_CAP_SELECTS_CONFIG 0x00000008UL
/* The host, which owns the function's PCI configuration, may start the
   xHCI core with PCI Command's Bus Master Enable clear and lets the core
   set it (0.40; record 0108): with this start's grant, the xHCI core accepts
   a clear bit at its bus-master gate and sets it after the controller's
   reset, while halted, before the event ring's segment table base is
   written and before Run/Stop, then reads it back set. The grant also
   covers resume of this start: once halted, the core sets the bit if
   clear and reads it back set before running. A Command register
   that cannot be read or answers all ones, a write that fails, or a bit
   that does not read back set refuses the start before Run/Stop. Without
   the bit a start that finds Bus Master Enable clear is refused as before.
   The other cores ignore it. */
#define RDCU_CAP_XHCI_RESTORE_BME 0x00000010UL

/* The host grants the UHCI, OHCI and EHCI cores ownership of PCI Command
   Interrupt Disable (bit 10, PCI Local Bus 2.3, section 6.2.2). While the
   controller is created the host never writes the bit itself and preserves
   it as read in any PCI header repair. Without the grant these cores leave
   bit 10 untouched throughout the lifecycle. With the grant, bit 10 adds
   an INTx mask. RDCU_IRQ_NONE still requires all source masks to be
   proven. The xHCI core ignores the grant. */
#define RDCU_CAP_INTX_OWNED     0x00000020UL

/* Every fresh RdcuSvcDmaAlloc block is already zeroed. A start may omit
   its explicit zeroing of a fresh block with this grant. */
#define RDCU_CAP_DMA_ZEROED     0x00000040UL

/* The host bounds work between parks on a start. Set this on every
   controller using qualified segments. The start polls that can sleep
   on UHCI, OHCI, EHCI and xHCI park on their first unsettled read. xHCI
   also splits explicit common-buffer zeroing into bounded pieces.
   Independent of RDCU_CAP_DMA_ZEROED (record 0116). */
#define RDCU_CAP_SEGMENT_BOUNDED 0x00000080UL

/* Start segment bounds (record 0116, section 3). */
#define RDCU_START_SEG_STALL_US 100UL
#define RDCU_ZERO_PIECE_PAGES     4UL

/* One setting of the pushed configuration (choice 15 (b), adopted for the
   work): its identifier, the value and whether it was found and valid.
   The host gives the default it chose for its system (G12) as the Value
   of an absent or invalid setting: "absent" means the host's store has no
   value, and the entry is still given. */
#define RDCU_SET_ABSENT         0UL
#define RDCU_SET_FOUND          1UL
#define RDCU_SET_INVALID        2UL

typedef struct RdcuSetting {
    RDCU_U32    Id;             /* RDCU_SET_*: equal to the entry's index */
    RDCU_U32    Value;
    RDCU_U32    State;          /* RDCU_SET_ABSENT, _FOUND or _INVALID */
} RDCU_SETTING;

/* The table of settings, pushed by index. Each index is the setting's
   stable identifier: defined once, never renumbered or reused; a new
   setting takes the next index and RDCU_SET_TABLE_VERSION goes up. The
   host states the table version it filled (RDCU_START.SettingsVersion)
   and how many entries it gives (RDCU_START.SettingCount), entry i
   carrying Id i. Start.Version must match RDCU_CONTRACT_VERSION.
   Version 5 and its first ten entries are required. Version 6 adds two
   entries. If either the version or the count is below that of version 6,
   both added entries take their defaults. Version 7 adds one more (0.51,
   record 0129), which takes its default the same way. Every entry required by the
   core's count must be present with its Id in order. A missing entry is
   an error, never a silent default. An entry with State RDCU_SET_ABSENT
   takes its default, 1 for both version 6 settings.
   The names a host stores them under, and their defaults,
   are the maintainers'. Decided: the xHCI command timeout is "A setting,
   default 5,000 ms" (maintainers). Decided: the OHCI core's OUT packet
   budget, stored as RdcUsbOhciOutPackets, default 0 (no budget), a test
   setting that no installer sets (record 0009; maintainers: "Accept as
   proposed"); table version 2. Version 3 (record 0057, step 4a; record
   0056, question 486): the settings the UHCI, OHCI and EHCI cores and the
   shared layer read through the interim seam today, under the names and
   with the defaults that code gives them: RdcUsbDebugLevel (the log's
   level, 2 its information level), RdcUsbHubMultiTt (1: a hub's multiple
   transaction translators selected, record 0046), RdcUsbUsb3Hubs (0: a
   SuperSpeed hub not served by the shared hub class), RdcUsbVendorConfig
   (1: a device whose first configuration is CDC networking takes a later
   vendor-specific one; 0: the first, always), RdcUsbAmdSmbusRev (0 to
   0xFF: the AMD SMBus function's revision, answered by the host; above
   0xFF: no answer, the core reads the function) and RdcUsbMaxPciBus (the
   last bus the SMBus function is looked for on). */
#define RDCU_SET_TABLE_VERSION                  7UL
#define RDCU_SET_XHCI_COMMAND_TIMEOUT_MS        0UL
#define RDCU_SET_XHCI_COMMAND_TIMEOUT_DEFAULT   5000UL
#define RDCU_SET_OHCI_OUT_PACKETS               1UL
#define RDCU_SET_OHCI_OUT_PACKETS_DEFAULT       0UL
#define RDCU_SET_DEBUG_LEVEL                    2UL
#define RDCU_SET_DEBUG_LEVEL_DEFAULT            2UL
#define RDCU_SET_HUB_MULTI_TT                   3UL
#define RDCU_SET_HUB_MULTI_TT_DEFAULT           0UL
#define RDCU_SET_USB3_HUBS                      4UL
#define RDCU_SET_USB3_HUBS_DEFAULT              1UL
#define RDCU_SET_VENDOR_CONFIG                  5UL
#define RDCU_SET_VENDOR_CONFIG_DEFAULT          1UL
#define RDCU_SET_AMD_SMBUS_REV                  6UL
#define RDCU_SET_AMD_SMBUS_REV_DEFAULT          0xFFFFFFFFUL
#define RDCU_SET_MAX_PCI_BUS                    7UL
#define RDCU_SET_MAX_PCI_BUS_DEFAULT            255UL
/* RdcUsbXhciExtendedTbc enables Extended TBC for isochronous endpoints
   above four bursts on controllers that report it. Default 0. */
#define RDCU_SET_XHCI_EXTENDED_TBC               8UL
#define RDCU_SET_XHCI_EXTENDED_TBC_DEFAULT       0UL
/* RdcUsbIsoQueueMs requests a queued duration in milliseconds across
   each isochronous pipe's transfers. xHCI uses it as a target and
   reports the actual packet grant, which can be smaller or larger.
   OHCI rounds up to whole service intervals, adds eight packets and
   clamps the grant to 63 through 512. EHCI high-speed pipes clamp at
   2048 packets and use the usual grant if the requested ring cannot be
   allocated with pages to spare for later pipes.
   High-speed feedback IN keeps 128 packets. EHCI split pipes keep their
   usual ring. Default 0 keeps the usual ring. */
#define RDCU_SET_ISO_QUEUE_MS                   9UL
#define RDCU_SET_ISO_QUEUE_MS_DEFAULT           0UL
/* RdcUsbXhciPacketAlign controls whole-burst placement at Link TRBs.
   RdcUsbXhciDoorbellReadback controls the endpoint doorbell flush.
   Each: 0 off; 1 on for the controllers the xHCI core lists (Renesas
   uPD720201 and uPD720202, PCI 1912:0014 and 1912:0015), off on any
   other; 2 on for every xHCI controller. The core judges the value
   against the controller's PCI vendor and device at each start. An
   absent or invalid entry, a found value above 2, or a table that does
   not supply it takes the default 1 (record 0121, section 8). */
#define RDCU_SET_XHCI_PACKET_ALIGN             10UL
#define RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT      1UL
#define RDCU_SET_XHCI_DOORBELL_READBACK        11UL
#define RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT 1UL
/* RdcUsbIsoBeforeInterrupt: EHCI, behind a USB 2.0 hub. 1: an isochronous
   IN with no other place on the hub's transaction translator may start in
   the microframe of an interrupt endpoint and be sent before it, when by
   their times the interrupt endpoint still ends in time (record 0129 names
   the one time that is assumed); 0: it is refused. Any other value reads
   as 1. */
#define RDCU_SET_ISO_BEFORE_INTERRUPT          12UL
#define RDCU_SET_ISO_BEFORE_INTERRUPT_DEFAULT   1UL
#define RDCU_SET_COUNT                         13UL

/* The firmware's record of a controller (0.25; record 0073, sections 2 to
   4): what a core that took the controller from its firmware owes back to
   it, and what its hand-back writes that a later owner cannot read again.
   RdcuCtlBiosRecord fills one; a later owner's host gives it to that
   owner's core as RDCU_START.Firmware, so that its hand-back at shutdown
   gives the firmware back its own state. Per-start state and the EHCI and
   xHCI SMI enable are not in it: both take-overs keep that enable in the
   controller. Which controller a record belongs to is the host's to keep:
   the contract carries no bus address. */
typedef struct RdcuBiosRecord {
    RDCU_U32    Version;        /* RDCU_CONTRACT_VERSION of the core that filled it */
    RDCU_U32    Size;           /* sizeof(RDCU_BIOS_RECORD) */
    RDCU_PCI_ID Id;             /* the controller it was taken from, as RdcuCtlCreate was given it */
    RDCU_U32    Owed;           /* taken from the firmware and not yet relinquished, 0 or 1 */
    RDCU_U32    Offered;        /* OHCI: OwnershipChangeRequest written, no answer seen, 0 or 1 */
    RDCU_U32    CmdValid;       /* PciCmd read before any write of the first owner's, 0 or 1 */
    RDCU_U32    PciCmd;         /* the PCI Command register as the firmware left it */
    RDCU_U32    Legsup;         /* UHCI: LEGSUP as the firmware had it; 0 for any other class */
    RDCU_U32    Reserved[3];    /* 0 */
} RDCU_BIOS_RECORD;

/* What the host gives RdcuCtlStart. Read during the call only; the core
   copies what it keeps. */
typedef struct RdcuStart {
    RDCU_U32            Version;        /* RDCU_CONTRACT_VERSION the host implements */
    RDCU_U32            Size;           /* sizeof(RDCU_START) */
    RDCU_PCI_ID         Id;
    RDCU_WINDOW         Windows[RDCU_WINDOWS_MAX];
    const RDCU_SETTING *Settings;       /* SettingCount entries, by index */
    RDCU_U32            SettingCount;   /* at least RDCU_START_MIN_SETTING_COUNT */
    RDCU_U32            SettingsVersion;    /* RDCU_SET_TABLE_VERSION the host filled */
    RDCU_U32            IrqMode;        /* RDCU_IRQ_* */
    RDCU_U32            ClockResolutionMs;  /* RdcuSvcClockMs's, at most 16 */
    RDCU_U32            TickMs;         /* the host's tick: RdcuSvcDeferAt's resolution */
    RDCU_U32            FineRate;       /* RdcuSvcClockFine counts per ms; 0: none */
    RDCU_U32            Caps;           /* RDCU_CAP_* */
    RDCU_U32            PciCommand;     /* the PCI Command register as the host first read it,
                                           before any write of its own (0.8; record 0057, step
                                           4b; record 0043, section 5): RdcuCtlBiosReturn puts
                                           back its bus master enable, and its I/O and memory
                                           decodes as read or as the hand-back's remaining steps
                                           need them, whichever is on, the other bits as they
                                           read then; the same value at every start */
    RDCU_U32            PciCommandValid;    /* RDCU_TRUE: PciCommand was read; RDCU_FALSE: not
                                               read, and that putting back is not made (a
                                               hand-back's own safety writes, as bus mastering
                                               off after a reset that failed, are still made) */
    const RDCU_BIOS_RECORD *Firmware;   /* 0.25 (record 0073, section 4): RDCU_NULL, as every
                                           host gives but one that hands a controller from an
                                           earlier owner on; else that owner's record, read
                                           during the call only. At the first start given one
                                           that holds (its Size at least this build's, its Id
                                           the create's, its Reserved words 0, its flags 0 or
                                           1, its Legsup 0 for a class other than UHCI) the
                                           core takes its obligation, and its PciCmd in place
                                           of PciCommand, before its take-over, and keeps
                                           that value over every later start; a record that
                                           does not hold, or one given after a record was
                                           taken, is ignored and logged, the start going on
                                           as with none */
} RDCU_START;

/* What RdcuCtlStart states back. */
typedef struct RdcuStarted {
    RDCU_U32    DeferredPeriodMs;   /* the period of the host's periodic call of
                                       RdcuCtlDeferred */
    RDCU_U32    WorkPeriodMs;       /* after RDCU_WORK_IDLE, call RdcuCtlWork
                                       again at the latest after this */
    RDCU_U32    TimerCount;         /* the core's logical timers; an arm with
                                       none free is refused with RDCU_E_BUSY */
    RDCU_U32    WorkStackBytes;     /* the work stack a host with no thread
                                       gives; 0: not yet stated */
} RDCU_STARTED;

/* Where a failure was found (report_failed's place; xHCI98's
   XHCI_RESET_REC less what the core keeps itself). 0: none named. */
typedef struct RdcuFailPlace {
    RDCU_U32    Extra;          /* the reason's own byte (a TRB type, a code) */
    RDCU_U32    Slot;
    RDCU_U32    Port;           /* root port */
    RDCU_U32    Route;          /* the route string below the root port */
    RDCU_U32    VidPid;         /* (idVendor << 16) | idProduct; 0 not read */
} RDCU_FAIL_PLACE;

/* A function RdcuSvcIrqSync runs beside the interrupt entry. */
typedef RDCU_U32 (*RDCU_IRQ_FN)(void *context);

/* A device's speed, with rdc-usb-function-drivers' values of RDCUCL_SPEED_*
   (its rdcuclle.h), so that its adapter copies RDCU_DEV_INFO.Speed (0.11;
   record 0057, section 5, P1). The interim seam's USB_SPEED_* (usbnt.h)
   order full and low the other way; a shared layer's core maps them. */
#define RDCU_SPEED_LOW          0UL
#define RDCU_SPEED_FULL         1UL
#define RDCU_SPEED_HIGH         2UL
#define RDCU_SPEED_SUPER        3UL
#define RDCU_SPEED_SUPER_PLUS   4UL

/* What RdcuDevInfo answers of a device (0.11; record 0057, section 5, P1
   and P9; question 557). The first five fields have the layout of
   rdc-usb-function-drivers' RDCUCL_DEV_INFO (its rdcuclle.h), which ends
   with the function's interfaces, the adapter's own, so that the adapter
   copies them; the rest follow, Port first and then the two pointers,
   so that no field is padded on amd64 (question 1115). Every pointer is the core's, read
   only, and valid until RdcuSvcDevAbsent has been called for the device;
   Config changes at no other time but an RdcuDevSelectConfig of the
   device (0.23), whatever its answer, after which only the answer of a
   new RdcuDevInfo is valid; it is read on the controller's work sequence
   or from an upcall of it. The active configuration is the one set at
   enumeration, or the one a host stating RDCU_CAP_SELECTS_CONFIG selected
   (the core's copy of it), and a port reset (RdcuDevReset) sets the same
   again.
   Port and Route place the device (question 1116): Port is its port on
   Parent, the root port's number when Parent is RDCU_NULL; Route is the
   route string below the root port in the form of RDCU_FAIL_PLACE.Route
   (each tier's port in four bits, the tier nearest the root port in the
   lowest), 0 at a root port. Generation tells this device from a later
   one given the same handle's storage (record 0056, section 5.1).
   The limits (P9): a transfer longer than MaxTransfer, or a page list
   (RDCU_XFER.Pages) covering more than SgMax bytes, is refused
   RDCU_E_PARAM; SgMax 0: no page list taken, the transfer's DevAddr
   only. IsoOk RDCU_FALSE: an isochronous pipe's open is refused
   RDCU_E_NOT_SUPPLIED. QueueOk RDCU_FALSE: a pipe takes one transfer at a
   time and a second submit is refused RDCU_E_BUSY. QueueOk RDCU_TRUE:
   bulk and interrupt pipes accept transfers in order while earlier ones
   are outstanding, up to the controller's free descriptor room. A submit
   that does not fit returns RDCU_E_BUSY, queues nothing and owes no
   callback. It may be retried when a transfer ends. An accepted request
   that was held and then ends with RDCU_E_BUSY receives its normal
   completion callback. The core takes ends in submission order on each
   pipe. With RDCU_CAP_PASS_AT_ONCE the host
   can use submission order to sequence callbacks that overlap. Control
   and isochronous pipes follow their own rules regardless of QueueOk.
   MaxControl: the
   largest data stage of a client's control transfer on the default pipe
   (RdcuDevPipe0), which for UHCI is its MaxTransfer, 4,096 bytes, at
   every packet size (record 0055, section 11). The resume state of a
   Bulk-Only drive is not here: it is the xHCI core's alone (question
   557).
   The transaction translators (0.19; record 0066; USB 2.0, sections
   11.14.1.3 and 11.23.1), appended so that no field before them moves:
   HubMtt is RDCU_TRUE for a high-speed hub the core put in its
   multiple-TT setting (record 0046: a TT for each port, each with its own
   periodic budget), RDCU_FALSE for every other device, a hub left in its
   single-TT setting among them. A host reads it from the hub's handle,
   presented or met as a Parent (a core may keep its hubs as its own and
   present none). The core sets it before it presents the hub or any
   device below it, and does not change it while either is presented.
   TtPort, for a
   full- or low-speed device behind a high-speed hub, is the port of that
   hub below which the device sits (its own port on it, or the port of the
   full-speed hub it is behind); 0 for every other device. That hub, the
   TT hub, is the nearest device up the Parent chain whose Speed is
   RDCU_SPEED_HIGH. The TT that carries a device's split transactions is
   the TT hub's TT of port TtPort when the TT hub's HubMtt is RDCU_TRUE,
   and the TT hub's one TT otherwise; a Clear TT Buffer request for it
   names wIndex TtPort, or 1 (USB 2.0, section 11.24.2.3).
   Address is the device's address on its bus, 1 to 127, as the core, or an
   xHCI controller, gave it; 0 where it is not known. It is there to be
   shown: it may change over a reset, asked while the controller recovers it
   may be an earlier one, and no call takes one. */
typedef struct RdcuDevInfo {
    RDCU_U32        Speed;          /* RDCU_SPEED_* */
    RDCU_U8         Device[18];     /* the device descriptor, USB 2.0 9.6.1 */
    RDCU_U8         Reserved[2];
    const RDCU_U8  *Config;         /* the active configuration descriptor, ConfigLength bytes */
    RDCU_U32        ConfigLength;
    RDCU_U32        Port;
    RDCU_DEV       *Parent;         /* the hub it is on; RDCU_NULL at a root port */
    const RDCU_U8  *Serial;         /* the serial number's string descriptor as read at
                                       enumeration, SerialLength bytes; RDCU_NULL for none */
    RDCU_U32        Route;
    RDCU_U32        Generation;
    RDCU_U32        SerialLength;
    RDCU_U32        MaxTransfer;    /* bytes */
    RDCU_U32        SgMax;          /* bytes; 0: no page list */
    RDCU_BOOL       IsoOk;
    RDCU_BOOL       QueueOk;
    RDCU_U32        MaxControl;     /* bytes */
    RDCU_BOOL       HubMtt;         /* a hub's: its TTs run apart (0.19) */
    RDCU_U32        TtPort;         /* the TT hub's port above it; 0 for none (0.19) */
    RDCU_U32        Address;        /* its address on the bus; 0 not known (0.51) */
} RDCU_DEV_INFO;

/* RdcuDevReset's kinds, with rdc-usb-function-drivers' values of
   RDCUCL_RESET_* (0.11; record 0057, section 5, P5). */
#define RDCU_RESET_PORT         1UL
#define RDCU_RESET_CYCLE        2UL

/* ================================================================== */
/* The services: defined by the host, called by a core                */
/* ================================================================== */

/* ---- Memory ------------------------------------------------------ */

/* Ordinary memory the controller never reads: zeroed, aligned to at
   least a pointer, never moved or paged out while allocated.
   Context: work, deferred. Never waits. RDCU_NULL on failure; the caller
   backs out what it acquired. */
void *RdcuSvcMemAlloc(RDCU_SIZE size);

/* Gives it back. Context: work, deferred. Never waits. Cannot fail. */
void RdcuSvcMemFree(void *p);

/* Memory the controller reads and writes: zeroed, physically contiguous,
   below 4 GB, aligned to align, not crossing boundary (a power of two, at
   least one page); its CPU address is returned and its 32-bit device
   address stored in *devaddr. The device address is the one the host
   provides for the controller, not necessarily the CPU's physical address
   (choice 6). RDCU_CAP_DMA_ZEROED allows the start's explicit zero pass
   to be omitted for a fresh block.
   Context: work. May wait. RDCU_NULL on failure; the core then fails the
   start or the operation, never half-starts. */
void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align,
                      RDCU_SIZE boundary, RDCU_DEVADDR *devaddr);

/* Gives it back; called only after the controller is proven to have
   stopped reading it, or not at all. Context: work. May wait. Cannot
   fail. */
void RdcuSvcDmaFree(RDCU_HOST *host, void *p, RDCU_SIZE size);

/* The core could not prove the controller stopped mastering or could
   not safely release a private schedule: the host keeps every block RdcuSvcDmaAlloc gave this controller for the rest of
   the run. The core has closed its own admission first. Covers the
   controller's own allocations only, not client pages. Kept past the
   host's unload too: a host whose memory goes back to the system when it
   ends keeps it where it can, or stops the controller mastering by a means
   of its own, and logs which (record 0015).
   Context: any. Never waits. Cannot fail. */
void RdcuSvcDmaKeep(RDCU_HOST *host);

/* Turns off the controller's bus mastering (bit 2 of its PCI Command
   register, or a means of the host's own), so that a controller that no
   longer answers its registers cannot write memory the core is about to
   give back (record 0018; maintainers: "Fence, then abort
   (Recommended)"). RDCU_OK when the function no longer masters: the bit
   reads 0 after the write, or the function is gone from the bus; an error
   when the host could not, and the core then keeps that memory.
   Context: work; lock not held. May wait. Added in 0.2. */
RDCU_STATUS RdcuSvcBusMasterOff(RDCU_HOST *host);

/* ---- Locks (choice 4 (b); G3 decided: "Add them to the contract") -- */

/* The controller lock: mutual exclusion over one controller's schedules,
   rings and transfer state among deferred and work contexts. Created by
   the host before RdcuCtlStart and owned by it. It does not exclude the
   interrupt entry. Outermost of the contract's locks; never two
   controller locks at once.
   With it held the core calls only: RdcuSvcStall, RdcuSvcClockMs,
   RdcuSvcClockFine, RdcuSvcClockUnits, RdcuSvcRetryFacts (0.27),
   RdcuSvcKick, RdcuSvcWakeWork, RdcuSvcDeferAt,
   RdcuSvcTickWant, RdcuSvcEventSet, RdcuSvcEventReset (G2),
   RdcuSvcDevRequestsIdle, RdcuSvcXhciSuspRead, RdcuSvcXhciSuspCommit,
   RdcuSvcLogLine, the atomic operations, RdcuSvcIrqSync, the register
   accessors, the poll or staging lock, the timer lock (0.13), and the
   xHCI test leaf, TestClientPresent and TestCommandHeld services (0.36).
   The leaf is released before TestCommandHeld, which may take it. No
   completion callback runs under it.
   Context: deferred, work; no contract lock held on entry. Spins, never
   waits. Cannot fail. The token goes back to the matching unlock. */
RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host);
void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token);

/* The poll lock: the xHCI poller's state and the observations of its
   intervals and of the finer timer. Inside the controller lock, or alone;
   never the reverse; never with the staging lock. RdcuSvcIrqSync is not
   called with it held.
   The staging lock: staging's admission, its windows and its hold. Inside
   the controller lock, or alone; never the reverse; never with the poll
   lock; no copy runs under it.
   With either held the core calls only RdcuSvcStall, RdcuSvcClockMs,
   RdcuSvcKick, RdcuSvcLogLine, the register accessors, the atomic
   operations, RdcuSvcClockFine, RdcuSvcDeferAt, the timer lock (0.13),
   and the xHCI test leaf and TestClientPresent (0.36).
   Context: deferred, work. Spin, never wait. Cannot fail. Created by the
   host with the controller lock, before RdcuCtlStart. */
RDCU_TOKEN RdcuSvcPollLock(RDCU_HOST *host);
void RdcuSvcPollUnlock(RDCU_HOST *host, RDCU_TOKEN token);
RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host);
void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token);

/* The timer lock (0.13; record 0061, gap T1; record 0034, section 4.2):
   a core's table of logical timers, taken by an arm, a cancel and the
   table's run. The innermost lock: taken alone or inside the controller,
   poll or staging lock, never the reverse, and no lock of the contract is
   taken inside it. The xHCI test leaf cannot enclose it. With it held the core calls only RdcuSvcClockMs,
   RdcuSvcDeferAt and the atomic operations.
   Context: deferred, work. Spins, never waits. Cannot fail. Created by the
   host before RdcuCtlCreate, whose core may open its table (the xHCI
   core's adapter does). The token goes back to the matching unlock. */
RDCU_TOKEN RdcuSvcTimerLock(RDCU_HOST *host);
void RdcuSvcTimerUnlock(RDCU_HOST *host, RDCU_TOKEN token);

/* The serial hold (G15; decided, maintainers: "Accept all three"):
   whether dev's serial number is unique among every device the host
   presents, all controllers included; the answer holds until the unhold,
   and the core may take the controller lock inside the hold and decide on
   it. The outermost lock: acquired from work context with no contract
   lock held, with no wait anywhere in the held interval. A host that names
   no device by its serial answers unique and takes no lock.
   Context: work; no contract lock held on entry. Spins on the host's lock.
   Cannot fail. Returns RDCU_TRUE when unique. */
RDCU_BOOL RdcuSvcSerialHold(RDCU_HOST *host, RDCU_DEV *dev);
void RdcuSvcSerialUnhold(RDCU_HOST *host);

/* ---- Atomic operations (G1) -------------------------------------- */

/* On a 32-bit word of the core's own memory, aligned to 4, holding no
   pointer. Each is one indivisible step against every other context, the
   interrupt entry and other processors included, and a full barrier: the
   core's memory accesses before it complete before it, those after it
   start after it (an ask of rdcutbt.h is published and claimed by one
   exchange each, and what it carries is ordered by them). RdcuSvcAtomicAdd
   adds a delta of +1 or -1, no other
   (record 0025: a 386 has no indivisible add of any delta, and Windows
   98's kernel gives only the increment and the decrement), and returns
   the new value; another delta is the caller's error. RdcuSvcAtomicXchg
   stores value and returns the old one.
   Context: any; with any lock of the contract held or none. Never waits.
   Cannot fail. */
RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta);
RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value);

/* ---- The interrupt (G5) ------------------------------------------ */

/* Runs fn(context) once with this controller's interrupt entry excluded:
   no RdcuCtlInterrupt of the controller runs meanwhile, on any processor.
   fn runs in interrupt context (registers, counters, the pending word,
   the atomic operations; no lock) and its value is returned. Where no
   interrupt is connected, fn is called directly. Stores made inside fn
   are visible to every RdcuCtlInterrupt that starts after RdcuSvcIrqSync
   returns.
   Context: deferred, work; the controller lock held or not; never with the
   poll or staging lock held; never from step 4 of the stop order on.
   Never waits; spins at the interrupt's level for the length of fn.
   Cannot fail. */
RDCU_U32 RdcuSvcIrqSync(RDCU_HOST *host, RDCU_IRQ_FN fn, void *context);

/* Delivery moved from interrupt to polling at run time (choice 14 (b) in
   the form adopted for the work: the core moves and tells the host).
   The host keeps calling RdcuCtlDeferred on its period, kicks and
   RdcuSvcDeferAt deadlines. For UHCI, OHCI and EHCI the watchdog calls
   from RdcuCtlWork after a committed register mask. UHCI can still
   claim fatal causes when LEGSUP is owed. Command proof alone never
   triggers the call. The host may request NONE in work context and
   keeps the handler connected and eligible until NONE answers RDCU_OK
   or the power or teardown sequence closes the host gate.
   The xHCI handler stays connected until explicit RdcuCtlDelivery(NONE)
   returns and the host drains interrupts, or until close's disconnect
   and drain sequence. See rdcuxhc.h for its connected interval (0.26;
   record 0076). A move requested through RdcuCtlDelivery has no notice.
   Context: work with no contract lock held for those three cores.
   xHCI keeps the context of its poller. Never waits. Cannot fail. */
void RdcuSvcDeliveryPolled(RDCU_HOST *host);

/* ---- Time --------------------------------------------------------- */

/* Busy-waits at least us microseconds. Each call is short.
   Context: any. Never gives up the processor. Cannot fail. */
void RdcuSvcStall(RDCU_U32 us);

/* Waits at least ms milliseconds, unless the controller's cancel word is
   set, when it returns at once or as soon as the word is set. With a
   thread for work context, it gives up the processor; with none, it
   stalls and runs the deferred entry of the same controller between
   stalls (never a deferred run in progress, never RdcuCtlWork) within the
   call's time budget, and parks the work entry once the budget is spent
   (record 0007). A minimum is never reported elapsed early. No contract
   lock is held at it. With the cancel word set it returns cancelled at
   once and never parks. On the handle of a host interface (rdcutbt.h) the
   polls of an inline wait run the deferred entries of the host's USB
   controllers, and never an entry of rdcutbt.h.
   Context: work. May wait. Returns RDCU_WAIT_ELAPSED or
   RDCU_WAIT_CANCELLED. */
RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms);

/* A monotonic count of milliseconds, 32 bits, wrapping; its resolution is
   stated at start (RDCU_START.ClockResolutionMs), no coarser than 16 ms.
   It advances with interrupts disabled. The difference of two readings
   differs from the real time between them by less than one resolution
   step (0.8; record 0052, section 7.2): it holds for a count that floors
   real time to its step and for one that rounds it to the nearest step,
   and a core's elapsed-time rules rest on it (a difference of at least
   n + step means more than n ms passed).
   Context: any. Never waits. Cannot fail. */
RDCU_U32 RdcuSvcClockMs(void);

/* Elapsed complete units of exactly 2^20 times 100 ns, low 32 bits,
   modulo 2^32. Host-defined epoch stable for a running lifetime; advances
   across sleep and interrupt-off time. Adjustments may move either way;
   unsigned subtraction preserves corrections. Context: any, including
   controller lock held; never waits or acquires a contract lock; cannot
   fail. Added in 0.27 (record 0078). */
RDCU_U32 RdcuSvcClockUnits(void);

typedef struct RdcuRetryFacts {
    RDCU_U32 MessageLost;
    RDCU_U32 MessageBarred;
    RDCU_U32 MessageQueryReleased;
    RDCU_U32 MessageRemoval;
    RDCU_U32 Powered;
    RDCU_U32 SuspendedWhilePowered;
    RDCU_U32 Started;
    RDCU_U32 WindowLive;
    RDCU_U32 LifetimeAdmitted;
} RDCU_RETRY_FACTS;

/* Current host facts, each 0 or 1, all filled on every call. Context:
   work or deferred; controller lock held. Publications share that lock
   or caller-established lifetime exclusion. No wait, allocation, re-entry,
   contract lock acquisition or core call; no pointer retained. Added in
   0.27 (record 0078). */
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out);

/* A fine count for statistics only (G8; decided, maintainers: "Accept all
   three"): a 64-bit count as two 32-bit words, its rate stated at start
   (RDCU_START.FineRate, 0: none), and the id of the processor it was read
   on (0 where there is one). Counts read on two processors are not
   compared; nothing but statistics depends on it, except the connection
   manager's clock on a host that gives it one (rdcutbt.h, "The fine
   count").
   Context: any. Never waits. Zero words where the host has none. */
void RdcuSvcClockFine(RDCU_U32 *lo, RDCU_U32 *hi, RDCU_U32 *cpu);

/* ---- Deferred work and waiting ----------------------------------- */

/* Asks the host to run RdcuCtlDeferred for this controller soon.
   Idempotent. Safe to publish from interrupt context.
   Context: any. Never waits. Cannot fail. */
void RdcuSvcKick(RDCU_HOST *host);

/* Asks the host to run RdcuCtlWork for this controller soon. Idempotent;
   a wake made while the work entry runs or is parked is recorded and
   brings the next call forward, never lost (record 0007, 4.5).
   On a host with no thread the work entry is scheduled after the deferred
   run that asked for it has unwound, subject to the host's running and
   parked guard: never while RdcuCtlWork runs; called while parked, it
   resumes. An inline wait (RdcuSvcSleep or RdcuSvcEventWait stalling and
   polling within the call's budget) runs RdcuCtlDeferred of the same
   controller but never the work entry.
   Context: any. Never waits. Cannot fail. */
void RdcuSvcWakeWork(RDCU_HOST *host);

/* Asks for a run of RdcuCtlDeferred when ms milliseconds from now have
   passed (0: soon, as RdcuSvcKick). Only the earliest asked run is kept: a
   later ask never delays one due earlier. The run comes at the first of
   the host's ticks at or after the deadline, never before it; it may be
   late by a tick and by the host's scheduling. A run that comes for
   another reason may serve it; the core checks its own deadlines on every
   run against RdcuSvcClockMs. Not cancellable. No run after step 5 of the
   stop order. (G9; decided, maintainers: "One deadline service".)
   Context: any; with any lock of the contract held or none. Never waits.
   Cannot fail. */
void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms);

/* A request for timer resolution, not a deadline: the core would like the
   host's timer to fire every us microseconds while it holds the request,
   and gives it back with 0. At most one request per controller held. The
   host may ignore it, apply it later from a context of its own, or apply
   less; it never applies it inside the call. (G9.)
   Context: any; with any lock of the contract held or none. Never waits.
   Cannot fail. */
void RdcuSvcTickWant(RDCU_HOST *host, RDCU_U32 us);

/* An event a work context waits on, set from deferred context. Its storage
   is in the core's object. Its kind is stated once, at RdcuSvcEventInit,
   and kept for its life (xHCI98 uses both: its command event is
   synchronization, its EP0 event notification):
   RDCU_EVENT_SYNCHRONIZATION  a wait that returns signalled consumes the
                               signal: the event is not signalled after it,
                               and one waiter is released per set;
   RDCU_EVENT_NOTIFICATION     once set it stays set, every wait returning
                               signalled, until RdcuSvcEventReset.
   RdcuSvcEventInit makes it not signalled; a core that needs it set from
   the start calls RdcuSvcEventSet after it.
   Init, set, reset: any context; reset also with the controller lock held
   (G2), so that a waiter clears its event in the hold that reads the
   engine idle or submits. Never wait. Cannot fail. */
#define RDCU_EVENT_SYNCHRONIZATION  1UL
#define RDCU_EVENT_NOTIFICATION     2UL

void RdcuSvcEventInit(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 kind);
void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev);
void RdcuSvcEventReset(RDCU_HOST *host, RDCU_EVENT *ev);

/* Waits until ev is set, ms milliseconds pass or the cancel word is set,
   with the precedence cancelled over signalled over timed out. A return
   of signalled from a synchronization event has consumed the signal; from
   a notification event it leaves the event set. A return of timed out or
   cancelled leaves the event as it was. Where the host has no thread, it
   polls as RdcuSvcSleep does and parks the work entry beyond the call's
   budget. No contract lock is held at it. With the cancel word set it
   returns cancelled at once and never parks.
   Context: work. May wait. Returns RDCU_WAIT_SIGNALLED,
   RDCU_WAIT_TIMED_OUT or RDCU_WAIT_CANCELLED. */
RDCU_U32 RdcuSvcEventWait(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 ms);

/* Sets the controller's cancel word to reason (RDCU_CANCEL_STOPPING or
   RDCU_CANCEL_GONE) and wakes every wait of that controller. The core
   calls it when it reads the hardware gone; the host sets the same word
   on a surprise removal and before it stops a controller. The waits of
   RdcuCtlStop and RdcuCtlRelease are ended by gone, not by stopping.
   Context: any. Never waits. Cannot fail. */
void RdcuSvcWaitCancel(RDCU_HOST *host, RDCU_U32 reason);

/* Reads the cancel word: RDCU_CANCEL_NONE, _STOPPING or _GONE.
   Context: any. Never waits. Cannot fail. */
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host);

/* ---- PCI configuration (choice 12 (a); G10) ----------------------- */

/* This controller's configuration space, by offset; length 1, 2 or 4, or
   a run of bytes. *moved is the bytes moved. A caller that needs the
   whole length treats a shorter transfer as a failure. On a failed read
   the buffer is zeroed.
   Context: work. May wait. Returns RDCU_OK, RDCU_E_SHORT or an error. */
RDCU_STATUS RdcuSvcPciRead(RDCU_HOST *host, RDCU_U32 offset, void *buffer,
                           RDCU_U32 length, RDCU_U32 *moved);
/* A PCI write dispatched through a route that supplied neither a count
   nor a failure can return RDCU_E_PCI_UNCOUNTED with *moved zero. A core
   must verify the affected register before treating that write as complete.
   Context: work. May wait. */
RDCU_STATUS RdcuSvcPciWrite(RDCU_HOST *host, RDCU_U32 offset,
                            const void *buffer, RDCU_U32 length,
                            RDCU_U32 *moved);

/* Optional (G10; decided, maintainers: "Two optional services"). Another
   PCI function's configuration space, read only, by bus address (bus 0 to
   255, device 0 to 31, function 0 to 7): for a chipset's own functions,
   never to drive another device; and, for the hot plug's handle
   (rdcutbt.h, RDCU_PCIHP; record 0059, section 6.2), the ports the host
   granted it and every function below them. It succeeds only when the
   whole length was read; on failure the buffer is zeroed.
   Context: work. May wait. Returns RDCU_OK, RDCU_E_NOT_SUPPLIED where the
   host has no route, or an error. */
RDCU_STATUS RdcuSvcPciReadAt(RDCU_HOST *host, RDCU_U32 bus, RDCU_U32 device,
                             RDCU_U32 function, RDCU_U32 offset,
                             void *buffer, RDCU_U32 length, RDCU_U32 *moved);

/* Optional (record 0059, section 6.2; contract 0.12): another function's
   configuration space written, for the hot plug's handle alone (rdcutbt.h,
   RDCU_PCIHP): the ports the host granted it and the functions below them,
   nothing else. Length 1, 2 or 4 at an offset aligned to the length; it
   succeeds only when the whole length was written. On failure the write may
   have taken effect: the caller takes the register as unknown. Length 0
   writes nothing and answers whether the host has the route (question
   1208). A host that links no hot plug handle need not define it.
   Context: work. May wait. Returns RDCU_OK, RDCU_E_NOT_SUPPLIED where the
   host has no route, RDCU_E_PARAM for a length or offset not allowed, or
   an error. */
RDCU_STATUS RdcuSvcPciWriteAt(RDCU_HOST *host, RDCU_U32 bus, RDCU_U32 device,
                              RDCU_U32 function, RDCU_U32 offset,
                              const void *buffer, RDCU_U32 length,
                              RDCU_U32 *moved);

/* Optional (G10). A window of physical memory that is not one of the
   controller's BARs, below 4 GB, mapped uncached for one run of the core's
   code and unmapped by the core when the run ends; reached with the
   register accessors.
   Context: work. May wait. RdcuSvcPhysMap returns RDCU_OK with *va, or
   RDCU_E_NOT_SUPPLIED where the host has no route, or an error;
   RdcuSvcPhysUnmap cannot fail. */
RDCU_STATUS RdcuSvcPhysMap(RDCU_HOST *host, RDCU_U32 address,
                           RDCU_SIZE length, volatile void **va);
void RdcuSvcPhysUnmap(RDCU_HOST *host, volatile void *va, RDCU_SIZE length);

/* ---- Client buffers (G18), optional ------------------------------- */

/* A CPU address for length bytes (at most 64 KiB) of xfer's client buffer
   from offset, for the core to copy through while it stages; valid until
   RdcuSvcXbufUnmap, which the core calls before the transfer's callback.
   When no mapping can be had now, the core retries later (RdcuSvcDeferAt)
   and fails the transfer after a stated time.
   Context: deferred, work; no lock of the contract held. Never waits.
   Returns RDCU_OK with *va, RDCU_E_BUSY (none now), or
   RDCU_E_NOT_SUPPLIED (staging is not offered on this host). */
/* For wide staged xHCI isochronous IN, the core writes successful
   Actual ranges through the writable CPU view before completion.
   Keep that view authoritative through completion and teardown. DMA
   unmap, flush or copy-back must preserve these writes, gaps, failed
   packets and the buffer tail. Controller DMA uses the private share. */
RDCU_STATUS RdcuSvcXbufMap(RDCU_HOST *host, RDCU_XFER *xfer,
                           RDCU_SIZE offset, RDCU_SIZE length, void **va);
void RdcuSvcXbufUnmap(RDCU_HOST *host, RDCU_XFER *xfer, void *va);

/* ---- The run-time store (G11; decided: "Accept all three") ------- */

/* Writes setting (an index of the table of settings) for keep:
   RDCU_KEEP_PERSISTENT returns RDCU_STORE_KEPT or RDCU_STORE_NOT_KEPT;
   RDCU_KEEP_BOOT is an atomic create-if-absent, written once per boot and
   never overwritten: RDCU_STORE_CREATED, RDCU_STORE_EXISTS or
   RDCU_STORE_FAILED.
   Context: work. May wait. */
RDCU_U32 RdcuSvcConfigPut(RDCU_HOST *host, RDCU_U32 setting,
                          RDCU_U32 value, RDCU_U32 keep);

/* Reads it back: RDCU_STORE_VALUE with *value, or RDCU_STORE_ABSENT,
   RDCU_STORE_INVALID or RDCU_STORE_FAILED. The core fails closed on each
   but a value read back as written. Context: work. May wait. */
RDCU_U32 RdcuSvcConfigGet(RDCU_HOST *host, RDCU_U32 setting,
                          RDCU_U32 keep, RDCU_U32 *value);

/* ---- Recovery (choice 7 (a)) -------------------------------------- */

/* The controller is declared failed. The core has made the transition
   before it calls this (masked, declared once, the reason and place
   recorded, a left command's debt held); the host's part is to wake the
   work entry, whose pre-pass phase runs the recovery, at the boundary the
   power gate's rule permits; never inside this notice. reason is the
   core's code (for xHCI its XHCI_WHY_* values; the published list of
   controller-qualified reasons is still open, record 0006, "Still
   open"); place may be RDCU_NULL.
   Context: any; lock not held. Never waits. Cannot fail. */
void RdcuSvcReportFailed(RDCU_HOST *host, RDCU_U32 reason,
                         const RDCU_FAIL_PLACE *place);

/* ---- Kept transfers (record 0038) -------------------------------- */

/* A transfer the core holds, its callback never to run (the ownership
   rule of the transfer description): told once, in place of its
   callback, never for a transfer whose callback runs. Before it the core
   has set Status to RDCU_E_KEPT and Actual to 0, and, when it held the
   transfer, asked a deferred run (RdcuSvcKick) so that the notice
   follows. xfer is the transfer itself or, where a core's record says
   so (today the executor's interim), a copy valid for the call only, its
   Context, Status, Actual and Core[1] the transfer's in either (the
   transfer description); the host finds its own request by Context, never
   by xfer's address. Either way the transfer the owner submitted, and the storage
   it is part of, stay retained: the interim's reuse of the owner's
   storage does not apply to it. Nothing of the transfer comes back to
   the owner, and the core neither completes nor tells it again, a halt
   seen later included.
   Context: deferred, from a deferred run, or work, from RdcuCtlRelease
   (the stop's step 6); no contract lock held; never at the same time as
   a callback or another notice of the controller. May not wait, and may
   not call into the controller except to read a status. Cannot fail.
   Added in 0.4. */
void RdcuSvcXferKept(RDCU_HOST *host, RDCU_XFER *xfer);

/* Once for each start that reached RdcuCtlRelease, from it, after the
   last RdcuSvcXferKept of that start, also when nothing was kept: the
   host knows that start's kept transfers whole. A start that failed makes
   neither call.
   Context: work, from RdcuCtlRelease; no contract lock held. Never
   waits. Cannot fail. Added in 0.4. */
void RdcuSvcKeptDone(RDCU_HOST *host);

/* ---- The host's steps inside the start and the stop (record 0039) - */

/* The points at which RdcuCtlStart and RdcuCtlStop hand the host its own
   step, in today's order: before the controller's reset (the host routes
   the connectors to the controller), before the interrupts are enabled
   (the host repairs the line's route, enables a line's INTx or makes a
   message delivery ready), and at the stop, after the halt or the fence
   (the host marks its lifetime not started, hands the connectors back
   and lets its power gate go). RDCU_STEP_HALTED marks that point in
   every stop and is no proof of a halt: a stop whose halt or fence
   failed, or that may not touch the registers, reaches it too. The proof
   is RdcuCtlStop's return, and memory kept for want of it is told by
   RdcuSvcDmaKeep. A host that uses RdcuCtlHalt must not take this step,
   or the stop's return, for a halt while such a call is still running
   (RdcuCtlHalt). Other values are reserved. */
#define RDCU_STEP_BEFORE_RESET  1UL
#define RDCU_STEP_BEFORE_ENABLE 2UL
#define RDCU_STEP_HALTED        3UL

/* Called by RdcuCtlStart at RDCU_STEP_BEFORE_RESET and then at
   RDCU_STEP_BEFORE_ENABLE, and by RdcuCtlStop at RDCU_STEP_HALTED, once
   each per call that reaches the point. Returns RDCU_OK, or an error that
   fails the start at that point (its unwind is the failed start's
   handshake, RdcuCtlStart); at RDCU_STEP_HALTED the value is ignored and
   the stop does not fail. A host with nothing to do at a point returns
   RDCU_OK. The host may not call into the controller from it except to
   read a status, and may not run the work entry.
   Context: work, from inside the entry; no contract lock held. May wait.
   Added in 0.5. */
RDCU_STATUS RdcuSvcCtlStep(RDCU_HOST *host, RDCU_U32 step);

/* ---- Presentation upcalls (G15) ----------------------------------- */

/* Each: work context, no lock of the contract held. The dev given is
   valid for the length of the upcall; the host keeps no pointer into it
   past RdcuSvcDevAbsent. From inside an upcall the host may make the
   core's synchronous work-context calls (RdcuDevControl, and the reads of
   serial and configuration, which since 0.11 are RdcuDevInfo's) and may
   not run the work entry. */

/* A device is ready for its driver: the host presents it. May wait.
   Returns RDCU_OK when it presented the device; RDCU_PRESENT_DEFERRED
   (0.18; record 0065, question 1361) when it presented nothing and the
   device stays enumerated, the core then owing no RdcuSvcDevAbsent for
   this presentation, as for a failure; any other status a failure. */
RDCU_STATUS RdcuSvcDevPresent(RDCU_HOST *host, RDCU_DEV *dev);

/* The device left or is dropped: the host withdraws what it presented.
   Returns 0 when nothing is left to wait for, otherwise a ticket that
   stays meaningful until RdcuSvcDevAbsentDone reports it done. Also from
   the stop's work context. May wait. Cannot fail. */
RDCU_U32 RdcuSvcDevAbsent(RDCU_HOST *host, RDCU_DEV *dev);

/* Whether the host has finished withdrawing what the ticket named.
   Never waits. Cannot fail. */
RDCU_BOOL RdcuSvcDevAbsentDone(RDCU_HOST *host, RDCU_U32 ticket);

#define RDCU_DEV_CLIENT_STARTED    0x1UL
#define RDCU_DEV_CLIENT_SUSPENDED  0x2UL
#define RDCU_DEV_CLIENT_BUSY       0x4UL

/* Observe the host's presented clients for this device. Work on the
   controller's serialized work sequence, with no contract lock held.
   The device belongs to host and remains live through the call. The
   host protects presentation lifetime during lookup and observation.
   Never waits, never takes a contract lock, never calls a core entry or
   completion, and retains no pointer. Does not reserve client state.
   Only the three state bits above may be set. No clients gives zero.
   If the facts cannot be established synchronously, clear STARTED
   and set BUSY. */
RDCU_U32 RdcuSvcDevClientState(RDCU_HOST *host, RDCU_DEV *dev);

/* No host request active or queued for this device. Deferred or work
   context, controller lock held; never waits, never retakes that lock,
   never takes another contract lock and never invokes a core entry or
   completion. Admission
   and host queue publication share this lock. The core checks its own
   queues and pipes beside this fact (record 0079, section 2.1). A host
   with no additional request queue answers true. */
RDCU_BOOL RdcuSvcDevRequestsIdle(RDCU_HOST *host, RDCU_DEV *dev);

/* The device's functions changed: the host presents them again. May wait.
   Returns a status. */
RDCU_STATUS RdcuSvcDevRefunction(RDCU_HOST *host, RDCU_DEV *dev);

/* The controller stops: the host may keep dormant any device it presents
   for this controller, to be found again when it starts. From its return
   the host keeps no RDCU_DEV of a device it kept and calls no entry with
   one (0.18; record 0065, question 1361). The core then tells every
   device still presented absent, as at any stop, kept or not (0.21;
   record 0065, question 1414): the host answers 0 for a device it kept
   and withdraws nothing of it, and withdraws a device it did not keep as
   for any absence, whose handle it held until then. The core may then
   free or reuse every record, and presents a device it finds again after
   the next start through RdcuSvcDevPresent with the handle it gives then.
   May wait. Cannot fail. */
void RdcuSvcDevDormantAll(RDCU_HOST *host);

/* A port reset's three steps (0.11; record 0057, section 5, P5; question
   1117), called by RdcuDevReset of kind RDCU_RESET_PORT, inside it, on
   its thread, for the device dev: Begin and End once each for a reset
   admitted (not one refused RDCU_E_BUSY), Restore once only when the
   drain, the port reset and the configuration's setting succeeded. A host with several functions on
   the device tells each, as rdc-usb-function-drivers' RdcuClDevReset has it:
   at the beginning in the order bound with the function that asked the
   reset last, at the restore in the order bound, stopping at the first
   that fails, at the end each. A reset of kind RDCU_RESET_CYCLE calls
   none of the three: the device's absence notice and a new device's
   presentation stand for them.
   Begin: the gate is closed before Begin is called (the device layer's
   heading, above, says what it refuses); inside Begin the host's own
   RdcuXferCancel, RdcuXferCancelRequest, RdcuXferCancelOne (0.18) and
   RdcuPipeClose of the device's pipes pass it. The core then drains and
   closes every pipe of the device,
   resets the port and sets the configuration again, every interface at
   alternate 0; a core declaring the endpoint-preserving port reset
   (RdcuDevReset, 0.23) instead keeps the pipes' endpoints and restores the
   alternates its interfaces had, and a cycle closes every pipe always.
   Restore: called only when that step succeeded, still gated: the host
   selects its alternates and opens its pipes (RdcuDevSelectAlt,
   RdcuPipeOpen and RdcuDevControl pass the gate), its transfers refused
   RDCU_E_REFUSED until the end. An answer other than RDCU_OK fails the
   reset with that status.
   End: the gate is lifted; status is RdcuDevReset's answer. On RDCU_OK
   the device's transfers are admitted again; on any other the host closes
   what it opened.
   Context: work, inside RdcuDevReset; no lock of the contract held. May
   wait. Begin and End cannot fail. */
void RdcuSvcDevResetBegin(RDCU_HOST *host, RDCU_DEV *dev);
RDCU_STATUS RdcuSvcDevResetRestore(RDCU_HOST *host, RDCU_DEV *dev);
void RdcuSvcDevResetEnd(RDCU_HOST *host, RDCU_DEV *dev, RDCU_STATUS status);

/* ---- Log ---------------------------------------------------------- */

/* One finished line of ASCII text, a bounded enqueue: the host copies it
   or drops it and never waits on a sink inside the call; the core counts
   what it dropped (RDCU_FALSE: dropped).
   Context: any. Never waits. */
RDCU_BOOL RdcuSvcLogLine(const char *text);

/* ---- Registers (choice 13) ---------------------------------------- */

/* A read or write of a register window (RDCU_WINDOW.Base, or a window of
   RdcuSvcPhysMap) at a byte offset, in program order among the
   accessors; the core's writes to DMA memory are visible to the
   controller before a doorbell or list-link write that follows them.
   Port I/O at an I/O window's ports. Context: any. Never wait. Cannot
   fail.
   A host defines them as functions, or, with RDCU_REG_INLINE defined
   before this file, takes the inline memory forms below (port I/O stays
   functions). */
#if defined(RDCU_REG_INLINE)
#define RdcuSvcRegRead8(b, o)       (*(volatile RDCU_U8  *)((volatile RDCU_U8 *)(b) + (o)))
#define RdcuSvcRegRead16(b, o)      (*(volatile RDCU_U16 *)((volatile RDCU_U8 *)(b) + (o)))
#define RdcuSvcRegRead32(b, o)      (*(volatile RDCU_U32 *)((volatile RDCU_U8 *)(b) + (o)))
#define RdcuSvcRegWrite8(b, o, v)   (*(volatile RDCU_U8  *)((volatile RDCU_U8 *)(b) + (o)) = (RDCU_U8)(v))
#define RdcuSvcRegWrite16(b, o, v)  (*(volatile RDCU_U16 *)((volatile RDCU_U8 *)(b) + (o)) = (RDCU_U16)(v))
#define RdcuSvcRegWrite32(b, o, v)  (*(volatile RDCU_U32 *)((volatile RDCU_U8 *)(b) + (o)) = (RDCU_U32)(v))
#else
RDCU_U8 RdcuSvcRegRead8(volatile void *base, RDCU_U32 offset);
RDCU_U16 RdcuSvcRegRead16(volatile void *base, RDCU_U32 offset);
RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 offset);
void RdcuSvcRegWrite8(volatile void *base, RDCU_U32 offset, RDCU_U8 value);
void RdcuSvcRegWrite16(volatile void *base, RDCU_U32 offset, RDCU_U16 value);
void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 offset, RDCU_U32 value);
#endif
RDCU_U8 RdcuSvcIoIn8(RDCU_U32 port);
RDCU_U16 RdcuSvcIoIn16(RDCU_U32 port);
RDCU_U32 RdcuSvcIoIn32(RDCU_U32 port);
void RdcuSvcIoOut8(RDCU_U32 port, RDCU_U8 value);
void RdcuSvcIoOut16(RDCU_U32 port, RDCU_U16 value);
void RdcuSvcIoOut32(RDCU_U32 port, RDCU_U32 value);

/* ================================================================== */
/* The entries: defined by the front, called by the host              */
/* ================================================================== */

/* The front of several cores (0.10; record 0056, question 487; record
   0057, section 4). One image may link several cores. Each entry below is
   defined once, by the front in src/common: RdcuCtlCreate chooses a core
   by the identity, and every entry given an RDCU_CTL, RDCU_DEV or
   RDCU_PIPE calls the member for that entry in its core's table (named as
   the entry less its prefix Rdcu: CtlStart for RdcuCtlStart) through the
   handle's head (the handles, above). RdcuCoreVersion, the log's entries
   and RdcuCoreHooks are the front's alone, in no core's table.
   Each core gives one const table of its entries, RDCU_CORE, whose form
   is private to the front and the cores (rdcucore.h, which no host
   includes); a host names a table and never reads it. The image (the
   host's program, driver or VxD that links the cores) defines
   RdcuCoreList: the tables of the cores it links, ended by RDCU_NULL,
   never changed after the image loads; for example
       const RDCU_CORE *const RdcuCoreList[] =
           { &RdcuCoreEhci, &RdcuCoreOhci, &RdcuCoreUhci, RDCU_NULL };
   So one object of the front serves every image, and an image links no
   core it does not list. A list holds one table of a class; were there
   two, the front would take the first. The list is read by the front in
   RdcuCtlCreate. */
typedef struct RdcuCore     RDCU_CORE;

extern const RDCU_CORE RdcuCoreUhci;    /* src/uhci */
extern const RDCU_CORE RdcuCoreOhci;    /* src/ohci */
extern const RDCU_CORE RdcuCoreEhci;    /* src/ehci */
extern const RDCU_CORE RdcuCoreXhci;    /* src/xhci */
extern const RDCU_CORE *const RdcuCoreList[];   /* defined by the image */

/* The contract version the core was built for, RDCU_CONTRACT_VERSION.
   Context: any. */
RDCU_U32 RdcuCoreVersion(void);

/* Creates the core's state for one controller the host has admitted,
   once, before its first attempted start (record 0006, choice A, "The
   core's state outlives a start"): allocated through RdcuSvcMemAlloc,
   initialized whole, host bound to it and passed to every service from
   then on. No hardware is touched and nothing is scheduled. *ctl receives
   the state; on failure it is RDCU_NULL and nothing is left acquired. The
   state's size is the core's own.
   id is the controller's identity, the one every RdcuCtlStart of ctl
   then gives in RDCU_START.Id (0.10; record 0057, section 4). The front
   takes the table of RdcuCoreList whose class equals id->Class and calls
   its CtlCreate; with none, RDCU_E_NOT_SUPPLIED. A core may refuse an
   identity of its class that it does not serve, with RDCU_E_NOT_SUPPLIED
   too (the EHCI core the AMD-8111's, record 0056, G-a). Either way
   nothing is allocated. An id of RDCU_NULL is RDCU_E_PARAM. id is read
   during the call only.
   Context: work; no contract lock held. May wait. */
RDCU_STATUS RdcuCtlCreate(RDCU_HOST *host, const RDCU_PCI_ID *id,
                          RDCU_CTL **ctl);

/* Base, PerDevice, PerBulkPipe and PerIntPipe count 4 KiB pages. Each
   allocation run is rounded separately, including its alignment and
   boundary losses. Align and Boundary are the largest requirements in
   bytes. Margin counts extra pages for fragmentation. */
typedef struct RdcuDmaNeed {
    RDCU_U32 Base;
    RDCU_U32 PerDevice;
    RDCU_U32 PerBulkPipe;
    RDCU_U32 PerIntPipe;
    RDCU_U32 Align;
    RDCU_U32 Boundary;
    RDCU_U32 Margin;
    RDCU_BOOL Exact;
} RDCU_DMA_NEED;

/* Work context, no lock, after create and serialized with start, stop and
   destroy. Never waits or writes registers. Before mapping the registers
   the core gives its class's worst case (Exact false). After start it
   gives this controller's figures (Exact true), or RDCU_E_GONE if the
   controller no longer answers. A core without the query always gives
   the front's class bound (Exact false, no hardware access).
   Base covers start from an empty page range. The device, pipe and
   fragmentation terms are sizing estimates. After OHCI start with
   RdcUsbIsoQueueMs enabled, PerIntPipe covers the largest isochronous
   reservation: 513 ITDs and one ED share five pages of 32-byte blocks.
   After EHCI start with RdcUsbIsoQueueMs enabled, PerIntPipe includes
   the largest high-speed isochronous ring for that setting, with at
   least four pages for a split ring and at most 64 pages.
   A device or pipe allocation may still fail. Both pointers are required (RDCU_E_PARAM otherwise). */
RDCU_STATUS RdcuCtlDmaNeed(RDCU_CTL *ctl, RDCU_DMA_NEED *need);

/* Starts the controller whose state RdcuCtlCreate made: start gives its
   identity, its windows, its interrupt mode, its pushed configuration and
   the host's capabilities; *started receives what the core states back.
   It allocates and frees no controller state: what a start resets and
   what it keeps of the state is the core's stated inventory, never the
   whole state zeroed. On failure it unwinds what it acquired, retaining
   only what the DMA-safety rules require (choice 6), and leaves ctl valid
   for RdcuCtlDestroy; another start is allowed only where those retained
   obligations stay safe. A settings table that omits a required setting
   fails it with RDCU_E_PARAM (the table of settings, above); so does a
   start whose Size is smaller than the RDCU_START the core was built
   with, nothing touched (0.8; record 0057, step 4b: the structure grows
   at its end). Before it the
   host has created the controller, poll and staging locks and cleared the
   cancel word. Inside it the core calls RdcuSvcCtlStep at
   RDCU_STEP_BEFORE_RESET and RDCU_STEP_BEFORE_ENABLE.
   A failed start (record 0039, section 3.5): the core has stopped the
   controller (retaining its memory through RdcuSvcDmaKeep when the halt
   is not proven), closed the poller and shut the controller's timers.
   A polled UHCI start without a handler that logs "PIRQ unproven after
   LEGSUP takeover" leaves the line unprotected from the host's point
   of view. The core tried three times and still owes the mask.
   If an EHCI takeover PCI write fails, start leaves the operational
   registers alone and release keeps memory when halt cannot be proved.
   Before returning, the core masks any interrupt source it armed and
   logs the first failure of an owed mask with the controller identity.
   UHCI retries an owed mask up to three times in addition to the enable
   unwind, while the host still supplies exclusion. Persistent PCI refusal
   can leave PIRQ enabled with USBINTR already masked. In that case only
   HSE and HCPE can still assert through PIRQ. These fatal causes halt
   UHCI, and a halted UHCI raises no new transaction cause.
   After a failed start returns, the host calls neither RdcuCtlDelivery
   nor RdcuCtlStop. The core calls no RdcuSvcIrqSync after it returns.
   It leaves its DMA memory and staging to RdcuCtlRelease. The host hands
   back the connectors it routed at RDCU_STEP_BEFORE_RESET, disconnects
   the interrupt and waits out every RdcuCtlInterrupt, calls
   RdcuCtlClose, drains its delivery and calls RdcuCtlRelease. A failed
   start accepted no transfer and makes neither RdcuSvcXferKept nor
   RdcuSvcKeptDone. After RDCU_OK, a step of the host's own that fails
   later is undone by the whole stop order.
   Context: work; no contract lock held; the host holds its power gate.
   May wait. */
RDCU_STATUS RdcuCtlStart(RDCU_CTL *ctl, const RDCU_START *start,
                         RDCU_STARTED *started);

/* The interrupt entry: acknowledges; returns RDCU_TRUE when the interrupt
   was this controller's; kicks if work is owed. It touches only the
   controller's registers, the core's counters, one pending word published
   to the deferred entry by an atomic exchange, and words of the
   controller's own DMA memory its specification has the driver write on
   acknowledge, each named in the controller core; a DMA word it writes is
   written before the pending word that reports it (choice 10 (a)). It
   takes no lock and never waits. Other entries of the controller may be
   running on another processor.
   The poll path (0.8; record 0057, step 4b; record 0049, section 5.3):
   a host may also call it from its poll path, immediately before
   RdcuCtlDeferred and in that order, under the same exclusion as its
   handler, but only while the core is told polled: started with
   RDCU_IRQ_NONE, or after RdcuSvcDeliveryPolled was called or
   RdcuCtlDelivery to RDCU_IRQ_NONE returned RDCU_OK, and before a call
   switches delivery on. UHCI declines without reading USBSTS while its
   line is closed. While delivery is live every call is the handler's,
   and the core counts each RDCU_TRUE as a claim. For UHCI, OHCI and EHCI
   the watchdog reads those claims from RdcuCtlWork.
   Context: interrupt. */
RDCU_BOOL RdcuCtlInterrupt(RDCU_CTL *ctl);

/* The host's own move of the controller's delivery (records 0057 and
   0109). For UHCI, OHCI and EHCI, RDCU_IRQ_NONE is accepted for a
   present controller even after failure or stop. The PCI masks are
   attempted first without the lock, then the register enables are cleared
   and verified inside RdcuSvcIrqSync with the controller lock held.
   With RDCU_CAP_INTX_OWNED the core sets and verifies PCI Command
   Interrupt Disable on each quiesce of a controller started in LINE
   or MESSAGE or with a source mask owed. A proven polled takeover with
   no mask owed leaves the bit alone. So does a MESSAGE start's retry
   of a mask that a failed UHCI or OHCI power stop could not attempt
   because an admitted halt had not left. That retry verifies the
   source masks alone. RDCU_OK means the core proved
   all applicable source masks, including UHCI LEGSUP. RDCU_E_FAILED
   means a source mask remains owed, including a PCI Command proof
   owed by a failed power transition. The core keeps an applied
   Interrupt Disable bit set and logs it with the owed source mask.
   The core logs the controller and failed proofs once per owed mask.
   The handler remains eligible for causes whose source masks are owed
   even when Command reads back set. Pending causes with a proven source mask are left for
   the poll. The core does not call
   RdcuSvcDeliveryPolled for this request. A kept suspend with a mask
   owed answers RDCU_E_BUSY. A present controller also answers RDCU_E_BUSY
   to NONE after RdcuCtlClose or when not started (created and never
   started, or released), with no register or PCI access, interrupt
   synchronization or change to any owed mask.
   The start's interrupt mode requires the handler connected first and
   a usable running controller. Before a switch back to LINE, any
   source masks still owed behind a verified PCI Command gate must be
   settled. The PCI part is then enabled first with no lock held,
   including clearing and verifying PCI Command Interrupt Disable for
   LINE under the grant, at start and on this switch. MESSAGE switch-on
   and resume leave the bit alone. After moving to NONE before Dx the
   host requests LINE after D0. The register enables and live mode
   follow inside RdcuSvcIrqSync with the controller lock held. A running controller
   gets a kick after a completed switch.
   RDCU_E_PARAM means the mode is unsupported. For UHCI, OHCI and EHCI,
   delivery returns RDCU_E_GONE only for a controller marked gone or
   retired. RDCU_E_BUSY also covers a switch on requested while stopped,
   failed or suspended. RDCU_E_FAILED also covers an enable that could
   not be verified. After RDCU_E_FAILED from NONE, the host should
   keep the interrupt connected unless its teardown requires disconnect.
   Later NONE calls and the stop retry an owed mask while the register
   window is available. After a register-free stop during UHCI or OHCI
   sleep, NONE answers RDCU_E_FAILED without register or PCI access.
   After stop, NONE answers RDCU_OK for proven source masks or
   RDCU_E_FAILED when a source mask remains owed on a present controller.
   If an admitted halt outlasts a failed UHCI or OHCI power stop's drain,
   NONE answers RDCU_E_FAILED without register or PCI access until the
   halt exits. A later NONE can then retry the mask. Follow
   RdcuCtlStop's final retry and reporting rule before step 4
   (disconnect, then RdcuCtlClose).
   Context: work, no contract lock held, serialized with RdcuCtlWork,
   the power entries, start and stop. Takes no sleep of its own. Its PCI
   configuration services may wait. */
RDCU_STATUS RdcuCtlDelivery(RDCU_CTL *ctl, RDCU_U32 mode);

/* Drains events, retires transfers, runs their callbacks outside the
   lock, and serves every due logical timer, so a timer's callback runs in
   deferred context, never concurrently with another deferred run of the
   same controller. Called after an interrupt, on a kick, on an
   RdcuSvcDeferAt deadline and on the host's periodic tick, also while the
   work entry is parked. After RdcuCtlClose it returns at once.
   Context: deferred; the controller lock not held on entry. */
void RdcuCtlDeferred(RDCU_CTL *ctl);

/* Port and hub service, enumeration, recovery (in the work entry's
   pre-pass phase, which runs inside the host's power gate and takes no
   gate of its own: record 0039, question 140), cancellation: everything that waits. Returns RDCU_WORK_IDLE (call again on
   RdcuSvcWakeWork, and at the latest after RDCU_STARTED.WorkPeriodMs),
   RDCU_WORK_PASS_DONE (call again at or after *not_before, or sooner on a
   wake) or RDCU_WORK_PARKED (a sequence waits; *not_before is the earliest
   its wait can end; call again at or after it, or sooner on a wake or an
   event set for that wait). *not_before is an RdcuSvcClockMs value. A call
   before a minimum delay has passed returns RDCU_WORK_PARKED again.
   With the cancel word set the entry retries nothing and sends nothing
   more to the controller, except that one watchdog look or register
   mask admitted before cancellation became visible may still complete.
   That mask is the stop's own first register step. The watchdog
   checks cancellation again in work context before the PCI masks. The
   entry leaves owned what the controller may own until the stop's
   proof and returns RDCU_WORK_IDLE within a bound the core states.
   The host holds its power gate from the call that starts a pass to the
   one that returns PASS_DONE or IDLE, across every PARKED return between;
   it never calls this while it runs; called while parked, it resumes.
   Context: work; no contract lock held. May wait. */
RDCU_U32 RdcuCtlWork(RDCU_CTL *ctl, RDCU_U32 *not_before);

/* Save and stop; restore or restart. UHCI, OHCI and EHCI support retained
   sleep. A core without the power entries may answer RDCU_E_NOT_SUPPLIED.
   UHCI and OHCI return RDCU_OK after a completed transition, RDCU_E_BUSY
   outside its running or sleeping state, and RDCU_E_GONE for a removed
   controller. After successful suspend the host may remove register
   power. Restore D0 and PCI configuration before resume. Resume leaves
   delivery masked until the host selects it. For UHCI and OHCI, MESSAGE
   resume and the internal failure stop of either entry leave PCI
   Command bit 10 alone. The host starts neither while it holds its power gate for a pass
   (record 0007).
   When a power entry makes the stop's steps 1 to 3, the host follows
   RdcuCtlStop's pre-disconnect rules, then disconnects and continues
   through RdcuCtlRelease. An already completed stop needs no repeat.
   RdcuCtlResume's RDCU_E_LOST (0.8; record 0057, step 4b; record 0042,
   section 3.3) means the controller lost its state in sleep and the
   internal stop proved the halt. The host can start it again after
   release. RDCU_E_FAILED can also follow a proven halt. Query an owed
   mask with delivery NONE as for stop. An unproven halt separately
   causes RdcuSvcDmaKeep. The host keeps that memory and starts no
   controller whose halt remains unproven. If a UHCI or OHCI host halt
   admitted before the failure does not drain within the stop's bound,
   the internal stop keeps DMA without register access. Delivery NONE
   can retry the owed masks after that halt caller leaves.
   Context: work; no other work entry of the controller running. May
   wait. */
RDCU_STATUS RdcuCtlSuspend(RDCU_CTL *ctl);
RDCU_STATUS RdcuCtlResume(RDCU_CTL *ctl);

/* The stop order's steps 1 to 3 (choice 8 (a)): admission closed, the
   hardware stopped or fenced, the transfers retired. For a present UHCI,
   OHCI or EHCI, step 2 quiesces the source as for delivery NONE before
   halting, including the stops on suspend or resume failure. Keep
   interrupt exclusion available through this step. Mask failure leaves
   a mask owed and the stop's return still reports the halt proof.
   A present UHCI or OHCI stopped during retained sleep with its
   register window closed retires software-held requests without
   accessing the controller. It returns RDCU_FALSE and keeps active
   DMA because it cannot perform the powered halt. Final delivery NONE
   leaves the mask owed and answers RDCU_E_FAILED. A stop of a present
   controller after D0 restoration and before RdcuCtlResume is outside
   the contract. The host must call RdcuCtlResume first, which masks the
   sources again. The stop as gone is for a controller that really is
   gone: it masks nothing, so on one still present it can leave the
   interrupt asserted with no handler.
   Under RDCU_CAP_INTX_OWNED the stop sets and reads back Interrupt
   Disable on each quiesce of a controller started in LINE or MESSAGE
   or with a source mask owed. Watchdog moves and failed-start unwind
   use the same rule. A polled start with a proven takeover and no
   mask owed leaves bit 10 alone. Under MESSAGE so does the internal
   stop of a failed UHCI or OHCI power entry (RdcuCtlResume, above, and
   RdcuCtlDelivery for its deferred retry), which verifies the source
   masks alone. A verified bit 10 supplements the
   source masks. The core keeps any unproven source mask owed and its
   eligible claims available even when bit 10 reads back set.
   While teardown can wait, keep the handler connected after a failed
   mask. When teardown must disconnect a present UHCI, OHCI or EHCI,
   retry RdcuCtlDelivery(NONE) once after stop with the handler still
   connected. If it still answers
   RDCU_E_FAILED, report the unproven mask before disconnect. For a
   PCI-only refusal, the register half is already masked and the host
   reports that its PCI configuration service refused the write. With
   UHCI only HSE and HCPE can still assert through PIRQ in that case.
   These fatal causes halt UHCI, and a halted UHCI raises no new
   transaction cause.
   gone: the hardware is no longer there and its source is not accessed. Returns RDCU_TRUE when the halt was proven; otherwise
   the core has called RdcuSvcDmaKeep and holds what choice 6 holds, each
   transfer so held told through RdcuSvcXferKept by a deferred run or by
   RdcuCtlRelease. A
   halt is not proven by gone, nor by a wait ended by gone, nor by a
   register read as all ones.
   Before it the host has set the cancel word to stopping (or gone) and
   called RdcuCtlWork until it returned RDCU_WORK_IDLE; it runs no work
   entry of the controller after it except a delivery NONE retry before
   step 4, and, on a host with a thread, joined
   that thread before it took its power gate for this call. While an xHCI
   enumeration worker exists, the host clears ThreadRunning only after
   joining it, under the controller lock. HcdEnumDetach reads ThreadRunning
   under that lock as a join marker (record 0050, question 1014). Only gone
   ends RdcuCtlStop's waits. It calls RdcuSvcCtlStep at RDCU_STEP_HALTED
   after the halt or the fence, proven, failed or left out of a
   register-free stop, and before the first transfer is retired.
   Context: work. May wait. */
RDCU_BOOL RdcuCtlStop(RDCU_CTL *ctl, RDCU_BOOL gone);

/* Halts the controller now and waits for the halt with a bound, from a
   thread of the host's while another entry of the same controller may be
   running on another thread (the work entry held mid-request at the
   host's shutdown; record 0018, section 7; rdc-usb-windows's question
   113). It takes no lock of the contract's, touches only the command and
   status registers, frees nothing and ends no transfer. RDCU_TRUE when
   the halt was seen: the host may then end what it holds on the
   controller with an error. RDCU_FALSE otherwise, and the core has called
   RdcuSvcDmaKeep: the host leaves what it holds pending. A transfer the
   core told kept (RdcuSvcXferKept) is never the host's to end, halt seen
   or not. Not at the same
   time as the controller's start, stop, release or another RdcuCtlHalt.
   A power entry can fail while the call runs, and its internal stop
   waits for the call with a bound alone. Until the call returns it can
   still read and write the registers, whatever that stop reported: the
   host keeps the controller powered and its register window mapped, and
   does not treat the controller as halted, RDCU_STEP_HALTED included.
   Context: work or the host's own thread; stalls, does not sleep. Added
   in 0.2. */
RDCU_BOOL RdcuCtlHalt(RDCU_CTL *ctl);

/* Between RdcuCtlStop and RdcuCtlRelease the host disconnects the
   interrupt and waits out every RdcuCtlInterrupt (step 4; the poller was
   closed and every RdcuSvcIrqSync caller returned before it), then calls
   this: from its return an RdcuCtlDeferred returns at once, and the core
   asks no RdcuSvcKick, RdcuSvcWakeWork or RdcuSvcDeferAt. Then the host
   discards what it owes and waits until no run is queued or running, and
   gives back a held RdcuSvcTickWant (step 5).
   Context: deferred, work (0.13: a core may take the timer lock in it,
   as the xHCI core's closes its table; before, any). Never waits. */
void RdcuCtlClose(RDCU_CTL *ctl);

/* Step 6: runs any completion still queued (from this work context, when
   no deferred run can be running), then tells any kept transfer still
   queued and calls RdcuSvcKeptDone once (record 0038), frees the DMA
   memory when it is safe to release, releases the start's resources
   and calls no service for the controller until a later RdcuCtlStart,
   RdcuCtlBiosReturn or RdcuCtlDestroy. ctl stays valid: neither freed nor
   invalidated. The host then unmaps the windows; a host that will call
   RdcuCtlBiosReturn keeps them mapped, and its services for the
   controller given, until its last such call has returned (0.8; record
   0057, step 4b).
   For UHCI, OHCI and EHCI the backend checks the halt and schedule
   again before reclaiming DMA or the detached state it can reference.
   Under RDCU_CAP_INTX_OWNED the core restores a changed Interrupt
   Disable bit to its saved value at the end of release, after the
   backend check and the drain of any completions it queued. This
   requires safe DMA. Reopening INTx also requires proven register and
   applicable LEGSUP masks. If that proof is owed or DMA is kept, it
   leaves the applied mask in place and logs it.
   A release refusal leaves them kept and calls RdcuSvcDmaKeep once for
   the run, if it was still owed. The host reports failure and does not
   start the controller again.
   After a failed start it runs no completion and makes neither
   RdcuSvcXferKept nor RdcuSvcKeptDone: it frees, or leaves kept, only
   what that start acquired (record 0039, section 3.5).
   Context: work. May wait. */
void RdcuCtlRelease(RDCU_CTL *ctl);

/* The outcome of RdcuCtlBiosReturn (record 0043, section 4.1; usbnt.h's
   USB_BIOS_* values). */
#define RDCU_BIOS_NOTIFIED      1UL     /* EHCI, xHCI: OS Owned cleared, the firmware's SMI on it enabled */
#define RDCU_BIOS_SILENT        2UL     /* EHCI, xHCI: OS Owned cleared, no SMI asked for */
#define RDCU_BIOS_TAKEN         3UL     /* OHCI: InterruptRouting set by the firmware */
#define RDCU_BIOS_NO_PROTOCOL   4UL     /* UHCI: reset and halted, the firmware not told */
#define RDCU_BIOS_NO_ANSWER     5UL     /* OHCI: no answer in the bound, the request left issued */
#define RDCU_BIOS_RESET_FAILED  6UL     /* the reset did not complete, nothing offered */
#define RDCU_BIOS_NOT_ACQUIRED  7UL     /* nothing owed to the firmware */
#define RDCU_BIOS_NO_CAPABILITY 8UL     /* EHCI, xHCI: no USB Legacy Support capability */
#define RDCU_BIOS_REFUSED       9UL     /* refused: nothing written, or, the controller found gone during the call, nothing more */

/* Gives the controller back to its firmware (0.8; record 0057, step 4b;
   record 0043): only where the controller goes back to the firmware (an
   unload, a shutdown or restart, a hand-over to another system's driver,
   a start that failed), never at a Plug and Play stop or rebalance, at a
   removal, or between a stop and the host's own fresh start (record 0043,
   section 4.2). Called after RdcuCtlRelease and before RdcuCtlDestroy or
   the next RdcuCtlStart, the interrupt disconnected, the windows still
   mapped and the host's services for the controller still given (see
   RdcuCtlRelease); the Command register put back from
   RDCU_START.PciCommand. Under RDCU_CAP_INTX_OWNED, UHCI, OHCI and
   EHCI restore Interrupt Disable before the offer when DMA is safe,
   using its saved value from before the first core Command write or
   from the given firmware record. An outstanding restore keeps that
   value across starts. If reopening INTx still lacks source mask
   proof, the applied mask stays in place and the offer is refused.
   *outcome receives RDCU_BIOS_*.
   Returns RDCU_OK with NOTIFIED, SILENT, TAKEN or NO_PROTOCOL
   (relinquished; or already relinquished since the last start, nothing
   written, the outcome kept), or with NOT_ACQUIRED or NO_CAPABILITY
   (nothing to relinquish); RDCU_E_TIMEOUT with NO_ANSWER (an OHCI request
   left issued, which a later call retries) or RESET_FAILED (nothing
   offered; a later call tries again); and, each with REFUSED,
   RDCU_E_REFUSED (marked gone, or reading all ones: before the first
   write nothing written; found during the call, after a write of its
   own, nothing more written), RDCU_E_BUSY (called outside the window
   above; nothing written) and RDCU_E_FAILED (the controller's memory
   kept, RdcuSvcDmaKeep; nothing written). Which functions of one PCI device go
   back together, and in what order of controller types, is the host's
   (record 0056, G-f): the core sees its own function alone.
   Context: work; no contract lock held. Stalls within the bounds record
   0043 states; never sleeps.
   A start given a firmware record (RDCU_START.Firmware, 0.25; record
   0073): the hand-back runs from the record's obligation with its PciCmd
   (and, for UHCI, its Legsup) as if this core had taken the controller
   from the firmware. For xHCI, while such an obligation is held but no
   start of this core has decoded the controller, it answers
   RDCU_E_REFUSED with REFUSED, nothing written, until a start decodes
   it. */
RDCU_STATUS RdcuCtlBiosReturn(RDCU_CTL *ctl, RDCU_U32 *outcome);

/* Fills *out with the controller's firmware record (0.25; record 0073,
   section 3): what this core owes the firmware and the values its
   hand-back would write back, for a host that hands the controller to a
   later owner, whose host gives the record as RDCU_START.Firmware. Changes
   nothing. Read after the core's last stop and release and before its
   RdcuCtlDestroy, which ends the obligation with the core's state, so that
   no two cores hold it at once. RDCU_E_PARAM for a null out; RDCU_E_REFUSED,
   nothing written, when no RdcuCtlStart has reached the controller since
   the create; RDCU_E_NOT_SUPPLIED from a core with no such entry.
   Context: work; no contract lock held. Never waits. */
RDCU_STATUS RdcuCtlBiosRecord(RDCU_CTL *ctl, RDCU_BIOS_RECORD *out);

/* Frees the core's state: before any start, after a failed start's
   cleanup, or after the last completed RdcuCtlStop, RdcuCtlClose, drain
   and RdcuCtlRelease; never in place of them, a surprise removal
   included. No entry, parked sequence (record 0007), callback or other
   reader may still reach the state. What a transfer held after an
   unproven halt still needs is retained until safe, for the rest of the
   run where necessary; for a transfer told kept (RdcuSvcXferKept), for
   the rest of the run. The host handle stays valid until it returns.
   Context: work; no contract lock held. May wait. */
void RdcuCtlDestroy(RDCU_CTL *ctl);

/* Optional (G13): the system is about to restart or power off; leaves the
   controller as the firmware or its next owner expects it, where the
   core's quirks say so. Not a stop: afterwards the host may call
   RdcuCtlStop or nothing; a host with no such moment never calls it.
   Returns RDCU_TRUE when it did anything.
   Context: work; no other entry of the controller running. May wait. */
RDCU_BOOL RdcuCtlShutdown(RDCU_CTL *ctl);

/* Copies the core's state for a diagnostic snapshot (G16; decided,
   maintainers: "Both stay"): the snapshot's image (0.24; record 0072;
   "The snapshot's image", below), its header and the core's body, the
   xHCI core's counter block in its layout as it stands (maintainers: "In
   the core, layout kept") behind the header. RDCU_E_PARAM, nothing
   written, for bytes RDCU_NULL, or, *bytes 0, for a buffer RDCU_NULL or
   a max below RDCU_SNAP_HEADER_BYTES. Otherwise RDCU_OK: the header
   whole, its NEEDED_BYTES the size of the whole image; the body's bytes
   up to max, none at or past it written, RDCU_SNAPF_CUT_BY_MAX set when
   the whole did not fit; *bytes the count written. RDCU_E_NOT_SUPPLIED,
   nothing written and *bytes 0, from a core that gives no image. The
   buffer is memory the host may touch with the
   controller lock held. The host calls it only between the controller's
   RdcuCtlCreate and RdcuCtlDestroy, and never while its RdcuCtlStart,
   RdcuCtlStop or RdcuCtlRelease runs (record 0072, section 2), as for
   the export.
   Context: work, deferred; lock not held (it takes the controller lock
   for the copy, once). Never waits. */
RDCU_STATUS RdcuCtlSnapshot(RDCU_CTL *ctl, void *buffer, RDCU_SIZE max,
                            RDCU_SIZE *bytes);

/* The controller's bus frame now, on its frame axis (RDCU_FRAME; 0.16;
   record 0063, section 4.2), into *now. RDCU_OK from the create to the
   destroy, a controller whose counter does not run answered by the
   axis's rule; RDCU_E_PARAM for a now of RDCU_NULL; RDCU_E_NOT_SUPPLIED
   from a core that gives no axis yet (its table's CtlFrame RDCU_NULL),
   nothing written. A host that answers above deferred context keeps its
   own last answer.
   Context: deferred, work; no contract lock held. Takes the controller
   lock. Never waits. */
RDCU_STATUS RdcuCtlFrame(RDCU_CTL *ctl, RDCU_FRAME *now);

/* ---- The log's text ring and export (0.9; record 0037) ---------- */

/* One text ring per image, in memory the host gives once (question 86):
   every line the shared layer's formatter makes (UsbLog, UsbHexDump) and
   every line a host puts. Whole LF-ended records, numbered from 0 at the
   set-up, modulo 2^32; when full it gives up its oldest whole records.
   The export is one self-describing image (question 87; record 0037,
   section 3.2): a header, a directory of sections, the sections. Every
   number in it is a little-endian 32-bit word at a 4-aligned offset; a
   reader takes bytes, walks by the sizes given and passes over a kind it
   does not know. These entries are defined once, in src/common/usblogx.c,
   by no core; a host that never calls RdcuLogSetup need not link that
   file. A controller's sections are written by its core's part of the
   export (0.15; record 0060, section 3), which the export reaches through
   the controller's handle, and which links src/common/usblogw.c, not
   usblogx.c. */

#define RDCU_LOG_MAGIC              0x584C4452UL    /* the bytes "RDLX" */
#define RDCU_LOG_VERSION            1UL
#define RDCU_LOG_HEADER_BYTES       64UL
#define RDCU_LOG_ENTRY_BYTES        48UL
#define RDCU_LOG_CTL_MAX            32UL

/* The header's words, each at 4 times its index. */
#define RDCU_LOGH_MAGIC             0
#define RDCU_LOGH_VERSION           1
#define RDCU_LOGH_HEADER_BYTES      2
#define RDCU_LOGH_TOTAL_BYTES       3
#define RDCU_LOGH_FLAGS             4
#define RDCU_LOGH_ENTRY_BYTES       5
#define RDCU_LOGH_ENTRIES           6
#define RDCU_LOGH_ENTRIES_AT        7
#define RDCU_LOGH_CONTRACT          8
#define RDCU_LOGH_CORE              9
#define RDCU_LOGH_CLOCK_MS          10
#define RDCU_LOGH_NEEDED_BYTES      11
#define RDCU_LOGH_MODE              12

/* The header's flags. */
#define RDCU_LOGF_HEADER_ONLY       0x00000001UL    /* no room for the directory */
#define RDCU_LOGF_NO_TEXT_RING      0x00000002UL    /* RdcuLogSetup not called */
#define RDCU_LOGF_CUT_BY_MAX        0x00000004UL    /* a section shortened or left out */

/* A directory entry's words. */
#define RDCU_LOGE_KIND              0
#define RDCU_LOGE_INSTANCE          1
#define RDCU_LOGE_VERSION           2
#define RDCU_LOGE_FLAGS             3
#define RDCU_LOGE_OFFSET            4
#define RDCU_LOGE_BYTES             5
#define RDCU_LOGE_EPOCH             6
#define RDCU_LOGE_FIRST             7
#define RDCU_LOGE_NEXT              8
#define RDCU_LOGE_LOST              9
#define RDCU_LOGE_UNITS             10

/* A directory entry's flags. */
#define RDCU_LOGS_CUT               0x00000001UL    /* the oldest held bytes a record's tail, skipped */
#define RDCU_LOGS_CUT_BY_MAX        0x00000002UL    /* shortened or left out for max */
#define RDCU_LOGS_OFF               0x00000004UL    /* nothing served at this verbosity */
#define RDCU_LOGS_BUSY              0x00000008UL    /* the text ring stayed busy; nothing copied */
#define RDCU_LOGS_EMITTED           0x00000010UL    /* the host's sink drains this ring */
#define RDCU_LOGS_RESTARTED         0x00000020UL    /* the cursor's epoch is not this one */
#define RDCU_LOGS_CLEARED           0x00000040UL    /* a clear lies in the gap */
#define RDCU_LOGS_FUTURE            0x00000080UL    /* the cursor was ahead of the log */

/* The kinds; 3 to 7 are the controllers' (record 0037, section 3.2). */
#define RDCU_LOG_KIND_TEXT          1UL     /* whole LF-ended lines, oldest first */
#define RDCU_LOG_KIND_EXPORT_COUNTS 2UL     /* the counts below */
#define RDCU_LOG_KIND_CTL_IDENT     3UL
#define RDCU_LOG_KIND_XHCI_NOTES    4UL
#define RDCU_LOG_KIND_XHCI_LOG_STATE 5UL
#define RDCU_LOG_KIND_XHCI_COUNTERS 6UL
#define RDCU_LOG_KIND_XHCI_TRACE    7UL     /* reserved (question 93) */
/* 0.24 (record 0072): the UHCI, OHCI and EHCI cores' counters, the
   RDCU_CTLC_* words (version 1), each controller's second section; and a
   host's own counters and state, words of the host's own layout, the
   entry's Version that layout's and Instance the host's index, written
   by a driver that composes an image in this form itself (one that is
   no host of the contract), never by RdcuLogExport */
#define RDCU_LOG_KIND_CTL_COUNTERS  8UL
#define RDCU_LOG_KIND_HOST_STATE    9UL
/* 0.24 (record 0072): the UHCI, OHCI and EHCI cores' root ports, each
   RDCU_SNAPT_WORDS words (version 1; Units the ports), their third
   section */
#define RDCU_LOG_KIND_CTL_PORTS     10UL

/* CTL_IDENT's word 0, the core (0.15; record 0060, section 4, question
   1179), and the value of a word the core cannot give: the PCI location
   (word 1), which no entry of the contract tells a core. Words 6 to 8 are
   the ladder's; the UHCI, OHCI and EHCI cores, which have none, give the
   shared layer's level there since 0.24 (record 0072, section 4): word 6
   the level applied, word 7 the value this controller's start set it
   from, word 8 0. */
#define RDCU_LOG_CORE_XHCI          1UL     /* xHCI98's core (src/xhci) */
#define RDCU_LOG_CORE_UHCI          2UL     /* WINUSB 1.4's cores (src/uhci, src/ohci, src/ehci) */
#define RDCU_LOG_CORE_OHCI          3UL
#define RDCU_LOG_CORE_EHCI          4UL
#define RDCU_LOG_IDENT_NONE         0xFFFFFFFFUL

/* The export's counts, in order (version 1). */
#define RDCU_LOGC_RING_BYTES        0       /* the text ring's size; 0 with none */
#define RDCU_LOGC_RECORDS           1       /* records accepted: the next record's number */
#define RDCU_LOGC_REFUSED_LONG      2       /* texts above a quarter of the ring */
#define RDCU_LOGC_REFUSED_BUSY      3       /* texts that met another holder of the ring */
#define RDCU_LOGC_REFUSED_NO_RING   4       /* RdcuLogPut before RdcuLogSetup */
#define RDCU_LOGC_WRAPPED           5       /* records given up to make room */
#define RDCU_LOGC_CLEARS            6
#define RDCU_LOGC_WORDS             7

/* The modes. */
#define RDCU_LOG_NEWEST             0UL     /* each text section the newest records that fit */
#define RDCU_LOG_FROM_CURSORS       1UL     /* each text section from its cursor */
#define RDCU_LOG_FROM_OLDEST        2UL     /* each text section from its oldest held record */

/* RdcuLogClear's what. */
#define RDCU_LOG_CLEAR_TEXT         0x00000001UL
#define RDCU_LOG_CLEAR_NOTES        0x00000002UL

/* RdcuLogRead's forms (question 94). */
#define RDCU_LOG_TEXT_OLDEST        0UL     /* the oldest whole lines that fit */
#define RDCU_LOG_TEXT_NEWEST_BYTES  1UL     /* the newest max bytes; may begin inside a line */

/* A cursor: an earlier answer's entry's Kind, Instance, Epoch and Next. */
typedef struct RdcuLogCursor {
    RDCU_U32 Kind;
    RDCU_U32 Instance;
    RDCU_U32 Epoch;
    RDCU_U32 Next;
} RDCU_LOG_CURSOR;

#define RDCU_LOG_ASK_VERSION        1UL

typedef struct RdcuLogAsk {
    RDCU_U32               Size;        /* sizeof(RDCU_LOG_ASK) */
    RDCU_U32               Version;     /* RDCU_LOG_ASK_VERSION */
    RDCU_U32               Mode;        /* RDCU_LOG_NEWEST, _FROM_CURSORS or _FROM_OLDEST */
    RDCU_U32               CtlCount;    /* at most RDCU_LOG_CTL_MAX */
    RDCU_CTL *const       *Ctls;        /* the controllers this answer covers */
    const RDCU_U32        *Instances;   /* the host's index of each */
    const RDCU_LOG_CURSOR *Cursors;     /* mode 1 only; RDCU_NULL otherwise */
    RDCU_U32               CursorCount;
} RDCU_LOG_ASK;

/* Gives the text ring its memory, once, before the first line and the
   first start of any core of the image; the memory stays the host's and
   is not taken back while any core of the image can run. bytes a power of
   two from 4,096 to 65,536 and ring not RDCU_NULL, else RDCU_E_PARAM; a
   second call RDCU_E_BUSY. Not calling it is allowed: the export then has
   no text section. Context: work; no contract lock held. Never waits. */
RDCU_STATUS RdcuLogSetup(void *ring, RDCU_SIZE bytes);

/* One text of the host's own into the text ring (the shared layer's lines
   go in from usbutil.c). Each LF in it ends a record, and a text not
   ending in LF is given one. Refused, and counted, when the text with that
   LF is above a quarter of the ring, when another writer or a reader holds
   the ring, or before RdcuLogSetup. Never truncated; never waits.
   Context: any, with any lock of the contract held or none. */
void RdcuLogPut(const char *text);

/* Composes the export image into buffer, at most max bytes (a max above
   2^32 - 1 taken as 2^32 - 1); *bytes the count written. RDCU_E_PARAM,
   nothing written and *bytes 0, for max below 64, a buffer, bytes or ask
   of RDCU_NULL, an ask of another size or version, a mode not listed, more
   than RDCU_LOG_CTL_MAX controllers, controllers named with Ctls or
   Instances RDCU_NULL or a controller RDCU_NULL, a controller named twice
   or two named with one index, or in mode 1 a cursor that names no text
   section of the answer (the text ring's; a named controller's notes,
   whose kind is RDCU_LOG_KIND_XHCI_NOTES and whose Instance is that
   controller's index, where its core keeps notes) or names one twice.
   Then an ask naming a controller whose core gives no part of the export
   is answered RDCU_E_NOT_SUPPLIED with nothing written (0.15; record
   0060, section 3; question 987). The UHCI, OHCI and EHCI cores serve
   three sections per controller, its identity, RDCU_LOG_KIND_CTL_IDENT
   (record 0060, section 4), its counters, RDCU_LOG_KIND_CTL_COUNTERS, and
   its root ports, RDCU_LOG_KIND_CTL_PORTS (0.24; record 0072, section 4),
   the last two each copied in one hold of its lock and flagged
   RDCU_LOGS_OFF, nothing copied, at the shared layer's debug level 0. Short of the header and the whole directory: the
   header alone, flagged RDCU_LOGF_HEADER_ONLY, with the counts a whole
   answer needs; RDCU_OK. NeededBytes is the size of a whole answer when
   the text was read; with the text answered RDCU_LOGS_BUSY, an upper
   bound, the whole ring's size taken for the text.
   The host names only controllers between their RdcuCtlCreate and
   RdcuCtlDestroy, a stopped one included, and never one whose
   RdcuCtlStart or RdcuCtlStop runs (record 0060, section 6): a door keeps
   its exports out of its controller's start and stop. The buffer is
   memory the host may touch with a controller lock held, since a
   controller's sections are copied under its lock.
   Context: work, deferred; no contract lock held. Never waits; calls no
   service but RdcuSvcAtomicXchg and RdcuSvcClockMs (the text ring's and
   the header's), and RdcuSvcCtlLock and RdcuSvcCtlUnlock of one named
   controller at a time, never two held at once; and, for a UHCI, OHCI or
   EHCI controller's ports section (0.24; record 0072, section 4), the
   register reads of its port registers inside that hold (RdcuSvcIoIn8,
   RdcuSvcIoIn16, RdcuSvcIoIn32, RdcuSvcRegRead32). Concurrent exports are
   allowed. */
RDCU_STATUS RdcuLogExport(const RDCU_LOG_ASK *ask, void *buffer,
                          RDCU_SIZE max, RDCU_SIZE *bytes);

/* Clears the text logs, never a counter (question 89). RDCU_LOG_CLEAR_TEXT:
   the text ring holds nothing after it, the next record keeps its number,
   and the clear is counted and shown as RDCU_LOGS_CLEARED to a later
   cursor below it; without a ring it does nothing and answers RDCU_OK.
   RDCU_LOG_CLEAR_NOTES: the named controllers' notes (0.15; record 0060,
   section 3), each cleared under its own lock, one at a time; a
   controller whose core has a part but keeps no notes (the UHCI, OHCI and
   EHCI cores) has nothing to clear, and its clear is counted in its
   RDCU_CTLC_LOG_CLEARS (0.24; record 0072, section 4); one whose core
   gives no part is answered RDCU_E_NOT_SUPPLIED before any is cleared.
   Another bit of what, a count above RDCU_LOG_CTL_MAX, or, with
   RDCU_LOG_CLEAR_NOTES asked, a count with ctls or a controller
   RDCU_NULL, RDCU_E_PARAM (without it the list is not read). RDCU_E_BUSY when another
   holder kept the ring through the bounded tries, nothing cleared (the
   text is cleared before the notes). Not for a controller whose RdcuCtlStart or
   RdcuCtlStop runs (record 0060, section 6).
   Context: work, deferred; no contract lock held. Never waits. */
RDCU_STATUS RdcuLogClear(RDCU_CTL *const *ctls, RDCU_U32 count,
                         RDCU_U32 what);

/* Copies log text for a diagnostic tool in one of two forms, with no
   header: RDCU_LOG_TEXT_OLDEST, the oldest whole lines held that fit,
   oldest first; RDCU_LOG_TEXT_NEWEST_BYTES, the newest max bytes held,
   oldest first, which may begin inside a line. No terminating zero is
   written. Returns the bytes copied: 0 with no ring, an empty ring, a
   form not listed, or the ring held by another through the bounded tries.
   Context: work, deferred; no contract lock held. Never waits. */
RDCU_SIZE RdcuLogRead(char *buffer, RDCU_SIZE max, RDCU_U32 form);

/* ---- The snapshot's image (0.24; record 0072) -------------------- */

/* What RdcuCtlSnapshot copies: a header of RDCU_SNAPH_WORDS words, the
   same for every core, then the core's body. Every number is a
   little-endian 32-bit word at a 4-aligned offset, as in the log's
   export; offsets are from the image's first byte. A reader takes the
   header, then the body by the core and the body's version it names. */

#define RDCU_SNAP_MAGIC             0x4E534452UL    /* the bytes "RDSN" */
#define RDCU_SNAP_VERSION           1UL
#define RDCU_SNAP_HEADER_BYTES      48UL

/* The header's words, each at 4 times its index. */
#define RDCU_SNAPH_MAGIC            0
#define RDCU_SNAPH_VERSION          1
#define RDCU_SNAPH_HEADER_BYTES     2
#define RDCU_SNAPH_TOTAL_BYTES      3       /* the bytes written, the header's included */
#define RDCU_SNAPH_NEEDED_BYTES     4       /* the bytes of the whole image */
#define RDCU_SNAPH_CORE             5       /* RDCU_LOG_CORE_* */
#define RDCU_SNAPH_BODY_VERSION     6       /* of the core's body */
#define RDCU_SNAPH_FLAGS            7
#define RDCU_SNAPH_COUNTERS_AT      8       /* the counter block's offset; 0 with none */
#define RDCU_SNAPH_COUNTER_WORDS    9
#define RDCU_SNAPH_CONTRACT         10      /* RDCU_CONTRACT_VERSION the core was built for */
#define RDCU_SNAPH_CLOCK_MS         11      /* RdcuSvcClockMs at the copy */
#define RDCU_SNAPH_WORDS            12

/* The header's flags. */
#define RDCU_SNAPF_CUT_BY_MAX       0x00000001UL    /* the image cut at max */
#define RDCU_SNAPF_NO_REGISTERS     0x00000002UL    /* the registers and the ports' register words not read: RDCU_SNAP_NONE */

/* A word the core cannot give. */
#define RDCU_SNAP_NONE              0xFFFFFFFFUL

/* The xHCI core's body, version 1: its counter block (XHCIHC_COUNTERS)
   whole, as it stands, at RDCU_SNAP_HEADER_BYTES; COUNTERS_AT and
   COUNTER_WORDS say so. */
#define RDCU_SNAP_BODY_XHCI         1UL

/* The UHCI, OHCI and EHCI cores' body, version 1: a head of
   RDCU_SNAPB_WORDS words at RDCU_SNAP_HEADER_BYTES, then its parts in
   this order: the state, the counters, the registers, the ports, the
   schedule's heads, the devices, the pipes. The head gives each part's
   offset and count. */
#define RDCU_SNAP_BODY_USB          1UL

#define RDCU_SNAPB_STATE_AT         0
#define RDCU_SNAPB_STATE_WORDS      1
#define RDCU_SNAPB_COUNTERS_AT      2
#define RDCU_SNAPB_COUNTER_WORDS    3
#define RDCU_SNAPB_REGS_AT          4
#define RDCU_SNAPB_REG_WORDS        5       /* UHCI 6, OHCI 20, EHCI 11 */
#define RDCU_SNAPB_PORTS_AT         6
#define RDCU_SNAPB_PORT_COUNT       7       /* root ports 1 to the count */
#define RDCU_SNAPB_PORT_WORDS       8       /* RDCU_SNAPT_WORDS a port */
#define RDCU_SNAPB_SCHED_AT         9
#define RDCU_SNAPB_SCHED_WORDS      10      /* UHCI 7, OHCI 6, EHCI 5 */
#define RDCU_SNAPB_DEVS_AT          11
#define RDCU_SNAPB_DEV_COUNT        12
#define RDCU_SNAPB_DEV_WORDS        13
#define RDCU_SNAPB_PIPES_AT         14
#define RDCU_SNAPB_PIPE_COUNT       15
#define RDCU_SNAPB_PIPE_WORDS       16
#define RDCU_SNAPB_WORDS            17

/* The registers, by core, in this order. UHCI (UHCI 1.1, section 2.1):
   USBCMD, USBSTS, USBINTR, FRNUM, FRBASEADD, SOFMOD. OHCI (OHCI 1.0a,
   section 7): the operational registers at 00h to 50h, HcInterruptDisable
   (14h) left out. EHCI (EHCI 1.0, sections 2.2 and 2.3): the capability
   registers' word 0, HCSPARAMS, HCCPARAMS; USBCMD, USBSTS, USBINTR,
   FRINDEX, CTRLDSSEGMENT, PERIODICLISTBASE, ASYNCLISTADDR, CONFIGFLAG.
   The ports, RDCU_SNAPT_WORDS each: the port register (UHCI's PORTSC, 16
   bits, OHCI's HcRhPortStatus, EHCI's PORTSC), the port's status as the
   root port poll last saw it (the shared layer's PS_* bits: connect 01h,
   enable 02h, another's 08h, over current 10h, the speed at bits 8-11,
   USB_SPEED_*), and the poll's failed attempts at the port since its
   last success. The registers and the port registers are read only while
   the core has started the controller and it is not sleeping, removed or
   retired; otherwise RDCU_SNAP_NONE and RDCU_SNAPF_NO_REGISTERS. The
   image holds physical addresses (the window's, the schedule's) and no
   address of the host's memory.
   The schedule's heads, the memory the core built, by core. UHCI: the
   frame list's address, its entry 0, the tree's root (record 0021), the
   control skeleton queue head's address and link, the bulk one's address
   and link. OHCI: the HCCA's address, its HccaFrameNumber and
   HccaDoneHead, the control, bulk and isochronous list heads' ED
   addresses. EHCI: the periodic frame list's address, its entry 0, the
   asynchronous head queue head's address and horizontal link, the tree's
   root. RDCU_SNAP_NONE while the core has not started the controller
   (before its start and after its release). */

/* The state's words. */
#define RDCU_SNAPS_ID               0       /* vendor id (0-15), device id (16-31) */
#define RDCU_SNAPS_REVCLASS         1       /* revision (0-7), class word (8-31) */
#define RDCU_SNAPS_FLAGS            2       /* RDCU_SNAPSF_*; sleeping (8-15), the notices made (16-23) */
#define RDCU_SNAPS_PORTS            3
#define RDCU_SNAPS_IRQ_MODE         4
#define RDCU_SNAPS_IRQ              5       /* live (0-7), fallback (8-15), stale looks (16-23), looked (24-31) */
#define RDCU_SNAPS_IRQ_CLAIMS       6
#define RDCU_SNAPS_BIOS             7       /* marks (0-7), outcome (8-15), PCI command (16-31) */
#define RDCU_SNAPS_BIOS_LEGSUP      8
#define RDCU_SNAPS_IO_BASE          9
#define RDCU_SNAPS_MMIO_PHYS        10
#define RDCU_SNAPS_MMIO_LEN         11
#define RDCU_SNAPS_MAX_XFER         12
#define RDCU_SNAPS_SG_MAX           13
#define RDCU_SNAPS_DEV_GEN          14
#define RDCU_SNAPS_ISO_MAX_PACKETS  15
#define RDCU_SNAPS_TT_SEQ           16
#define RDCU_SNAPS_DONE_RUNS_0      17
#define RDCU_SNAPS_DONE_RUNS_1      18
#define RDCU_SNAPS_DONE             19      /* the done epoch (0-7), done gone (8-15), a stop in this start (16-23) */
#define RDCU_SNAPS_IRQ_LOOK_MS      20      /* the interrupt watchdog's clock at its last look */
#define RDCU_SNAPS_IRQ_STALE_MS     21      /* its clock at the run's first stale look */
#define RDCU_SNAPS_WORDS            22

/* A root port's words (the snapshot's ports and the log's
   RDCU_LOG_KIND_CTL_PORTS section). */
#define RDCU_SNAPT_REG              0       /* the port register; RDCU_SNAP_NONE when not read */
#define RDCU_SNAPT_SEEN             1       /* the status the poll last saw */
#define RDCU_SNAPT_RETRIES          2
#define RDCU_SNAPT_WORDS            3

#define RDCU_SNAPSF_RUNNING         0x01UL
#define RDCU_SNAPSF_FAILED          0x02UL
#define RDCU_SNAPSF_REMOVED         0x04UL
#define RDCU_SNAPSF_RETIRED         0x08UL
#define RDCU_SNAPSF_DMA_KEPT        0x10UL
#define RDCU_SNAPSF_SHUT            0x20UL
#define RDCU_SNAPSF_HOT             0x40UL
#define RDCU_SNAPSF_ISO_OK          0x80UL

/* A device's words, for each device slot in use, in slot order. */
#define RDCU_SNAPD_ADDR             0       /* slot (0-7), address (8-15), speed RDCU_SPEED_* (16-23), depth (24-31) */
#define RDCU_SNAPD_PLACE            1       /* port (0-7), root port (8-15), parent's slot (16-23), TT hub's slot (24-31); FFh none */
#define RDCU_SNAPD_MARKS            2       /* TT port (0-7), hub's ports (8-15), RDCU_SNAPDF_* (16-23), configuration value (24-31) */
#define RDCU_SNAPD_IDS              3       /* idVendor (0-15), idProduct (16-31) */
#define RDCU_SNAPD_DESC             4       /* bcdDevice (0-15), bDeviceClass (16-23), bMaxPacketSize0 (24-31) */
#define RDCU_SNAPD_GEN              5
#define RDCU_SNAPD_GATES            6       /* reset step (0-7), resetting (8-15), sync turn (16-23), sync left (24-31) */
#define RDCU_SNAPD_KEPT_IFS         7
#define RDCU_SNAPD_WORDS            8

#define RDCU_SNAPDF_HUB             0x01UL
#define RDCU_SNAPDF_READY           0x02UL
#define RDCU_SNAPDF_GONE            0x04UL
#define RDCU_SNAPDF_PRESENTED       0x08UL
#define RDCU_SNAPDF_ABSENT          0x10UL
#define RDCU_SNAPDF_SLEEPING        0x20UL
#define RDCU_SNAPDF_KEPT_ANY        0x40UL
#define RDCU_SNAPDF_HUB_MTT         0x80UL

/* A pipe's words: each device's default pipe, then the pipes opened on
   it, in the device's order. */
#define RDCU_SNAPP_EP               0       /* device's slot (0-7), endpoint address (8-15), type (16-23), bInterval (24-31) */
#define RDCU_SNAPP_PACKET           1       /* max packet (0-15), mult (16-23), max burst (24-31) */
#define RDCU_SNAPP_MARKS            2       /* RDCU_SNAPPF_* (0-11), TT hold (12-15), interface (16-23) */
#define RDCU_SNAPP_SEQ              3       /* the last request's number */
#define RDCU_SNAPP_GATE             4       /* cancels whose hardware part has not ended */
#define RDCU_SNAPP_WORDS            5

#define RDCU_SNAPPF_OPENED          0x001UL
#define RDCU_SNAPPF_HALTED          0x002UL
#define RDCU_SNAPPF_TOGGLE          0x004UL
#define RDCU_SNAPPF_CLIENT          0x008UL
#define RDCU_SNAPPF_RESERVE         0x010UL
#define RDCU_SNAPPF_CLOSING         0x020UL
#define RDCU_SNAPPF_KEPT            0x040UL
#define RDCU_SNAPPF_LATE            0x080UL
#define RDCU_SNAPPF_FED             0x100UL
#define RDCU_SNAPPF_QUEUED          0x200UL

/* The UHCI, OHCI and EHCI cores' counters, version 1: the snapshot's
   counter block and the log's RDCU_LOG_KIND_CTL_COUNTERS section. Each a
   count modulo 2^32, written under the controller lock, never cleared.
   The requests are a host's, through RdcuXferSubmit. */
#define RDCU_CTLC_STARTS            0
#define RDCU_CTLC_STARTS_FAILED     1
#define RDCU_CTLC_STOPS             2
#define RDCU_CTLC_XFERS_ACCEPTED    3
#define RDCU_CTLC_XFERS_OK          4
#define RDCU_CTLC_XFERS_SHORT       5
#define RDCU_CTLC_XFERS_STALLED     6
#define RDCU_CTLC_XFERS_CANCELLED   7
#define RDCU_CTLC_XFERS_FAILED      8       /* ended with any other status */
#define RDCU_CTLC_XFERS_KEPT        9
#define RDCU_CTLC_DEVS_PRESENTED    10
#define RDCU_CTLC_DEVS_ABSENT       11
#define RDCU_CTLC_DEV_RESETS        12
#define RDCU_CTLC_PIPES_OPENED      13
#define RDCU_CTLC_PIPES_CLOSED      14
#define RDCU_CTLC_LOG_CLEARS        15
#define RDCU_CTLC_PORT_CHANGES      16      /* root port status changes logged */
#define RDCU_CTLC_WORDS             17

/* Queues a transfer (the transfer description above). RDCU_OK: accepted,
   its callback runs exactly once, or it is told kept once
   (RdcuSvcXferKept), never both. Any other status: refused, no callback;
   after admission is closed (stop order, step 1) RDCU_E_REFUSED.
   During UHCI or OHCI retained sleep, admitted ordinary requests wait
   in software until the controller and surviving ports are restored.
   Isochronous submissions during sleep return RDCU_E_BUSY.
   Context: deferred, work, request (0.18); lock not held. Never waits. */
RDCU_STATUS RdcuXferSubmit(RDCU_PIPE *pipe, RDCU_XFER *xfer);

/* Cancellation, the request form (choice 2 (c)): marks, under the
   controller lock, every transfer accepted on the pipe before, and calls
   RdcuSvcWakeWork; returns the count marked. The marked set is fixed
   then: a transfer submitted later, while the cancel runs, is accepted,
   not marked, and kept at the pipe's gate until the cancel's hardware part
   has ended, then given to the controller; the cancel neither waits for it
   nor ends it, so a callback that submits again cannot keep a cancel
   running (stated in 0.6; record 0045, section 3.2). Each
   marked transfer completes once, as cancelled (RDCU_E_CANCELLED); one
   racing a completion already collected yields one callback, its status
   saying which. One the core holds instead of ending is told kept
   (RdcuSvcXferKept) instead of completing.
   Context: deferred, work, request (0.18); no lock held. Never waits. */
RDCU_U32 RdcuXferCancelRequest(RDCU_PIPE *pipe);

/* Cancellation, one transfer (0.18; record 0065, questions 1357 to 1359):
   marks xfer alone, an accepted transfer of pipe whose callback has not
   begun, and returns RDCU_TRUE. On a queued bulk or interrupt pipe this
   cancels the named request alone and preserves the order of the others.
   If EHCI cannot prove an unlink it aborts the pipe's queue and retains
   transfers on client pages until safe retirement. A core may keep a
   request submitted meanwhile at the pipe's
   gate until its hardware part has ended, as the request form does (the
   cores of src/common's shared layer). A marked
   transfer completes once, as cancelled (RDCU_E_CANCELLED), or, racing a
   completion already collected, once with its status; one the core holds
   instead is told kept (RdcuSvcXferKept). RDCU_FALSE, nothing done: xfer
   is not such a transfer of pipe (never accepted there, its callback
   begun or returned, or told kept); a core cannot take it off alone (the
   cores of src/common's shared layer for an isochronous transfer given to
   the controller beside another of its pipe, which then ends by its
   frames as it would); the device's port reset has the gate closed
   (the device layer's heading, below); or the core's table leaves the
   member out, which the front answers so. A host that cancels a client's
   request keeps xfer's storage valid until the call returns and reads
   the answer as advice: the callback, or the kept notice, still comes
   either way. What the core does to the controller it does in its work
   entry, which this call wakes (RdcuSvcWakeWork), or in its deferred run,
   which it asks (RdcuSvcKick).
   Context: deferred, work, request; no lock held. Never waits. */
RDCU_BOOL RdcuXferCancelOne(RDCU_PIPE *pipe, RDCU_XFER *xfer);

/* Cancellation, the work form: marks as the request form does, does the
   hardware's part and, if it succeeds, waits until no mark is left. A
   marked transfer the core holds leaves its mark when it is held. Returns
   RDCU_OK only after every transfer it marked has had its callback return
   or has been held (told kept by RdcuSvcXferKept from the next deferred run
   or from RdcuCtlRelease): the caller may then free what a callback of a
   marked transfer touches, except a held transfer's storage, which stays
   the controller's. Returns RDCU_E_CANCELLED when the cancel word ended
   its wait (record 0045, section 3.2).

   On xHCI, returns RDCU_E_IO when the hardware part fails, for example if
   the endpoint does not stop, another quiesce step fails, or Set TR
   Dequeue is refused. The pipe stays paused. The core asks for a device
   cycle or controller recovery unless departure already owns teardown.
   Recovery can drain remaining marked transfers from its own work entry.
   Departure or stop and release can also drain them.
   The core keeps transfers when the controller may still reach their
   memory. The call returns without waiting for the marked transfers
   (record 0095).

   RDCU_E_IO and RDCU_E_CANCELLED promise no drain. Marked transfers may
   still be the controller's and their callbacks may be pending or running.
   The caller frees nothing a marked transfer touches until each has
   completed or been told kept. The storage of a kept transfer remains
   the controller's (record 0006, "What must be fixed before the executor
   move", item 12).
   Context: work; no lock held. May wait. */
RDCU_STATUS RdcuXferCancel(RDCU_PIPE *pipe);

/* The synchronous control transfer (G14): one control transfer on dev's
   endpoint 0 into the controller's one scratch buffer, the client's
   transfers held at the pipe's gate meanwhile, waited with one deadline.
   setup is the 8-byte SETUP packet; length is its data stage's length,
   at most the scratch's size; policy is RDCU_CTL_POLICY_*. *bytes is the
   count that arrived. No OUT data stage in this form: a SETUP whose
   direction is OUT carries length 0. It stays the core's form for
   enumeration; a client's control transfer, with an OUT data stage and
   its own buffer, goes on the default pipe through RdcuXferSubmit (0.11;
   RdcuDevPipe0, below). Returns RDCU_CTL_DONE, _STALLED, _FAILED, _NOT_SENT
   or _ABANDONED. During retained UHCI or OHCI sleep, returns
   RDCU_CTL_NOT_SENT and sets *bytes to zero if supplied, before reading
   setup, changing the scratch setup packet or waiting. Asynchronous
   RdcuXferSubmit still holds ordinarily admitted requests in software.
   One at a time per controller, on its work sequence.
   Context: work; lock not held. May wait. */
RDCU_U32 RdcuDevControl(RDCU_DEV *dev, const RDCU_U8 *setup,
                        RDCU_U32 length, RDCU_U32 policy, RDCU_U32 *bytes);

/* Copies at most max bytes of the last IN control transfer's data out of
   the scratch buffer, which the next control transfer on the controller
   reuses; returns the bytes copied.
   Context: work; lock not held. Never waits. */
RDCU_U32 RdcuDevControlData(RDCU_DEV *dev, void *buffer, RDCU_U32 max);

/* ---- The device layer (0.11; record 0057, section 5) -------------- */

/* Each follows the operation of rdc-usb-function-drivers' rdcuclle.h that
   its adapter maps onto it (record 0057, section 5), with this contract's
   statuses. A core's table may leave RdcuPipeOpen, RdcuPipeClose,
   RdcuDevSelectAlt, RdcuPipeReset and RdcuDevReset out: the front then
   answers RDCU_E_NOT_SUPPLIED with nothing done (the xHCI core left them
   out until its own record, 0071, filled them; record 0057, section 6;
   question 1118); so may
   it leave RdcuPipeIsoInfo out, and RdcuCtlFrame of the controller's
   entries, until its own step of record 0063 (0.16; question 1319), and
   RdcuDevSelectConfig (0.23; record 0071, question 1449).
   RdcuDevInfo and RdcuDevPipe0 every core gives. RdcuDevSelectAlt and
   RdcuDevReset, like RdcuDevControl, are made on the controller's work
   sequence: the host serializes them with RdcuCtlWork and the
   controller's other work entries, a call from inside an upcall the core
   makes during one of them excepted (0.14; record 0056, step 7's rest,
   question 1234). A port reset's gate
   (RdcuSvcDevResetBegin) leaves RdcuDevInfo, RdcuDevPipe0,
   RdcuDevControlData and RdcuPipeIsoInfo, which only read and never
   wait, open at every step; it refuses the other entries given the device or one of its
   pipes but where Begin and Restore say they pass: those that answer a
   status with RDCU_E_BUSY, RdcuXferSubmit with RDCU_E_REFUSED,
   RdcuDevControl with RDCU_CTL_NOT_SENT, RdcuXferCancelRequest by
   answering 0, marking no transfer and waking no work, nothing done, and
   RdcuXferCancelOne by answering RDCU_FALSE, nothing done (0.18).
   During UHCI or OHCI retained sleep, RdcuPipeOpen, RdcuPipeReset,
   RdcuDevSelectAlt and RdcuDevSelectConfig return RDCU_E_BUSY before
   changing the device or its pipes (record 0110). */

/* The device's information and the core's limits, copied into *info
   (RDCU_DEV_INFO; P1 and P9).
   Context: any. Never waits. Returns RDCU_OK, or RDCU_E_GONE once the
   device's absence notice has begun. */
RDCU_STATUS RdcuDevInfo(RDCU_DEV *dev, RDCU_DEV_INFO *info);

/* Opens an endpoint of the active configuration: endpoint points at its
   endpoint descriptor inside RDCU_DEV_INFO.Config, where a SuperSpeed
   endpoint's companion descriptor follows it, of the alternate its
   interface has selected now (alternate 0 until an RdcuDevSelectAlt)
   (P2), or one the selection standing reserved, whatever alternate its
   interface ended at (0.23: RdcuDevSelectConfig's pairs). RDCU_E_NOBW: a periodic endpoint does not fit the schedule's
   bandwidth, nothing opened; an endpoint whose bandwidth RdcuDevSelectAlt
   reserved takes that reservation and is never refused so (0.14).
   RDCU_E_NOT_SUPPLIED: an isochronous endpoint
   where IsoOk is RDCU_FALSE. RDCU_E_PARAM: endpoint not inside Config,
   an endpoint of another alternate than the one selected, unless the
   selection standing reserved it (0.23), an endpoint already open, or
   endpoint 0.
   Context: work; lock not held. May wait. */
RDCU_STATUS RdcuPipeOpen(RDCU_DEV *dev, const RDCU_U8 *endpoint,
                         RDCU_PIPE **pipe);

/* Selects a configuration (0.23; record 0071, section 2, question 1449),
   for a host that states RDCU_CAP_SELECTS_CONFIG: config points at the
   configuration descriptor, length bytes (its wTotalLength), which the
   core copies first into storage of its own (so the device's own
   RDCU_DEV_INFO.Config may be given); select points at count pairs of
   bytes, an interface number below 32 and an alternate (0 to 255), in
   the caller's order. The endpoints of every pair are reserved, a pair
   naming an interface again reserving its own endpoints too, and each
   interface ends at the alternate of the last pair naming it; an
   endpoint two pairs name is refused; an interface no pair names has
   none reserved. select RDCU_NULL: every interface of the descriptor at
   alternate 0; count 0 with select given: none. config RDCU_NULL
   unconfigures the device (SET_CONFIGURATION(0)). The device's pipes but
   the default one are closed first, as RdcuPipeClose closes them; every
   endpoint of the new selection is reserved before SET_CONFIGURATION
   (and SET_INTERFACE for an interface not at 0), the reservations taken
   by RdcuPipeOpen. After RDCU_OK, RdcuDevInfo's Config and ConfigLength
   are the core's copy.
   Refused, nothing changed (the old selection, its pipes and handles as
   they were): RDCU_E_BUSY inside a reset's gate; RDCU_E_PARAM for what is
   checked before anything changes (a descriptor short of its fixed part,
   its wTotalLength not length, a pair's interface or alternate the
   descriptor does not have, an interface of 32 or more); RDCU_E_NOMEM for
   the copy; RDCU_E_GONE once the absence notice has begun.
   Failed, unsettled: every other status (RDCU_E_IO, RDCU_E_NOBW,
   RDCU_E_NOMEM past the copy, RDCU_E_CANCELLED, RDCU_E_KEPT, RDCU_E_GONE
   for a device that left during the call): every pipe of the device but
   the default one closed, its handle invalid; the core may still hold
   records of either selection and the rings the controller may name
   until a proof releases them; the device's own configuration whichever
   it last accepted (no SET_CONFIGURATION(0) is sent on a failure); no
   RdcuPipeOpen or RdcuDevSelectAlt of the device succeeds until an
   RdcuDevSelectConfig or an RdcuDevReset of it does.
   A core's table may leave it RDCU_NULL, the front answering
   RDCU_E_NOT_SUPPLIED with nothing done. The shared layer's cores give it
   since record 0071, section 10 (question 1482), their devices
   configured at enumeration whatever the host states, a selection
   replacing that configuration; they reserve every endpoint of a pair,
   refuse RDCU_E_BUSY at every step of a port reset's gate, refuse
   RDCU_E_IO an open or a select of a device a selection left unsettled,
   and give a pipe the selection reserved for an alternate its interface
   did not end at back to that reservation at its close.
   Context: work, on the controller's work sequence; lock not held. May
   wait. */
RDCU_STATUS RdcuDevSelectConfig(RDCU_DEV *dev, const RDCU_U8 *config,
                                RDCU_U32 length, const RDCU_U8 *select,
                                RDCU_U32 count);

/* Closes a pipe RdcuPipeOpen gave: the work form of the cancel
   (RdcuXferCancel), then the close (P2). RDCU_OK; RDCU_E_KEPT when a
   transfer of the pipe is kept; after either the handle is invalid.
   RDCU_E_CANCELLED when the cancel word ended the drain: the pipe is
   closed by the stop, and the handle stays valid until RdcuCtlRelease.
   RDCU_E_PARAM: the default pipe (question 1120), nothing done.
   Context: work; lock not held. May wait. */
RDCU_STATUS RdcuPipeClose(RDCU_PIPE *pipe);

/* Selects an alternate setting of an interface (P3; question 558): the
   interface's pipes drained and closed, the new alternate's periodic
   endpoints reserved in the core's own budget before SET_INTERFACE is
   sent (USB 2.0 9.4.10), then the alternate set. RDCU_E_NOBW: they do
   not fit, nothing sent, and the interface stays at the alternate it
   had, its pipes closed. RDCU_E_KEPT: a transfer of the interface is
   kept, nothing sent, the interface at the alternate it had, its pipes
   closed. RDCU_E_NOT_SUPPLIED: an interface the core does not select,
   nothing done (the cores of src/common's shared layer: one numbered 32
   or more). A STALL to SET_INTERFACE for the default setting of an
   interface that has no other is that setting selected (USB 2.0
   9.4.10). The reservations stand until RdcuPipeOpen takes them, the
   interface's next select, a reset of the device or its absence (0.14).
   Context: work, on the controller's work sequence; lock not held. May
   wait. */
RDCU_STATUS RdcuDevSelectAlt(RDCU_DEV *dev, RDCU_U32 interface_number,
                             RDCU_U32 alternate);

/* Clears a halt and resets the data toggle on both sides (P4): every
   transfer of the pipe completed first, as cancelled; then
   CLEAR_FEATURE(ENDPOINT_HALT) (USB 2.0 9.4.1), after which the device's
   data toggle is DATA0 (9.4.5), and the controller's endpoint and toggle
   reset to match. RDCU_E_KEPT: a transfer of the pipe is kept, and
   nothing is sent. On an endpoint with streams, rdcustream.h's G5.
   RDCU_E_PARAM: the default pipe (question 1120), nothing done: its
   protocol STALL lasts only until the next SETUP (USB 2.0 8.5.3.4), and
   a client that clears a Halt feature of endpoint 0 sends its own
   CLEAR_FEATURE on it.
   Context: work; lock not held. May wait. */
RDCU_STATUS RdcuPipeReset(RDCU_PIPE *pipe);

/* Bulk streams on an open pipe of the device layer (0.49; record 0123).
   The words of `declaration` and `answer` are rdcustream.h's.

   RdcuPipeStreamsQuery: into *count, the streams an open may ask for, 0
   where the controller or the endpoint has none; into *answer,
   RDCU_STREAM_HC_RESTRICTED where the controller is. RDCU_OK;
   RDCU_E_PARAM, RDCU_E_GONE, RDCU_E_BUSY in a port reset's gate, or
   RDCU_E_NOT_SUPPLIED from a core without the entry.

   RdcuPipeStreamsOpen: exact. `count` pipe handles into `streams`, the one
   of Stream ID n at index n - 1, each a pipe for RdcuXferSubmit and the
   cancels, the transfer's StreamId 0; RdcuPipeReset on one is the
   endpoint's (G5); RdcuPipeClose takes none. Nothing is written to
   `streams` but on RDCU_OK. Refused with the endpoint as it was:
   RDCU_E_NOT_SUPPLIED (no streams here), RDCU_E_NOMEM, RDCU_E_PARAM (a
   count of 0 or above the query's, or streams open already), RDCU_E_BUSY,
   RDCU_E_GONE. RDCU_E_IO: a command or the device failed and the
   endpoint's state is not established: the host selects and binds nothing
   on it until a port reset or the device's departure. A Configure Endpoint
   of an open that is aborted cleanly fails the device alone, not the
   controller (record 0123). In a port reset's
   Restore step an open of a pipe whose streams the core kept, with the
   same count and declaration, answers the handles they have (G7).

   RdcuPipeStreamsClose: the host cancels its handles first. RDCU_OK: what
   the streams still held ended cancelled and the handles are invalid.
   RDCU_E_PARAM (no streams open), RDCU_E_BUSY (a reset's gate, or the
   device or the controller suspended) or RDCU_E_GONE: nothing done. Any
   other answer leaves the endpoint's state unknown, the controller perhaps
   still reaching the streams' memory; the handles are not to be used.
   RdcuPipeClose of the pipe closes its streams, and answers RDCU_E_BUSY with
   nothing done for a pipe with streams on a suspended device or controller.
   An open answers RDCU_E_BUSY for those too, and for a pipe with a transfer
   of its own outstanding (record 0123, "What each state answers").

   While a pipe's streams are open, or being opened, the pipe itself takes
   no transfer: RdcuXferSubmit on it answers RDCU_E_REFUSED. A cancel on the
   pipe itself then is the endpoint's: it ends every stream's transfers,
   those submitted until it is through among them; the request form answers
   0 and RdcuXferCancelOne finds none, and the work form's return does not
   say that the streams' callbacks have run. A cancel of one stream is made
   on that stream's handle.

   Context: work, on the controller's work sequence; lock not held. May
   wait. */
RDCU_STATUS RdcuPipeStreamsQuery(RDCU_PIPE *pipe, RDCU_U32 *count,
                                 RDCU_U32 *answer);
RDCU_STATUS RdcuPipeStreamsOpen(RDCU_PIPE *pipe, RDCU_U32 count,
                                RDCU_U32 declaration, RDCU_PIPE **streams,
                                RDCU_U32 *answer);
RDCU_STATUS RdcuPipeStreamsClose(RDCU_PIPE *pipe);

/* An isochronous pipe's limits with the frame now (RDCU_ISO_INFO; 0.16;
   record 0063, section 4.2), into *info. RDCU_OK; RDCU_E_PARAM for a
   pipe not isochronous or an info of RDCU_NULL, nothing written;
   RDCU_E_GONE once the device's absence notice has begun;
   RDCU_E_NOT_SUPPLIED from a core that gives none yet (its table's
   PipeIsoInfo RDCU_NULL), nothing written. Only Frame and Microframe
   change between two calls on one pipe.
   Context: deferred, work; no contract lock held. Never waits. */
RDCU_STATUS RdcuPipeIsoInfo(RDCU_PIPE *pipe, RDCU_ISO_INFO *info);

/* Resets the device's port, or cycles it (P5; question 559).
   RDCU_RESET_PORT: the three steps of RdcuSvcDevResetBegin, Restore and
   End; the device keeps its address and handle, every pipe but the
   default pipe is invalid after Begin, and the answer is the first
   failure or RDCU_OK: RDCU_E_GONE when the device left (its absence
   notice follows), RDCU_E_KEPT when a transfer of the device is kept
   (the port is then not reset). A port reset after which the port or
   the device does not come back as it was answers RDCU_E_GONE: the
   device's absence notice follows End inside the call, and the port is
   read again as a new connection (0.14). RDCU_RESET_CYCLE: every pipe
   drained and closed, the device's absence notice (RdcuSvcDevAbsent)
   inside the call, then the port reset and the device found there
   presented again as a new device (RdcuSvcDevPresent) by the work entry's
   next pass, or the next service of the hub the device is on, which
   reads the port as a new connection (0.14); once a cycle is admitted, dev
   is not valid after the call, whatever it answers, and a cycle refused
   before admission (RDCU_E_BUSY, RDCU_E_NOT_SUPPLIED, RDCU_E_PARAM)
   leaves dev and its pipes unchanged (question 1117). A reset asked while one of the
   device runs, from inside an upcall of it included: RDCU_E_BUSY, nothing
   done. During UHCI or OHCI retained sleep, either kind returns RDCU_E_BUSY
   before changing the device or calling any reset upcall (record 0110).
   Either kind closes
   every pipe but the default pipe, the streams
   open on them with them, and every stream's identity goes invalid, as
   rdc-usb-function-drivers' RdcuClDevReset has it, except for the port reset
   of a core that states below that it keeps the pipes' endpoints (0.23):
   this is not rdcustream.h's
   G7, the reset that keeps a device's streams open, which a host of the
   xHCI core makes for its own client outside the device layer and no
   entry of the device layer gives, but for that core's port reset below; a core whose pipes take streams states here how
   its RdcuDevReset meets G7 before it fills DevReset in its table.
   A core may keep each pipe's endpoint through a port reset and restore
   the alternates its interfaces had, and states so here (0.23; record
   0071, question 1453). The xHCI core does: its port reset restores the
   configuration and the alternates as they were and keeps every pipe's
   record and streams; in Restore an RdcuDevSelectAlt of an interface at
   the alternate the reset restored sends nothing and closes nothing, and
   an RdcuPipeOpen of an endpoint whose pipe was open at Begin takes it as
   kept, its streams open with it (G7 met so); a pipe not opened again by
   End is closed with its streams. The handle such an open gives is the
   one the pipe had, a promise of the xHCI part (rdcuxhc.h), not of this
   contract. Its absence notice after a failed port reset or a cycle is
   inside the call, as for every core.
   Context: work, on the controller's work sequence; lock not held. May
   wait. */
RDCU_STATUS RdcuDevReset(RDCU_DEV *dev, RDCU_U32 kind);

/* The device's default pipe (P6), valid as dev is. A client's control
   transfer is an RdcuXferSubmit on it with Setup filled and Length its
   data stage's length, in either direction, from the client's own Buffer
   or DevAddr or Pages, behind the pipe's gate as RdcuDevControl's
   transfers are: one of the two runs at a time, the other held at the
   gate. A data stage longer than RDCU_DEV_INFO.MaxControl is refused
   RDCU_E_PARAM (for UHCI, 4,096 bytes; record 0055, section 11).
   RdcuXferCancelRequest and RdcuXferCancel on it act on the client's
   transfers alone, never on the core's own.
   Context: any. Never waits. */
RDCU_PIPE *RdcuDevPipe0(RDCU_DEV *dev);

/* ---- The test build's hooks (G17) --------------------------------- */

/* Decided: the hooks go through a table in the core that only the test
   build fills (maintainers: "A hook table in the core"). Only with
   RDCU_TEST_BUILD defined; the release build has no table and no hook
   site. The table is registered before the first RdcuCtlStart,
   independent of a controller, and not changed afterwards; each hook
   takes the controller. One typed function pointer per hook, with its own
   inputs and outputs, since xHCI98's hooks have several outputs and
   pointer-rich inputs (XhciTestCommand takes the TRB, and may write the
   completion's control word and its code); RDCU_NULL in an entry: no hook
   there, the site goes on as the release build does. Only the table's
   form and three representative entries are in this form; the full list,
   one entry per hook with the sites that call it, comes with the move of
   the hook sites, and RDCU_HOOKS_VERSION goes up with it.
   Each hook: the context of its site (work, unless its entry says
   otherwise); it may not take a contract lock its site holds.
   RdcuCoreHooks: context work, before the first RdcuCtlStart; returns
   RDCU_E_PARAM for a Size or Version it does not know. */
#if defined(RDCU_TEST_BUILD)
#define RDCU_HOOKS_VERSION      1UL

/* A command about to be sent: trb its four 32-bit words. Returns
   RDCU_TRUE when the hook produced the completion itself, its control
   word in *control and its completion code in *code; RDCU_FALSE to send
   it. */
typedef RDCU_BOOL (*RDCU_HOOK_COMMAND)(RDCU_CTL *ctl, const RDCU_U32 *trb,
                                       RDCU_U32 *control, RDCU_U32 *code);

/* An endpoint's state as read from the device's output context: returns
   the state the site goes on with (state itself for no change). */
typedef RDCU_U32 (*RDCU_HOOK_EP_STATE)(RDCU_CTL *ctl, RDCU_U32 slot,
                                       RDCU_U32 dci, RDCU_U32 state);

/* A named point of a sequence reached, for a test to meet it there. May
   wait (work context only). */
typedef void (*RDCU_HOOK_RENDEZVOUS)(RDCU_CTL *ctl, RDCU_U32 point);

typedef struct RdcuHooks {
    RDCU_U32                Size;       /* sizeof(RDCU_HOOKS) */
    RDCU_U32                Version;    /* RDCU_HOOKS_VERSION */
    RDCU_HOOK_COMMAND       Command;
    RDCU_HOOK_EP_STATE      EpState;
    RDCU_HOOK_RENDEZVOUS    Rendezvous;
} RDCU_HOOKS;

RDCU_STATUS RdcuCoreHooks(const RDCU_HOOKS *table);
#endif

#endif /* RDCUHOST_H */
