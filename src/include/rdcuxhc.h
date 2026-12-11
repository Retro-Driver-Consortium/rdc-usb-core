/*
 * rdcuxhc.h - the xHCI core's part of the host contract (design record
 * 0065; rdc-usb-windows's design record 0060, section 5, its step C1). A
 * host that runs the xHCI core through the contract (RdcuCoreXhci) and
 * reaches it beyond RDCU_CORE includes it after rdcuhost.h; it is under
 * the same version, RDCU_CONTRACT_VERSION, from minor 18, and as unstable
 * as the rest of 0.x. A host that reaches the core through RDCU_CORE alone
 * needs none of it but, where it gives its clients each isochronous
 * packet's own status, the transfer's form below.
 *
 * It includes no header, as rdcuhost.h includes none; the core's types it
 * names are incomplete here. What it holds:
 *   - the handles' records: from the contract's handles to the core's own
 *     state and records and back (RdcuXhciCore, RdcuXhciDev,
 *     RdcuXhciDevHandle, RdcuXhciPipe, RdcuXhciPipeHandle), defined by the
 *     adapter, src/xhci/xhci_adapt.c;
 *   - the device layer's exact answers (RdcuXhciDevUsbd), the handles a
 *     port reset keeps, and the request an interface select serves
 *     (HcdCfgSelectSource, a service of list (a)), from minor 23 (design
 *     record 0071);
 *   - the isochronous packets' exact statuses (RDCU_XHCI_XFER,
 *     RDCU_XFER_XHCI_USBD; question 1362);
 *   - the optional port-switch binding (RdcuXhciPswBind,
 *     RDCU_XHCI_PSW_*), from minor 39 (design record 0107);
 *   - the reach of a host with features of its own beyond the contract
 *     (rdc-usb-windows's rdcuxhci.sys: mode 4's watchdog, selective
 *     suspend, the Bulk-Only machine, the door, the retry's burst, staging
 *     and the wide map, the finer timer, the streams' grant, the
 *     configuration's slow queue and its hooks, the resume keep's walk,
 *     the quirks' and counters' readers, the test build's injections), in
 *     three lists (questions 1354 and 1355):
 *     (a) the features' services: the names the core asks of its host for
 *         a feature, outside rdcuhost.h, each the name the core calls
 *         today (rdc-usb-windows's question 1404). They are the names the
 *         unit src/xhci/xhci_adapt_off.c defines, which answers each as
 *         that host answers with the feature off: a host of the part
 *         defines every one of them itself and links no xhci_adapt_off.c;
 *         a host without links it. That file is the list. From 0.22 it
 *         holds the hold of a device around the core's own release of a
 *         function, HcdCfgReleaseEnter and HcdCfgReleaseLeave (declared
 *         in src/xhci/xhci_cfgctl.h; record 0065, section 14): from Enter
 *         to Leave the host's request path calls the core with none of
 *         that device's pipes. From 0.23 it holds the request an
 *         interface select serves, HcdCfgSelectSource (below; record
 *         0071, section 3.7). From 0.27, the retry burst is internal,
 *         reached through Setup, StatusLocked and the ordered resume entries.
 *         Record 0082 T2 internalizes the five reset and retry injection
 *         answers in xhci_testctl.c. T3 adds a test-only delivery wait
 *         with a polled off provider.
 *     (b) the features' entries: the core's functions such a host calls,
 *         under their present names, one a line in
 *         scripts/rules/xhci-part-entries.txt;
 *     (c) the state: the fields of the controller's state (XHCI_CORE), a
 *         device's, a pipe's and a transfer record's that such a host
 *         reads or writes, each with the lock its field's comment names,
 *         one a line in scripts/rules/xhci-part-state.txt.
 *     The entries of (b) and the records of (c) are declared in the core's
 *     own headers of src/xhci (xhci_core.h, xhci_rec.h and the feature's
 *     own), which such a host puts on its include path after src/include
 *     and includes itself: a header of src/include includes nothing of a
 *     controller's folder (scripts/check-rules.py). A host of the part
 *     calls no other function of the core's and reads or writes no other
 *     field; each feature that moves into the core behind the contract's
 *     own entries (record 0061, question 1195) takes its names and fields
 *     off these lists. The lists (b) and (c) are filled by the record's
 *     second step from rdc-usb-windows's inventories (its step W1): until
 *     then they hold their form alone.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUXHC_H
#define RDCUXHC_H

#if !defined(RDCUHOST_H)
#error rdcuxhc.h is included after rdcuhost.h
#endif

/* The core's own state and records (src/xhci/xhci_core.h, xhci_rec.h). */
struct _XHCI_CORE;
struct _HCD_USB_DEVICE;
struct _HCD_PIPE;

/* ---- Configuration work (0.32, record 0080) ------------------------ */

#define RDCU_XHCI_CFG_SELECT_CONFIG  1UL
#define RDCU_XHCI_CFG_SELECT_IFACE   2UL
#define RDCU_XHCI_CFG_ABORT          3UL
#define RDCU_XHCI_CFG_RESET_BOTH     4UL
#define RDCU_XHCI_CFG_RESET_HOST     5UL
#define RDCU_XHCI_CFG_RESET_DEVICE   6UL
#define RDCU_XHCI_CFG_RESET_PORT     7UL
#define RDCU_XHCI_CFG_STREAMS_OPEN   8UL
#define RDCU_XHCI_CFG_STREAMS_CLOSE  9UL

#define RDCU_XHCI_CFG_REMOVE         1UL
#define RDCU_XHCI_CFG_UNREADABLE     2UL
#define RDCU_XHCI_CFG_SHUTDOWN       3UL

#define RDCU_XHCI_CFG_DEFER          1UL
#define RDCU_XHCI_CFG_CLAIM          2UL
#define RDCU_XHCI_CFG_PREPARE        3UL
#define RDCU_XHCI_CFG_FINISH         4UL
#define RDCU_XHCI_CFG_SETTLE         5UL

struct _XHCI_CFG_SELECT;
struct _RDCU_XHCI_CFG_PREP;

/* A request supplies this workspace in its existing storage. The host
   initializes both words before submission and retains the storage and
   device until Done or Withdraw. */
typedef struct _RDCU_XHCI_CFG_LINK {
    struct _RDCU_XHCI_CFG_LINK *Next;
    RDCU_UPTR State;
} RDCU_XHCI_CFG_LINK;

/* A neutral view of a queued request. The host retains the inputs and
   describes the same request until Done or Withdraw. Pipe is compared
   with a live handle or, for a part host, with a live record address. */
typedef struct _RDCU_XHCI_CFG_OP {
    RDCU_DEV *Device;
    RDCU_PIPE *Pipe;
    RDCU_BOOL PipeIsRecord;
    void *Binding;
    void *Cookie;
    const struct _RDCU_XHCI_CFG_PREP *Inputs;
    RDCU_U32 Kind;
    RDCU_U32 Function;
    RDCU_U32 InterfaceMask;
    RDCU_U32 Streams;
    RDCU_U32 StreamFlags;
    RDCU_U32 Speed;
    RDCU_BOOL Exact;
    RDCU_BOOL HasRequestData;   /* eligible for unreadable containment */
} RDCU_XHCI_CFG_OP;

/* Work-only transaction workspace, zeroed by the core before PREPARE.
   DirectSelect is the neutral configuration carrier. Hosts that pre-walk
   use Config, Pairs and endpoint offsets for the device-layer path.
   PREPARE can copy composite bytes through RdcuXhciCfgCopyComposite. */
typedef struct _RDCU_XHCI_CFG_PREP {
    struct _XHCI_CFG_SELECT *DirectSelect;
    const RDCU_U8 *Config;
    const RDCU_U8 *Pairs;
    const RDCU_U32 *Offsets;
    const RDCU_U32 *RestoreOffsets; /* one per DCI, when RestoreMask says */
    RDCU_U32 ConfigLength;
    RDCU_U32 PairCount;
    RDCU_U32 OffsetCount;
    RDCU_U32 RestoreMask;
    RDCU_U32 Interface;
    RDCU_U32 Alternate;
    RDCU_U32 StreamFlags;
    RDCU_U32 ExactStatus;       /* supplied xHCI transaction answer, if any */
    const RDCU_U8 *Composite;
    RDCU_U32 CompositeLength;
    RDCU_PIPE *LivePipe;       /* already resolved, valid inside the gate */
} RDCU_XHCI_CFG_PREP;

#define RDCU_XHCI_CFG_ANSWERS 32UL

/* Selection returns Count live handles at [0, Count), paired with
   OpenedDci and OpenedOffsets. After partial rollback, Count is zero and
   the DCI and offset pairs still describe endpoints opened before failure.
   Stream open returns handles at [1, Count], leaves index 0 unused and
   returns the negotiated flags in StreamFlags. */
typedef struct _RDCU_XHCI_CFG_RESULT {
    RDCU_STATUS Status;
    RDCU_U32 ExactStatus;
    RDCU_U32 FlushReason;
    RDCU_U32 Count;
    RDCU_U32 StreamsReason;
    RDCU_U32 StreamFlags;
    RDCU_U32 Restored;
    RDCU_U32 Outcome;
    RDCU_BOOL Selected;
    RDCU_BOOL StreamsDispatched;
    RDCU_U8 OpenedDci[RDCU_XHCI_CFG_ANSWERS];
    RDCU_U32 OpenedOffsets[RDCU_XHCI_CFG_ANSWERS];
    RDCU_PIPE *Handles[RDCU_XHCI_CFG_ANSWERS];
} RDCU_XHCI_CFG_RESULT;

/* These entries also admit host request context. The controller lock is
   already held. None waits, acquires a lock or delivers a completion.
   Submit returns RDCU_E_KEPT for unreadable containment, RDCU_E_GONE
   for departure or RDCU_E_REFUSED for shutdown. Refusal takes no token.
   Success publishes an operation and clears the Bulk-Only latch.
   Cancel marks ownership without taking the token. Claimable records
   cancellation arbitration on a deferred token. Withdraw takes a queued
   token back for host completion in the caller's context. Inputs
   may be supplied by the caller through Inputs or by PREPARE. */
RDCU_STATUS RdcuXhciCfgSubmitLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link);
void RdcuXhciCfgCancelLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link);
void RdcuXhciCfgClaimableLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link);
RDCU_BOOL RdcuXhciCfgWithdraw(RDCU_DEV *dev, RDCU_XHCI_CFG_LINK *link);
/* Claims a deferred token with the lock held through Withdraw. */
RDCU_XHCI_CFG_LINK *RdcuXhciCfgClaimBindingLocked(RDCU_DEV *dev, void *binding);
void RdcuXhciCfgLinkReadyLocked(RDCU_DEV *dev);
RDCU_U32 RdcuXhciCfgPendingLocked(RDCU_DEV *dev);

/* Serialized work with no lock on entry. FlushAll additionally requires
   work excluded and admission closed, and returns the count it completed
   for shutdown and unproven-stop logging. Done runs with the device gate
   open and no lock held. The result lives only through the callback. */
void RdcuXhciCfgFlush(RDCU_DEV *dev, RDCU_U32 reason);
RDCU_U32 RdcuXhciCfgFlushAll(RDCU_CTL *ctl, RDCU_U32 reason);
void RdcuSvcXhciCfgDone(RDCU_HOST *host, void *cookie,
                       const RDCU_XHCI_CFG_RESULT *result);

/* Describes a live token in request, deferred or work context with the
   controller lock held. Never waits, takes another lock or completes. */
void RdcuSvcXhciCfgDescribe(RDCU_HOST *host, RDCU_XHCI_CFG_LINK *link,
                           RDCU_XHCI_CFG_OP *op);

/* DEFER runs in work and CLAIM can also run in request context, both
   with the controller lock held, retaining the host's cancel-arbitration lock order. They neither wait
   nor complete. A closing binding returns RDCU_E_REFUSED from DEFER.
   CLAIM can return RDCU_E_BUSY for a cancel-owned wrapper.
   PREPARE, FINISH and SETTLE are work inside the device gate with no contract
   lock held. They marshal inputs and outputs and never complete a
   request or execute a controller transaction. Prep and Result are NULL
   in the arbitration phases. Result is read-only and valid in FINISH and SETTLE. */
RDCU_STATUS RdcuSvcXhciCfgPrepare(RDCU_HOST *host, RDCU_XHCI_CFG_OP *op,
                                 RDCU_U32 phase, RDCU_XHCI_CFG_PREP *prep,
                                 const RDCU_XHCI_CFG_RESULT *result);

/* PREPARE only: work inside the device gate, no lock. Copies from a
   source held live by the caller. The copy lives through FINISH. */
RDCU_STATUS RdcuXhciCfgCopyComposite(RDCU_DEV *dev, RDCU_XHCI_CFG_PREP *prep,
                                      const RDCU_U8 *bytes, RDCU_U32 length);

/* ---- Port-switch lifecycle (record 0107) --------------------------- */

#define RDCU_XHCI_PSW_APPLY    0UL
#define RDCU_XHCI_PSW_REAPPLY  1UL
#define RDCU_XHCI_PSW_RESTORE  2UL
#define RDCU_XHCI_PSW_GONE     3UL

/* Bind before start, or after stop/release and any owed BIOS hand-back.
   Context: serialized work, no contract lock held. The hook also runs in
   that context. APPLY follows takeover and halt, REAPPLY precedes resume,
   RESTORE supplies halt or fence proof, and GONE retires state without PCI
   access. A hook returning RDCU_E_GONE has already retired its state.
   Keep hook and context valid until a successful unbind or RdcuCtlDestroy,
   through release and any hand-back retry.
   A null hook clears both. PARAM: null or non-xHCI ctl. Checked in order:
   BUSY running; FAILED restoration owed or unsafe stop retained; BUSY
   mapped or awaiting release; REFUSED gone or firmware hand-back owed.
   Refusal keeps both values. */
RDCU_STATUS RdcuXhciPswBind(RDCU_CTL *ctl,
                           RDCU_STATUS (*hook)(void *context, RDCU_U32 phase),
                           void *context);

/* ---- The handles' records ------------------------------------------ */

/* The core's state of a controller made through RdcuCoreXhci; RDCU_NULL
   for a ctl of another core. Valid from RdcuCtlCreate to RdcuCtlDestroy.
   Context: any; takes no lock. */
struct _XHCI_CORE *RdcuXhciCore(RDCU_CTL *ctl);

/* A device's record from its handle, RDCU_NULL for a dev of another
   core; and the handle from the record, RDCU_NULL for a record with no
   host part. A pipe's record from its handle, and back, the same way. The
   handle is the record's host part (record 0061, section 3), so each is
   valid while the other is: a device's from a RdcuSvcDevPresent answered
   RDCU_OK to the end of its RdcuSvcDevAbsent, and for a presentation
   deferred or refused for the length of that upcall alone. A device the
   host kept dormant is told absent too, at the stop's drop after
   RdcuSvcDevDormantAll (0.21): the host held its handle no longer from
   that keep's return, and the handle given to that absence notice is
   valid for the length of the notice (a device found again comes back
   through RdcuSvcDevPresent with the handle to use then). A pipe's while its
   device's is and it is open. Context: any; takes no lock. */
struct _HCD_USB_DEVICE *RdcuXhciDev(RDCU_DEV *dev);
RDCU_DEV *RdcuXhciDevHandle(struct _HCD_USB_DEVICE *dev);
struct _HCD_PIPE *RdcuXhciPipe(RDCU_PIPE *pipe);
RDCU_PIPE *RdcuXhciPipeHandle(struct _HCD_PIPE *pipe);

/* ---- The device layer's exact answers (0.23; design record 0071) ------- */

/* The USBD status (Windows' USBD_STATUS form, as the core's configuration
   functions end with it) of the device's last call of the device layer
   that reached the xHCI core: RdcuDevSelectConfig, RdcuDevSelectAlt,
   RdcuPipeOpen, RdcuPipeClose, RdcuPipeReset or RdcuDevReset given the
   device or one of its pipes. Written when the outermost call returns (a
   reset's after its Restore's own nested calls), finalized by the core as
   hcdCfgSelectAnswer finalizes a select's (a failure of a device that
   left or failed alone answered as gone); a call the adapter refused
   before the core's function leaves the USBD form of its answer. Read by
   the host after the call on the same work sequence (record 0071,
   section 3.6; question 1455). Context: work; takes no lock. */
RDCU_U32 RdcuXhciDevUsbd(RDCU_DEV *dev);

/* The pipe handle given in a port reset's Restore (rdcuhost.h,
   RdcuDevReset) for an endpoint whose pipe was open at Begin is the one
   it had, and the core's record behind it (RdcuXhciPipe) is the same
   (record 0071, section 3.5; question 1453). */

/* The request an interface select serves (0.23; record 0071, section
   3.7; question 1456): asked once by the adapter's RdcuDevSelectAlt
   before the core's select, a service of list (a). *function nonzero for
   a split device's function, *mask its interfaces, *record and
   *recordLength the composite record's descriptor bytes (RDCU_NULL and 0
   for none), held by the host until the call returns. A host of the part
   defines it; src/xhci/xhci_adapt_off.c answers no function, mask 0 and no
   record. Context: work; no lock held; never waits. */
struct _HCD_CONTROLLER;
void HcdCfgSelectSource(struct _HCD_CONTROLLER *hc,
                        struct _HCD_USB_DEVICE *dev, RDCU_U32 *function,
                        RDCU_U32 *mask, const RDCU_U8 **record,
                        RDCU_U32 *recordLength);

/* Retry burst (0.27; record 0078). Setup: work, start serialized before
   work begins, no contract lock held; takes the controller lock only for
   logging. found is absent/DWORD/other-type, raw unmodified, scale the
   normalized divisor. Cannot fail. */
void RdcuXhciRetrySetup(RDCU_CTL *ctl, RDCU_U32 found,
                        RDCU_U32 raw, RDCU_U32 scale);

/* Context: work or deferred, controller lock already held; never waits
   or re-locks. Writes all three words, returns 1 only for EXCLUDED. */
RDCU_U32 RdcuXhciRetryStatusLocked(RDCU_CTL *ctl, RDCU_U32 *value,
                                  RDCU_U32 *tries, RDCU_U32 *nextS);

/* Context: work on the serialized resume path, lifecycle exclusion then
   controller lock held; no wait or acquisition. Admit reads fresh facts,
   returns 1 only for resume admission without query-release/removal, and
   writes no resumed state. Commit completes that admission after successful
   host re-arm (or no message delivery), in the same serialized operation
   and lock order. No second admission is made after re-arm. */
RDCU_U32 RdcuXhciRetryResumeAdmitLocked(RDCU_CTL *ctl);
void RdcuXhciRetryResumeCommitLocked(RDCU_CTL *ctl);

/* ---- The start's settings (design record 0067) ----------------------- */

/* Asked by the adapter's start (RdcuCtlStart) after the core's first step
   and before the core's start, so that a host of the part writes the
   values it reads from its own store (rdc-usb-windows: its device key)
   where the start's defaults would stand. A service of list (a): a host
   of the part defines it, and src/xhci/xhci_adapt_off.c writes the
   defaults for a host without. For a host without, the start then also
   takes the root hub as started and marks every root port changed, so
   that its root ports are enumerated from the start, as the shared
   layer's cores enumerate theirs; a host of the part starts its root hub
   itself through HcdEnumAttach, an entry of list (b), as before (design
   record 0075). Context: work; no lock held. */
struct _HCD_CONTROLLER;
void HcdCtlStartSettings(struct _HCD_CONTROLLER *hc, const RDCU_START *start);

/* The stream milestone (record 0082, Q1): called once after quirk matching,
   the neutral stream consumer and its counter mirror. Exclusive start
   work; no contract lock held, may wait, no core entry reentry. The host
   pointer is borrowed for this call alone. A host without the part does
   nothing. */
void HcdCtlStartStreamHook(struct _HCD_CONTROLLER *host);

#if defined(XHCI_FLAVOUR_QEMU)
/* The xHCI test build only (0.36, record 0082, section 4). An xHCI test
   host supplies the leaf and notice services. Its delivery wait
   may use the off unit's polled provider. */
#define RDCU_XHCI_TEST_DELIVERY_MS 1000UL

typedef struct RdcuXhciTestStartIn {
    RDCU_U32 Size;
    RDCU_U32 InjectFound;
    RDCU_U32 InjectValue;
    RDCU_U32 StartHoldMs;
} RDCU_XHCI_TEST_START;

/* Exclusive lifecycle work with no lock, after joining old producers and
   before new ones or hardware hooks run. Input is borrowed for the call. */
RDCU_STATUS RdcuXhciTestStart(RDCU_CTL *ctl, const RDCU_XHCI_TEST_START *in);
/* Test producer with no lock. Takes the leaf and wakes work unlocked. */
void RdcuXhciTestFeed(RDCU_CTL *ctl, RDCU_U32 value);
/* Interrupt (DropDelivery) or any (StartHeld). Atomic and lock free. */
RDCU_BOOL RdcuXhciTestDropDelivery(RDCU_CTL *ctl);
RDCU_BOOL RdcuXhciTestStartHeld(RDCU_CTL *ctl);
/* Work, unlocked (milestones).
   These never wait, and PswStep decodes the value without switching power. */
void RdcuXhciTestStreamStart(RDCU_CTL *ctl, RDCU_BOOL found, RDCU_U32 value);
RDCU_U32 RdcuXhciTestPswStep(RDCU_CTL *ctl, RDCU_BOOL found, RDCU_U32 value);


/* Work, no lock held. Pace one 100 ms rendezvous turn. Cancellation
   alone never shortens this test delay. Deferred work may run. */
void RdcuSvcXhciTestWaitTurn(RDCU_HOST *host);

/* Work, no lock held. Wait at most RDCU_XHCI_TEST_DELIVERY_MS for the
   notification to be set. Cancellation alone never ends this test wait.
   The off provider observes acked while allowing deferred progress.
   Both pointers are borrowed. The core decides withdrawal under its leaf. */
void RdcuSvcXhciTestWaitDelivery(RDCU_HOST *host, RDCU_EVENT *event,
                                const volatile RDCU_U32 *acked);

/* Deferred, work or test producer, never interrupt. Inside the controller,
   poll or staging lock in that order, or alone, never with the timer lock.
   The independent leaf spins without failure and exists before TestStart
   through the last hook or feed. Under the leaf the core touches bounded
   test state and may call atomics, ClockMs, TestClientPresent and unlock. */
RDCU_TOKEN RdcuSvcXhciTestLock(RDCU_HOST *host);
void RdcuSvcXhciTestUnlock(RDCU_HOST *host, RDCU_TOKEN token);
/* Work, unlocked, nonwaiting. Reader cadence notice, fast while waiting. */
void RdcuSvcXhciTestReadRate(RDCU_HOST *host, RDCU_BOOL fast);
/* Deferred or work, live device binding protected by the caller. The
   controller or test leaf may be held. Takes no lock and never waits. */
RDCU_BOOL RdcuSvcXhciTestClientPresent(RDCU_HOST *host, RDCU_DEV *dev);
/* Work, unlocked, no wait or reentry. Returns whether the host armed it. */
RDCU_BOOL RdcuSvcXhciTestHostValue(RDCU_HOST *host, RDCU_U32 value);
/* Deferred or work, controller held and leaf released. May take the
   leaf, never waits. Called once after the hang note for a held command. */
void RdcuSvcXhciTestCommandHeld(RDCU_HOST *host, RDCU_U32 slot,
                              RDCU_U32 commandPA, RDCU_U32 tick);
#endif

/* ---- Poll settings (0.26; design record 0076) ------------------------ */

/* xHCI connected interval (0.26; record 0076, section 2.4): a start with
 * LINE or MESSAGE guarantees its handler is connected before core use.
 * Explicit RdcuCtlDelivery(NONE), even when already polling, ends that
 * interval: disconnect only after return and the host's interrupt drain;
 * the core then assumes no connected handler. A move back guarantees
 * connection before entry. An automatic line-to-poll move keeps the
 * handler connected through retirement/containment until that explicit
 * NONE/disconnect sequence or close. Close follows disconnection/drain
 * and clears the core's connection fact. RdcuSvcIrqSync still supplies
 * actual exclusion, including when no handler is connected. */

/* Work context, no contract lock held; controller then poll lock inside.
 * Read is valid for the controller lifetime, including early stop.
 * Null output: E_PARAM, wrong core: E_NOT_SUPPLIED; no output changed. */
typedef struct RdcuXhciTickState {
    RDCU_U32 WantUs;
    RDCU_U32 Generation;
    RDCU_U32 Stop;
    RDCU_U32 Bar;
    RDCU_U32 Enabled;
    RDCU_U32 Eligible;
} RDCU_XHCI_TICK_STATE;
#define RDCU_XHCI_TICK_BEGIN_HOLD     1UL
#define RDCU_XHCI_TICK_END_HOLD       2UL
#define RDCU_XHCI_TICK_BEGIN_RELEASE  3UL
#define RDCU_XHCI_TICK_END_RELEASE    4UL
/* Work, no contract lock held; takes controller lock, never waits or
 * requests resolution. BEGIN takes ticket/actual 0; END takes its ticket
 * and the raw returned 100 ns resolution. One application at a time.
 * A refused report returns 0 and must never suppress host cleanup.
 * Tickets are not reused across starts; exhaustion disables observation.
 * BEGIN makes epoch odd; END makes it even and publishes HELD/RELEASED.
 * Actual resolution never selects the phase. Success returns the ticket;
 * wrong core, stale, duplicate, nested or wrong-kind reports return 0.
 * The old worker must be joined before reset or destroy. */
RDCU_U32 RdcuXhciTickReport(RDCU_CTL *ctl, RDCU_U32 ticket,
                           RDCU_U32 event, RDCU_U32 actual100ns);
RDCU_STATUS RdcuXhciTickRead(RDCU_CTL *ctl, RDCU_XHCI_TICK_STATE *out);
/* Work context, no contract lock held; Bar's caller holds the power gate.
 * Take the controller lock briefly, never wait or schedule controller work.
 * Wrong core is ignored; Stop is idempotent until a new start reset.
 * A repeated Bar preserves the first boundary advance. */
void RdcuXhciTickStop(RDCU_CTL *ctl);
void RdcuXhciTickBar(RDCU_CTL *ctl);

/* Raw/found settings and the host's platform-adjusted normalized mode.
   Found flags are 0 or 1; absent values are ignored. EffectiveMode is
   0 through 4, as accepted by XhciPollValues. */
typedef struct RdcuXhciPollInput {
    RDCU_U32 ModeFound;
    RDCU_U32 Mode;
    RDCU_U32 IdleFound;
    RDCU_U32 IdleMs;
    RDCU_U32 ActiveFound;
    RDCU_U32 ActiveMs;
    RDCU_U32 FineFound;
    RDCU_U32 Fine;
    RDCU_U32 EffectiveMode;
} RDCU_XHCI_POLL_INPUT;

/* Context: work, no contract lock held, before opening the poller during
   start settings, after reset and the preceding worker join. Takes the
   controller lock, then poll lock; never waits. Reads input only here.
   Null input: RDCU_E_PARAM; other core: RDCU_E_NOT_SUPPLIED; live start
   or poll owner: RDCU_E_BUSY. Invalid flags or mode: RDCU_E_PARAM.
   Refusal changes nothing. */
RDCU_STATUS RdcuXhciPollInput(RDCU_CTL *ctl,
                              const RDCU_XHCI_POLL_INPUT *in);

/* ---- The isochronous packets' exact statuses (question 1362) --------- */

/* The contract's packet Status maps several of the engine's USBD errors
   to RDCU_E_IO (rdcuhost.h, the transfer description). A host that gives
   its client each packet's own USBD status, as Windows' URB carries it,
   submits &Xfer of an RDCU_XHCI_XFER with RDCU_XFER_XHCI_USBD in
   Xfer.Flags and Usbd naming PacketCount words of its own: for an
   isochronous transfer on a pipe of RdcuCoreXhci the core writes word i,
   packet i's USBD status as the engine ended it (the adapter's own end's
   for a transfer it ends without a record: cancelled while it waited or
   was gated, or refused by a drain), before the callback starts; the
   packets' Status and Actual are written as for any transfer. Usbd is
   the owner's, as the packet list is, from the submit until the callback
   starts; for a transfer told kept (RdcuSvcXferKept) its words are not
   specified. The flag, and Usbd, are read on no other transfer and by no
   other core. Flags' bits 16 to 31 are the parts': a core reads only its
   own part's (rdcuhost.h, Flags). */
#define RDCU_XFER_XHCI_USBD     0x00010000UL

/* Bounded byte ownership for the Bulk-Only observers (0.28; record 0079).
   The flag promises the enlarged carrier; without it the core never
   reads Bot. SubmitBytes is 0 or 31; EndBytes is 0..32 actually readable
   bytes. HostEnd is reserved and must be zero; completion is observed
   internally through XbufMap before the callback. Observed is
   core-owned, reset on acceptance and set once under the controller lock.
   No pointer into a host mapping survives the snapshot. */
#define RDCU_XFER_XHCI_BOT      0x00020000UL

typedef struct RdcuXhciBotBytes {
    RDCU_U32 SubmitBytes;
    RDCU_U32 EndBytes;
    RDCU_U32 HostEnd;
    RDCU_U32 Observed;
    RDCU_U8 Submit[32];
    RDCU_U8 End[32];
} RDCU_XHCI_BOT_BYTES;

typedef struct RdcuXhciXfer {
    RDCU_XFER   Xfer;           /* first: what is submitted is &Xfer */
    RDCU_U32   *Usbd;           /* PacketCount words, or RDCU_NULL */
    RDCU_XHCI_BOT_BYTES Bot;    /* only with RDCU_XFER_XHCI_BOT */
} RDCU_XHCI_XFER;

/* Record 0082: work-only synchronous sink. No contract lock held; may wait,
 * no reentry. NULL/0 probes (1 accepts whole run, 0 refuses); data chunks
 * are 1..256 bytes and MUST return count. Borrowed only through return. */
RDCU_U32 HcdLogEmit(struct _HCD_CONTROLLER *host, const RDCU_U8 *bytes, RDCU_U32 count);
struct _XHCI_LOG;
#define RDCU_XHCI_LOG_URB 1UL
#define RDCU_XHCI_LOG_STREAMS 2UL
#define RDCU_XHCI_LOG_ENUM 3UL
#define RDCU_XHCI_LOG_SERIAL 4UL
#define RDCU_XHCI_LOG_DOOR 5UL
#define RDCU_XHCI_LOG_ISOLATION 6UL
/* Work, controller held, timer not held; nonwaiting, takes no lock.
 * Only XhciLogAppend(log,label,value,1) may reenter core; labels resident
 * ASCII, no pointer retained. Timer publication precedes this callback. */
void HcdLogHostWordsLocked(struct _HCD_CONTROLLER *host, struct _XHCI_LOG *log, RDCU_U32 position);

/* Resolved host inputs (record 0079, sections 2.3 and 3). Work context,
   no lock held; never waits, takes the controller lock to publish. The
   sleep class is 1 for hibernation, 2 for standby, 0 for neither. Values
   follows the start reset; all default/range policy belongs to the host.
   testDelayMs is zero in a release image. */
#define RDCU_XHCI_BOT_EV_SELECT_CONFIG 1UL
#define RDCU_XHCI_BOT_EV_SELECT_IFACE  2UL
#define RDCU_XHCI_BOT_EV_RESET_CLEAR   3UL
#define RDCU_XHCI_BOT_EV_RESET_PORT    4UL
#define RDCU_XHCI_BOT_EV_OTHER         5UL
/* Context: deferred/work; controller lock held; never waits. */
void RdcuXhciBotAdmitOutside(RDCU_DEV *dev);
/* Context: work; no lock held; takes controller lock; never waits. */
void RdcuXhciBotSlowEnd(RDCU_DEV *dev, RDCU_PIPE *pipe,
                       RDCU_U32 event, RDCU_U32 result);
/* Context: work; no lock held; takes controller lock; never waits. */
void RdcuXhciBotSleepClass(RDCU_CTL *ctl, RDCU_U32 keepMask);
void RdcuXhciBotValues(RDCU_CTL *ctl, RDCU_U32 enabled,
                       RDCU_U32 keepMask, RDCU_U32 testDelayMs);

/* Record 0081. A zero Found word describes an absent value; each Value
   is raw. CopyMapCapacity is the number of simultaneous CPU-copy maps the
   host can supply, including direct maps. QemuPool and QemuFault are used
   only by the test flavour; QemuFault is the entire raw word. */
typedef struct RdcuXhciStageOptions {
    RDCU_U32 Size;
    RDCU_U32 StagePoolFound, StagePoolValue;
    RDCU_U32 StagingFound, StagingValue;
    RDCU_U32 WideFound, WideValue;
    RDCU_U32 QemuPool, QemuFault;
    RDCU_U32 CopyMapCapacity;
} RDCU_XHCI_STAGE_OPTIONS;

typedef struct RdcuXhciStageSnapshot {
    RDCU_U32 Size;
    RDCU_U32 Staging, StagePoolFound, StagePoolValue;
    RDCU_U32 Slabs, FreeSlabs, ShortSlabs, WindowFailuresLeft;
    RDCU_U32 WindowMaps, RetryMs, WidePoolsKept;
} RDCU_XHCI_STAGE_SNAPSHOT;

/* Context: work, no lock held; before staging opens. Copies the options
   for this and subsequent starts. A short Size, non-xHCI handle or
   invalid Found word is RDCU_E_PARAM. An open lifetime is RDCU_E_BUSY. */
RDCU_STATUS RdcuXhciStageConfigure(RDCU_CTL *ctl,
                                   const RDCU_XHCI_STAGE_OPTIONS *options);

/* Context: work, no lock held. Takes controller then staging lock.
   Valid from create through release until destroy. The caller sets Size.
   A bad argument leaves the output alone. WidePoolsKept is cumulative. */
RDCU_STATUS RdcuXhciStageSnapshot(RDCU_CTL *ctl,
                                  RDCU_XHCI_STAGE_SNAPSHOT *out);

/* Context: work, no lock held. Test-flavour invalidation after reporting
   and before claiming. The host supplies the existing drain at that gap. */
RDCU_BOOL RdcuXhciStageDrainGap(RDCU_CTL *ctl);

/* Record 0081. Context: deferred or work, no lock held. Call only after
   reserving a temporary mapping slot and releasing the host's window
   lock. Takes the staging lock in test builds, never waits. Returns 1
   to attempt the mapping or 0 to release the slot without mapping. */
RDCU_U32 RdcuXhciStageWindowPermit(RDCU_CTL *ctl);

/* Context: deferred or work, no lock held. Report once after a successful
   map. A temporary mapping (1) increments the count and resets the retry
   period under the staging lock. A direct address (0) changes neither.
   Never waits. */
void RdcuXhciStageMapObserved(RDCU_CTL *ctl, RDCU_U32 temporary);

/* ---- Selective suspend (0.34, design record 0083) ------------------ */

#define RDCU_XHCI_SUSP_VERSION  1UL
#define RDCU_XHCI_SUSP_MAX_FUNCS 16UL

/* Setting read classes and portable client states. */
#define RDCU_XHCI_SUSP_ABSENT 0UL
#define RDCU_XHCI_SUSP_DWORD  1UL
#define RDCU_XHCI_SUSP_OTHER  2UL

#define RDCU_XHCI_SUSP_CLIENT_ACTIVE 0UL
#define RDCU_XHCI_SUSP_CLIENT_SLEEP1 1UL
#define RDCU_XHCI_SUSP_CLIENT_SLEEP2 2UL
#define RDCU_XHCI_SUSP_CLIENT_SLEEP3 3UL

typedef struct RDCU_XHCI_SUSP_FUNCTION {
    RDCU_U32 Size;
    RDCU_U32 Version;
    RDCU_U32 Id;
    RDCU_U32 Sequence;
    RDCU_U32 State;
    RDCU_U32 Wanted;
    RDCU_U32 SleepPending;
    RDCU_U32 ActivePending;
    RDCU_U32 SleepEpoch;
    RDCU_U32 WakeRequested;
    RDCU_U32 Closed;
    RDCU_U32 WokeHold;
    RDCU_U32 InterfaceMask;
    RDCU_U32 ArmedMask;
    RDCU_U32 ArmNow;
} RDCU_XHCI_SUSP_FUNCTION;

typedef struct RDCU_XHCI_SUSP_FACTS {
    RDCU_U32 Size;
    RDCU_U32 Version;
    RDCU_U32 Present;
    RDCU_U32 ClientHub;
    RDCU_U32 SpeedClass; /* RDCU_SPEED_* */
    RDCU_U32 Count;
    RDCU_U32 Group;
    RDCU_U32 Generation;
    RDCU_XHCI_SUSP_FUNCTION Functions[RDCU_XHCI_SUSP_MAX_FUNCS];
} RDCU_XHCI_SUSP_FACTS;

#define RDCU_XHCI_SUSP_APPLY_DECISION         1UL
#define RDCU_XHCI_SUSP_CLAIM_WAKE_MARKED      2UL
#define RDCU_XHCI_SUSP_CLAIM_WAKE_UNSUPPORTED 3UL
#define RDCU_XHCI_SUSP_END_IDLE_EPISODE       4UL
#define RDCU_XHCI_SUSP_TRY_IDLE_BATCH         6UL
#define RDCU_XHCI_SUSP_ACK_ARMED              7UL
#define RDCU_XHCI_SUSP_CAPABILITY_CHANGED     8UL

typedef struct RDCU_XHCI_SUSP_FUNCTION_ACTION {
    RDCU_U32 Size;
    RDCU_U32 Version;
    RDCU_U32 Id;
    RDCU_U32 Sequence;
    RDCU_U32 State;
    RDCU_U32 WokeHold;
    RDCU_U32 ArmNow;
    RDCU_U32 ArmedSet;
    RDCU_U32 ArmedClear;
    RDCU_U32 ToActive;
    RDCU_U32 CompleteSleep;
    RDCU_U32 CompleteActive;
} RDCU_XHCI_SUSP_FUNCTION_ACTION;

typedef struct RDCU_XHCI_SUSP_ACTION {
    RDCU_U32 Size;
    RDCU_U32 Version;
    RDCU_U32 Kind;
    RDCU_U32 Count;
    RDCU_U32 WakeWatermark;
    RDCU_U32 CapabilityMask;
    RDCU_XHCI_SUSP_FUNCTION_ACTION Functions[RDCU_XHCI_SUSP_MAX_FUNCS];
} RDCU_XHCI_SUSP_ACTION;

/* Batch is owned by the host, with space reserved before the lock hold
   for up to 3 * 16 taken slots and 2 * 16 + 4 idle-taken slots. */
typedef struct RDCU_XHCI_SUSP_RECEIPT {
    RDCU_U32 Size;
    RDCU_U32 Version;
    void *Batch;
    RDCU_U32 ClaimedWake;
    RDCU_U32 BatchReady;
    RDCU_U32 Retry;
} RDCU_XHCI_SUSP_RECEIPT;

/* Work, controller lock held and no other contract lock. Bounded and
   nonblocking. No allocation, callback or recursive core entry. The
   service's dev handle is valid for the duration of the call. Read
   returns clients in presentation order, excluding composite parents.
   No clients, an oversized set or unsupported version returns false
   with Count zero. */
RDCU_BOOL RdcuSvcXhciSuspRead(RDCU_HOST *host, RDCU_DEV *dev,
                             RDCU_XHCI_SUSP_FACTS *out);
/* Same context and locks as Read. Append to the receipt for this hold.
   Count actual claims. A stale Id/Sequence requests another work pass
   without changing the newer intent. ACK_ARMED still records the
   acknowledged hardware state if the corresponding wake was cancelled. */
void RdcuSvcXhciSuspCommit(RDCU_HOST *host, RDCU_DEV *dev,
                          const RDCU_XHCI_SUSP_ACTION *in,
                          RDCU_XHCI_SUSP_RECEIPT *out);
/* Work, no contract lock. Once per nonempty receipt, just after unlock.
   Consumes the token and enqueues host work without invoking clients.
   A synchronous presentation report may run after unlock. Cannot fail.
   An empty receipt is harmless. */
void RdcuSvcXhciSuspPublish(RDCU_HOST *host, RDCU_DEV *dev,
                           RDCU_XHCI_SUSP_RECEIPT *receipt);

/* xHCI part list (a). Work, no lock held. The cancel word does not
   end this relative delay. The standalone link uses bounded stalls
   after cancellation. The elapsed clock bounds the sample loop. */
void HcdSuspDelay(RDCU_HOST *host, RDCU_U32 ms);

/* Start/work, no lock on entry, before suspend service or notifications.
   Takes/releases the controller lock. DWORD 1 with a ready host enables. */
void RdcuXhciSuspConfigure(RDCU_CTL *ctl, RDCU_U32 found, RDCU_U32 value,
                           RDCU_BOOL hostReady);

#endif /* RDCUXHC_H */
