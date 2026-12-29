/*
 * xhci_core.h - the core's own state for a controller, XHCI_CORE, which
 * the core allocates apart from the host's structures and which keeps the
 * host's handle as an opaque pointer (record 0006, G19 and the executor
 * move's choice A, adopted for the work). The fields of the bus driver's
 * controller structure that the moving code names (rdc-usb-windows's
 * src/wdm, rdcu_hcd.h's HCD_CONTROLLER) move into it under their names, in
 * groups, by scripts/arrival/hcd-ranges.json, with the records they hold;
 * the host reaches each through its one pointer to this structure
 * (rdc-usb-windows's note on the executor's move, section 10). The comments
 * of the moved lines are the bus driver's, where they say why.
 *
 * XhciCoreCreate and XhciCoreFree are the interim form of the contract's
 * RdcuCtlCreate and RdcuCtlDestroy (rdcuhost.h, version 0.2; record 0006,
 * choice A, "The core's state outlives a start"): the state is created
 * once before the first start and freed after the last release, and a
 * start resets only what its stated inventory names.
 */

#ifndef XHCI_CORE_H
#define XHCI_CORE_H

#include "xhci.h"
#include "xhci_counters.h"
#include "xhci_strictchk.h"
#include "xhci_xstat.h"
#include "xhci_xpipe.h"
#include "xhci_topo.h"
#include "xhci_tol.h"
#include "xhci_enum.h"
#include "xhci_link.h"
#include "xhci_hub.h"
#include "xhci_sshub.h"
#include "xhci_func.h"
#include "xhci_pipe.h"
#include "xhci_susp.h"
#include "xhci_stream.h"
#include "rdcuhost.h"
#include "rdcuxhc.h"
#include "rdcukept.h"
#include "xhci_rec.h"
#include "xhci_timers.h"
#include "xhci_poll.h"
#include "xhci_tickctl.h"
#include "xhci_msg4.h"
#include "xhci_testctl.h"

/* The core allocates its own memory from the contract's ordinary memory,
 * RdcuSvcMemAlloc, and gives it back here: RdcuSvcMemFree, passing over
 * NULL as the host's pool did before record 0050's pair 6 (record 0061,
 * section 12), since the contract does not say that it takes RDCU_NULL.
 * Context: work, deferred; no lock of the contract held. */
VOID XhciMemFree(PVOID p);

/*
 * A port: its enumeration machine and the device on it. The first
 * XHCI_MAX_ROOT_PORTS are the root ports, PortId the xHCI port number; the
 * rest are the ports of the hubs inside the bus , HCD_HUB_MAX_PORTS
 * per hub object, PortId past the root ports' - a location only, Number the
 * port on its hub. A location names one port object for as long as its hub
 * object lives, so the PDO handshake (hcdPortNotify) reaches either kind.
 */
typedef struct _HCD_PORT {
    XHCI_ENUM_PORT Enum;
    ULONG PortId;           /* 1-based location; a root port's number    */
    struct _HCD_USB_DEVICE *Device;
    struct _HCD_USB_DEVICE *ResumeDevice; /* one post-restore pass */
    ULONG ResumeConnectGen;
    ULONG ResumeMarkGen;
    ULONG ResumeCsc;
    ULONG AwaitSerial;      /* Gone: the PDO group whose deletion it
                             * waits for                                 */
    struct _HCD_HUB *Hub;   /* NULL for a root port                      */
    ULONG Number;           /* the port on its hub; a root port's PortId */
    struct _HCD_HUB *AwaitHub; /* Gone: the departed hub whose subtree's
                             * PDOs it waits for as well (hcd_enum.c)    */
    ULONG HubSpeedClass;    /* a hub port: the speed its reset reported  */
    /* A root port : the raw PSIV its last reset left, for
     * the Slot Context - the machine itself is fed the decoded class's
     * default ID - and, on a USB3 protocol port, its link's record. */
    ULONG LinkPsiv;
    XHCI_LINK_PORT Link;
    /* A USB3 root port's failing link: its failures in the window, sent to USB 2.0 past the limit. */
    XHCI_LINK_FLAP Flap;
    /* A SuperSpeed hub's port: its pending send's failed attempts. */
    XHCI_LINK_DISABLE HubSsDisable;
    /* A SuperSpeed hub's port (, hcd_sshub.c): the link its last
     * reset left, from the extended port status on a SuperSpeedPlus hub
     * (zero otherwise), for the Protocol Speed ID its device is given;
     * Link.WarmResets is that port's warm-reset budget. */
    XHCI_SSHUB_LINK HubSsLink;
    ULONG HubSsRecover;     /* its link wants a warm reset once the device
                             * it held is torn down (HcdSsHubPortRecover) */
    ULONG HubSsResetChecks; /* deferred looks after a warm reset; work only */
    ULONG HubSsDisableTraining; /* pending disable may still see training */
    /* Given up and left in SS.Disabled (HcdHubPortDisable), which detects
     * nothing: re-armed to RxDetect after HubSsRearmWait more ticks of its
     * hub's re-arm timer, the wait doubling with each re-arm in a row
     * (HubSsRearms) up to a cap (hcd_hub.c, hcdHubRearmPorts). */
    ULONG HubSsRearmWait;
    ULONG HubSsRearms;
    /* Root port: PDO recreations hcdHoldResolve saw fail since the port
     * last read physically disconnected (hcd_enum.c). Nonzero, no device
     * on the port asks for a send-back again; at HCD_HOLD_RECOVER_TRIES
     * the device is left refused with no PDO. */
    ULONG HoldRecoverFails;
    /* a root port's identity record (XHCI_ID_PLACE) -
     * the last non-hub group listed for a device attached directly to it,
     * written once it is listed or revived (hcdIdRemember), the deferral's
     * latch, and the deferrals made and spent here; a place behind a hub
     * has its record in the controller's IdPlaces instead. Zero at
     * AddDevice, kept for the controller's life. Thread only. */
    XHCI_ID_PLACE Id;
    /* Root port: inspections in a row that read PORTSC as all ones. The
     * inspection is owed again at every pass until one reads it, and at
     * HCD_PORT_UNREADABLE_PASSES the controller goes to recovery
     * (hcd_enum.c, hcdPortChanged). */
    ULONG Unreadable;
    ULONG HubSsSeen;        /* a connection read since its last re-arm:
                             * an empty port after that is a departure of
                             * the device's own, which restarts the waits */
    ULONG ResumeTries;      /* a hub port: resumes failed in a row
                             * (XhciHubResumeOutcome); thread only       */
    ULONG ResumePending;    /* a hub port: a resume to try again at its
                             * next look, even if that look's GET_STATUS
                             * fails; thread only                        */
    /* an enumeration that ended in a halt (a command or EP0
     * transfer that never completed) while a first answer waited, so the
     * port is not looked at again until no first answer waits and does
     * not hold the ports after it back. Thread only. */
    ULONG SettleDeferred;
    /* a root port's SuperSpeed link warm-reset by an
     * inspection, its outcome not yet read (nonzero; counts the
     * inspections that found it still in reset); and a hub port's GET_STATUS
     * failures in a row, its look owed again up to HCD_HUB_LOOK_TRIES.
     * Thread only. */
    ULONG LinkRecovering;
    ULONG LookFails;
    /* . TolOc: a root port's
     * over-current episode; thread only. TolCompletions: transfers its
     * device completed with success or a short packet, counted by the event
     * path under the controller lock; TolCompletionsSeen, the thread's last
     * reading of it, for the location's stable progress. Each set by the
     * start (HcdEnumInit). The location's budget itself is the
     * extension's too: Tol.RootLoc for a root port, Tol.HubLoc by port
     * object for a hub's, set again when its hub is brought up. */
    XHCI_TOL_OC TolOc;
    ULONG TolCompletions;

    ULONG TolOffPpLost;
    ULONG TolCompletionsSeen;
    /* /4: the location's connect generation, bumped by every
     * connect and disconnect fed at it, written by the thread and read by
     * the event path's cycle mark under the controller lock; and the
     * reason a pre-PDO cycle under way is for (XHCI_TOL_CYCLE_*), thread
     * only. Each set by the start (HcdEnumInit). CycleCharge: the one
     * re-enumeration charge of the cycle pending at ConnectGen, shared by
     * every producer of it (HcdTolLocCharge), thread only. */
    ULONG ConnectGen;
    ULONG CycleReason;

    ULONG TolUnanswered;

    XHCI_ENUM_DEFER EnumDefer;
    XHCI_TOL_CYCLE_CHARGE CycleCharge;
    /* a root port's enumeration notes and their budget
     * (xhci_enum.h), cleared by the start. Thread only. */
    XHCI_ENUM_NOTES Notes;
    /* the VID:PID of the
     * device this attempt read the BOS of at High or Full Speed, kept here
     * because the attempt's teardown frees the device before a halt it
     * causes is seen. Thread only. */
    ULONG Usb2BosVidPid;
} HCD_PORT, *PHCD_PORT;

#define HCD_MAX_HUBS        ((ULONG)XHCI_TOPO_NODES)
#define HCD_HUB_MAX_PORTS   XHCI_HUB_MAX_PORTS
#define HCD_PORT_COUNT      (XHCI_MAX_ROOT_PORTS + HCD_MAX_HUBS * HCD_HUB_MAX_PORTS)
/* the places behind hubs whose identity is kept, the snapshot
 * header's entry count (xhci.h). */
#define HCD_ID_PLACES       XHCI_SNAPSHOT_HCD_IDPLACE_COUNT
#define HCD_PORT_WORDS      ((HCD_PORT_COUNT + 31UL) / 32UL)

/*
 * A deadline on the contract's clock, RdcuSvcClockMs (xhci_core.c), in
 * place of the bus driver's relative kernel timers that its thread polled
 * with a zero wait (record 0050, section 5, pair 1): a hub's re-arm tick
 * (HCD_HUB's RearmTimer) and the root links' warm-reset bound
 * (XHCI_CORE's LinkRecoverTimer). Armed: set and not yet seen due. Fired:
 * seen due, and due at every read until it is armed again, as a fired
 * kernel timer stays signalled. Due: the clock's value it comes at,
 * compared modularly (record 0034, section 4.3). Refused: arms past half
 * the clock's range, counted. Nothing fires it: it is seen due when its
 * caller next reads it, with no bound on how late that is. Its coming is
 * recognised only when it is first read (or stopped) less than half the
 * clock's range after its time; past that the answer is ambiguous: not due
 * while the clock less Due, unsigned, is 0x80000000 to 0xFFFFFFFF, due
 * again after a whole wrap (record 0050, question 913).
 */
typedef struct _XHCI_DEADLINE {
    ULONG Armed;
    ULONG Fired;
    ULONG Due;
    ULONG Refused;
    ULONG PollsLeft;       /* only used by synchronous waits */
    ULONG PollLimit;
    ULONG PollSample;
    ULONG PollProbeLeft;
    ULONG PollFinalLook;   /* caller checks again after the last probe stall */
    ULONG Held;                 /* XhciWaitHeld's one further wait taken */
} XHCI_DEADLINE, *PXHCI_DEADLINE;

VOID XhciDeadlineInit(PXHCI_DEADLINE d);
ULONG XhciDeadlineArm(PXHCI_DEADLINE d, ULONG ms);
ULONG XhciDeadlineDue(PXHCI_DEADLINE d);
VOID XhciDeadlineStop(PXHCI_DEADLINE d);
VOID XhciWaitArm(PXHCI_DEADLINE d, ULONG limitMs, ULONG stepMs);
ULONG XhciWaitSpent(PXHCI_DEADLINE d, const char *trace);
#define XHCI_WAIT_LATE_MS   100UL
#define XHCI_WAIT_MORE_MS   500UL
ULONG XhciWaitHeld(PXHCI_DEADLINE d, ULONG limitMs);
ULONG XhciWaitPollsSpent(PXHCI_DEADLINE d, const char *trace);
ULONG XhciWaitStartPollsSpent(PXHCI_DEADLINE d, ULONG stallUs, const char *trace);
ULONG XhciWaitCharge(PXHCI_DEADLINE d, ULONG polls, const char *trace);

/*
 * A hub the bus serves (xhci_hubctl.c): never a device
 * object of the host's. One per topology node at most (XHCI_TOPO_NODES),
 * each with HCD_HUB_MAX_PORTS port objects after the root ports. A hub
 * whose device left is Draining until every port of it has settled - each
 * waiting, as a root port does, for its own device's presentation to be
 * withdrawn - and the port it sat on waits for it (AwaitHub), so nothing
 * is enumerated at that place before the host has let go of what was
 * there. Thread only. Moved from the bus driver's header with the
 * controller's array of them (record 0050, section 5, pair 1).
 */
typedef struct _HCD_HUB {
    ULONG Used;             /* allocated: live or draining               */
    ULONG Draining;         /* its device has left                       */
    ULONG Index;            /* in hc->Hubs[]                             */
    PHCD_USB_DEVICE Device; /* its record while live                     */
    PHCD_PORT Upstream;     /* the port it sits on                       */
    ULONG SlotId;           /* the topology graph's key while live       */
    ULONG SpeedClass;       /* XHCI_SPEED_*                              */
    ULONG Tier;             /* the graph's: 0 on a root port             */
    ULONG Refused;          /* too deep: addressed, never configured     */
    ULONG Ports;            /* managed (XhciHubManagedPorts)             */
    XHCI_HUB_DESC Desc;
    ULONG Alternate;        /* 1: the multi-TT interface is selected     */
    struct _HCD_PIPE *Status; /* the status-change pipe                  */
    ULONG StatusBytes;      /* the report's length                       */
    ULONG StatusFailures;   /* completions in a row that failed          */
    ULONG Polled;           /* the pipe is unusable: polled instead      */
    ULONG PollPasses;
    ULONG Changed;          /* bit 0 the hub, bit n port n: to look at   */
    /* The SuperSpeed half of a USB 3 hub (hcd_sshub.c): Desc is
     * filled from SsDesc so the shared code reads one shape. */
    ULONG Usb3;
    XHCI_SSHUB_DESC SsDesc;
    ULONG ExtStatus;        /* answers GET_PORT_STATUS type 2            */
    /* Ports given up in SS.Disabled awaiting their re-arm (bit n port n),
     * and the deadline whose coming is one tick of their waits
     * (hcd_hub.c). RearmArmed: the deadline is armed and its tick not yet
     * taken; a deadline holds nothing of the host's, so the object may be
     * cleared with it armed. */
    ULONG RearmPorts;
    ULONG RearmArmed;
    XHCI_DEADLINE RearmTimer;
    /* Ports whose send to the hub's USB 2.0 half failed on the wire and
     * is tried again on the same tick (bit n port n; HcdHubFlapSend). */
    ULONG DisablePorts;
} HCD_HUB, *PHCD_HUB;

/*
 * active fallback, the hold (hcd_enum.c; xhci_link.h): a device on
 * a SuperSpeed root port sent back to its USB 2.0 companion. A small table
 * rather than a field per port: holds are rare, and a port object is one of
 * HCD_PORT_COUNT. Every entry is the thread's, except that
 * HcdHoldRequestUsb2 claims one and marks it Pending under the controller
 * lock; a full table refuses the request, counted.
 */
#define HCD_MAX_HOLDS               8UL

/* PDO recreations after a refused send-back that may fail on one root port
 * before its device is left refused with no PDO (hcd_enum.c,
 * hcdHoldResolve); a bus policy number. */
#define HCD_HOLD_RECOVER_TRIES      3UL

/* Why a send-back was asked for (HcdHoldRequestUsb2's `reason`). */
#define HCD_HOLD_REASON_UAS_NO_STREAMS  1UL /* UAS-only, no streams */
#define HCD_HOLD_REASON_SSP_REFUSED     2UL /* SuperSpeedPlus value */
#define HCD_HOLD_REASON_OTHER           3UL
#define HCD_HOLD_REASON_LINK_FLAP       4UL /* the bus's own, for a
                                             * link that keeps failing     */

typedef struct _HCD_HOLD {
    ULONG Used;             /* claimed                                   */
    ULONG Pending;          /* asked for; the thread has not acted yet   */
    ULONG Reason;           /* HCD_HOLD_REASON_*                         */
    ULONG Port;             /* the held SuperSpeed root port             */
    ULONG Unreadable;       /* passes its PORTSC read all ones while the
                             * request was pending                       */
    XHCI_LINK_HOLD Hold;    /* the pure state, xhci_link.c               */
    ULONG SettleGen;        /* SettleAsked when asked for    */

    ULONG QuietAt;
    ULONG QuietEpoch;
    ULONG SeenElsewhere;
    /* The held device's serial as its PDO creation read it, set with the
     * claim (HcdHoldRequestUsb2): XHCI_HOLD_TO_SER_* and, for an ID, its
     * key (XhciHoldToSerialKey); what a time-out's record keeps. */
    ULONG SerialForm;
    ULONG SerialKey;
} HCD_HOLD, *PHCD_HOLD;

/* the time-out of a UAS send-back whose companion stays idle,
 * and the window of the refusal's record it leaves, both as
 * XHCI_TOL_TICKS of this (at least 10 s); a bus policy number. */
#define HCD_HOLD_TIMEOUT_MS         10000UL

/* the refusal's record a time-out leaves on its root port
 * (XHCI_HOLD_TO_*, xhci_link.h), with the held vendor (15:0) and product
 * (31:16) id and the held serial's form and key (HCD_HOLD's). The
 * thread's. */
typedef struct _HCD_HOLD_TO {
    ULONG State;
    ULONG At;
    ULONG VidPid;
    ULONG SerialForm;
    ULONG SerialKey;
} HCD_HOLD_TO, *PHCD_HOLD_TO;
/* Hub ports remembered as deferred for the first answer. */
#define HCD_SETTLE_DEFER_HUB 16UL
#define XHCI_PSW_APPLY    RDCU_XHCI_PSW_APPLY
#define XHCI_PSW_REAPPLY  RDCU_XHCI_PSW_REAPPLY
#define XHCI_PSW_RESTORE  RDCU_XHCI_PSW_RESTORE
#define XHCI_PSW_GONE     RDCU_XHCI_PSW_GONE

/*
 * The core's state for one controller. Host is the host's handle, opaque to
 * the core; the rest are the bus driver's fields under their names, each
 * with the lock or context its comment states.
 */
typedef struct _XHCI_CORE {
    PVOID Host;             /* the host's handle, opaque to the core     */
    /* Record 0106. Set the binding before start and hold it through
     * release and firmware return. All phases run in serialized work
     * with no contract lock. RESTORE conveys a halt or fence proof.
     * GONE retires the bound state without any PCI access. */
    RDCU_STATUS (*PswHook)(void *context, RDCU_U32 phase);
    void *PswContext;
    RDCU_STATUS PswStartStatus;
    ULONG PswOwed;         /* Apply entered and Restore has not ended it */
    ULONG PswSafe;         /* stop proof retained for release/hand-back */
    ULONG PswGone;         /* this binding proved its PCI instance gone */
    ULONG PswStopSeen;     /* routing-owned stop has notified the host */
    ULONG PswStopProven;   /* successful stop, retained for repeat calls */
    ULONG BotTag;           /* work sequence; survives start-value reset */
    ULONG BotSleepGen;               /* each accepted system suspend */
    ULONG BotSleepMask;     /* portable sleep class; controller lock */
    RDCU_TOKEN CtlLockToken;    /* the controller lock's token, kept by
                                 * its holder from acquire to release */
    ULONG CommandTimeoutMs;     /* the start's command timeout (0: the
                                 * default), XhciCommandTimeoutSet */
    ULONG CommandAgeMs;         /* the backstop computed from it      */
    XHCI_TIMERS Timers;         /* the logical timers (xhci_timers.h) */
    ULONG CmdHeldEpoch;         /* the command and phase whose late      */
    ULONG CmdHeldGeneration;    /* watchdog rung was given its one       */
    ULONG CmdHeldPhase;         /* further wait, controller lock         */
    ULONG CmdHeldUntil;         /* and when that wait is over            */
    XHCI_TIMER_RUNG CmdRung;    /* the watchdog's last rung armed,
                                 * controller lock (issue 0012)       */
    RDCU_KEPT Kept;             /* the transfers the core holds, to be
                                 * told (record 0038's helper; record
                                 * 0039, question 145), controller lock */
    ULONG CtlAdmitted;          /* this start opened admission: its
                                 * release runs the completions and the
                                 * kept notices (record 0039)         */
    volatile ULONG CtlClosed;   /* RdcuCtlClose's word: the deferred
                                 * entry returns at once, no hold made */
    ULONG StopFenced;           /* the stop fenced a removed controller:
                                 * transfers on client pages end
                                 * cancelled rather than held          */
    /* start generation: bumped by every start, resume and in-place
     * recovery, each under the power gate (or before the thread runs), and
     * read by the backstop under it. Never reset. */
    ULONG TolStartGen;
    /* The mode-4 watchdog. Exclusive before delivery; controller lock
     * from admission through the last deferred run. */
    XHCI_MSG4_JUDGE Msg4Judge;
    ULONG Msg4JudgeGen;
    ULONG Msg4JudgeEvents;
    ULONG Msg4LookOwed;
    volatile ULONG CommonBufferPinned;
    ULONG StopPreserve;             /* an orderly PnP STOP is under way: the
                                     * drop keeps stopped PDOs dormant    */
    /* host never sets PortPdoRemoved: sweep Gone tickets each running pass
     * (record 0114); written by the start */
    ULONG GoneTicketPoll;
    ULONG RootHubStarted;           /* enumeration creates PDOs only then */
    /* HcdEnumDetach reads this under the controller lock. If a worker exists,
     * the host joins it before clearing this under that lock (record 0050). */
    volatile ULONG ThreadRunning;
    volatile ULONG ThreadStop;
    /* Enumeration (hcd_enum.c): the root ports, the device on each slot,
     * the DMA scratch, and the one EP0 transfer the thread waits for. */
    HCD_PORT Ports[HCD_PORT_COUNT];
    HCD_HUB Hubs[HCD_MAX_HUBS];     /* hcd_hub.c; thread only             */
    HCD_HOLD Holds[HCD_MAX_HOLDS];  /* (hcd_enum.c)                */
    HCD_HOLD_TO HoldTo[XHCI_MAX_ROOT_PORTS]; /* 50.5, root port n at n - 1 */
    struct _HCD_USB_DEVICE *SlotDevice[XHCI_MAX_SLOTS + 1];
    /* The enumeration's DMA scratch, given by the host at each start from
     * its common buffer (rdc-usb-windows's rdcu_hcd_dma.c) and taken back
     * at its release, VA NULL then: its address the contract's 32-bit
     * device address (record 0006, principle 2), which the host checks
     * below 4 GB (record 0050, section 5, pair 1). */
    PVOID ScratchVa;
    RDCU_DEVADDR ScratchPa;
    /* On-demand EP0 window for a configuration larger than ScratchVa's
     * control area. Work sequence and scratch retirement rules apply. */
    PVOID ConfigDmaVa;
    RDCU_DEVADDR ConfigDmaPa;
    RDCU_EVENT XferDoneEvent;           /* a device's Ep0Done was set          */
    ULONG Ep0Recoveries;            /* EP0 halted or refused a retire      */
    ULONG FuncReleasesAbandoned;    /* function releases given up after
                                     * HCD_CFG_RELEASE_TRIES (hcd_cfg.c)  */
    /* Record 0080: controller lock, ready at zero and deferred by slot. */
    RDCU_XHCI_CFG_LINK *CfgHead[XHCI_MAX_SLOTS + 1];
    RDCU_XHCI_CFG_LINK *CfgTail[XHCI_MAX_SLOTS + 1];
    RDCU_BOOL CfgRunning;   /* serialized work only */
    /* wTotalLength bounds a composite copy. Reserve it with the
     * core so selecting never adds an allocation refusal. */
    RDCU_U8 CfgComposite[0xFFFFUL];
    /* Staging's lists of transfer records, under the staging lock: the TDs
     * waiting for staging in arrival order, and the IN copy-outs that
     * could not map. Then the shared pool's slabs and the control slab,
     * a block of DMA memory with its device address. */
    LIST_ENTRY StageQueue;
    LIST_ENTRY StageCopyQueue;
    struct _HCD_STAGE_SLAB *StageSlabs;
    ULONG StageSlabCount;
    ULONG StageSlabsFree;
    PUCHAR StageCtlVa;
    RDCU_DEVADDR StageCtlPa;
    ULONG StageCtlBusy;
    volatile LONG StageClosed;
    ULONG StagePassBusy;
    ULONG StagePassAgain;
    ULONG StagePassNo;
    volatile LONG StageOwners;
    volatile LONG StageTimerSet;
    ULONG StageDeferredClosed;      /* drain finished; staging lock */
    ULONG StagePending;             /* deferred pass owed; staging lock */
    ULONG StageRunning;             /* deferred pass executing; staging lock */
    ULONG StageHeld;                /* deferred pass parked by test hold; staging lock */
    ULONG StageTimerArmed;
    ULONG StageRetryMs;

    RDCU_XHCI_STAGE_OPTIONS StageOptions; /* controller lock while stopped */
    ULONG StageActive;                   /* controller lock, through release */
    ULONG Staging;

    ULONG QemuDropLate;
    ULONG StageMapInject;

    /* The readings, noted at the stop. */
    ULONG StageSlabsShort;
    ULONG StageSlabsHigh;
    ULONG StageNoReserve;
    ULONG StageWaits;
    ULONG StageControlWaits;
    ULONG StageReserveTakes;
    ULONG StageSmallTakes;
    ULONG StageSharedTakes;
    ULONG StageMapFails;
    ULONG StageGiveups;
    ULONG StageWindowMaps;
    ULONG StageCopyBytesLo;
    ULONG StageCopyBytesHi;
    ULONG StageCopyTicks;
    ULONG StageCopyLongest;
    ULONG StageTdBytesMax;
    ULONG StageTdElementsMax;
    ULONG StageForeignAddress;
    ULONG IsoStageRefused;
#if defined(XHCI_FLAVOUR_QEMU)

    ULONG StageHoldPoint;
    ULONG StageHoldPhase;
    struct _HCD_XFER *StageHoldX;
    ULONG StageHoldPolls;
#endif
    /* The records the event path retired, completed by the deferred work
     * after the lock's release; controller lock. */
    LIST_ENTRY DoneList;
    ULONG WidePoolsKept;            /* cumulative, controller lock */
    ULONG WideEnabled;
    struct _HCD_WIDE_ENTRY *WidePool;
    PXHCI_TRB WideScratch;          /* HCD_WIDE_SCRATCH_TRBS, after the
                                     * entries; NULL without a pool       */
    struct _HCD_XFER *RefillHead;
    ULONG CancelWork;               /* some pipe has CancelPending        */
    ULONG RetryWork;                /* some queue has RetryWanted (,
                                     * HcdCfgRetryService)                */
    ULONG QemuStreamQuirk;          /* QEMU's xHCI (1B36:000D), at
                                     * each start      */
    ULONG StreamSetDeqUntrusted;    /* the Intel 7 Series xHCI
                                     * (8086:1E31), or the qemu flavour's
                                     * fault 33, at each start: stream opens may be
                                     * acknowledged to the contract      */
    ULONG DeqErrorExit;             /* the Error exit's one
                                     * send under way (hcdCfgErrorExit);
                                     * thread only                        */
    struct _HCD_USB_DEVICE *EndpointDeqRefused;
                                    /* device whose endpoint would not stop
                                     * or whose dequeue was refused after
                                     * retries (hcdCfgFault). Thread only. */
    ULONG EndpointDeqCycled;        /* its cycle already queued */
    ULONG ThreadCommandDepth;       /* HcdThreadCommand calls in progress:
                                     * the resync runs at the outermost   */
    ULONG IsoStartsSia;             /* explicit StartFrame sent as SIA     */
    ULONG IsoStartsFirstFrameId;    /* no CFC: a flow's first TD's Frame ID */

    ULONG IsoQueueMs;               /* effective queue setting for the start */
    ULONG IsoQueueFallback;         /* opt-in segment refused: setting-zero start */
    ULONG IsoDeepPipes;
    ULONG_PTR IsoDeepRetried;       /* private rings with
                                     * HCD_ISO_DEEP_MOST_XFERS records not
                                     * built, tried once more with fewer */
    ULONG IsoDrainRetry;            /* a mapped group awaits a clean drain */
    ULONG IsoFenceEpoch;
    PHCD_PIPE IsoDeepRetiring;
    PHCD_PIPE IsoDeepReap;
    ULONG IsoWideRings;             /* active for a contract controller start */
    ULONG IsoCapOut;                /* setting-zero event charges */
    ULONG IsoOptionalOut;           /* opt-in charges above those, both with
                                     * credits pending a clean drain */
    ULONG IsoOptionalPending;
    ULONG IsoWideCapOut;
    ULONG IsoCreditsPending;
    ULONG IsoWideCreditsPending;
    ULONG IsoEventTried;
    ULONG IsoEventTrbs;             /* the private segment's, 0 without one */
    PVOID IsoEventVa;
    RDCU_DEVADDR IsoEventPa;
    ULONG IsoPagesBuilt;
    ULONG IsoPagesRefusedBudget;
    ULONG IsoPagesRefusedMemory;
    ULONG IsoPagesRetiredCount;
    ULONG IsoPageLargestTrbs;
    ULONG IsoPageLargestPackets;
    ULONG IsoBeiTds;
    /* 1 while the thread
     * drops every device for a containment (HcdEnumContain), so that
     * HcdDevicePdoGone marks the PDOs it takes off the bus on 98 SE and
     * ME. Thread only. CarryArmed: set once, under PdoListLock, with the
     * first PDO so marked and never cleared, so a controller that never
     * marked one - every controller on 2000 and later - reads no carry. */
    ULONG ContainDropping;
    XHCI_TRB IsoTrbs[XHCI_XFER_MAX_ISO_PAGE_TRBS];
    ULONG IsoTdLengths[XHCI_XFER_MAX_ISO_PAGE_PACKETS];
    ULONG DevicesKept;              /* freed with URBs left: DMA not stopped */
    ULONG Ep0Resets;
    ULONG EnumCommandsRefused;
    ULONG EnumCommandsTimedOut;
    ULONG EnumDisableFailures;
    ULONG EnumTransfersTimedOut;
    /* Of those, the ones whose device had left: no reset. */
    ULONG EnumTransfersDeparted;

    ULONG EnumCommandsBusy;
    ULONG EnumCommandsBusyCleared;
    /* drains the thread queued while it waited for a
     * completion of its own, a command's or an EP0 transfer's (hcd_enum.c,
     * hcdThreadWaitDrain). Thread only. */
    ULONG EnumWaitDrains;
    /* Removal and the TT (; hcd_enum.c, hcd_hub.c): endpoints
     * stopped so a leaving device's URBs complete before its slot goes,
     * hub ports given up after their attempts, CLEAR_TT_BUFFER sent and
     * refused. Thread only; outside the matrix's counter block. */
    ULONG TeardownStops;
    ULONG TeardownStopFailures;
    ULONG HubPortsGivenUp;
    ULONG SsHubPortsRearmed;        /* given-up SuperSpeed hub ports put
                                     * back to RxDetect (hcd_hub.c)       */
    ULONG HoldRecoverGiveUps;       /* devices left with no PDO after a
                                     * refused send-back's recreation
                                     * failed: at HCD_HOLD_RECOVER_TRIES,
                                     * or their re-enumeration, refused in
                                     * place, failing for good
                                     * (hcd_enum.c)                       */
    ULONG HubResumes;               /* hub ports resumed by the bus       */
    ULONG HubResumesFailed;         /* ... given up after their tries     */
    ULONG TtBufferClears;
    ULONG TtBufferClearFailures;

    /* The device layer (hcd_dev.c). */
    RDCU_EVENT CmdDoneEvent;
    volatile ULONG CmdDoneCode;
    volatile ULONG CmdDoneControl;
    volatile ULONG CmdDoneLost;
    ULONG SlotFatalEvents;
    /* Per port bits (HCD_PORT_COUNT locations; PortChange the root ports'
     * alone), under the controller lock: changed (the event DPC), and the
     * PDO handshake (hcd_pdo.c). */
    ULONG PortChange[HCD_PORT_WORDS];
    ULONG PortPdoStarted[HCD_PORT_WORDS];
    ULONG PortPdoRemoved[HCD_PORT_WORDS];
    /* CYCLE_PORT, or a RESET_PORT that failed (HcdEnumCycle): the port's
     * device dropped and enumerated afresh if it is still the one that PDO
     * serial stands for. */
    ULONG PortCycle[HCD_PORT_WORDS];
    ULONG PortCycleSerial[HCD_PORT_COUNT];
    /* the cycle a function
     * driver asked after its own reset failed (IOCTL_XHCI98_RESUME_STATE,
     * XHCI98_RESUME_OP_CYCLE), charged to the location's re-enumeration
     * budget when the thread carries it out, as HcdCfgCycle charges a
     * failed RESET_PORT's. Cleared with PortCycle. Controller lock. */
    ULONG PortCycleCharge[HCD_PORT_WORDS];

    ULONG PortRepresent[HCD_PORT_WORDS];
    ULONG PortRepresentSerial[HCD_PORT_COUNT];
    /* Thread requests (hcd_enum.c), under the controller lock. */
    ULONG SlotsInvalidated;         /* HCRST took every slot              */
    /* An invalidation raised without proof the controller stopped (its
     * controllerStopped 0) and not yet followed by a completed HCRST
     * (XhciSlotInit): the drain waits for a proof (HcdEnumService). */
    ULONG SlotsUnproven;

    ULONG ResumeInvalidating;
    ULONG ResumeSlotsInvalidated;
    ULONG ResumeKeepReady;          /* confirmed resume invalidation */
    ULONG ResumePortReady;          /* local pass after a restore */
    /* Set by the resume for either pass, cleared once the thread has
     * settled it (including when another invalidation supersedes it):
     * the D0 waits for it before it completes, so no function driver above
     * - started again only after its parent's D0 - submits to a device
     * the thread has not yet kept or dropped (hcd_power.c, hcdD0Finish). */
    volatile LONG ResumeKeepPending;
    ULONG ResumeKeepOn;
    ULONG ResumeKeepBot;
#if defined(XHCI_FLAVOUR_QEMU)
    ULONG QemuBotDelayMs;
#endif
    ULONG LinkKeepOn;
    ULONG SsFlapFallback;
    ULONG Usb2FlapGuard;
    ULONG Usb2FlapCount;
    ULONG Usb2FlapWindowMs;
    ULONG Usb2FlapBackoffMs;
    XHCI_U2_FLAP Usb2Flap[XHCI_MAX_ROOT_PORTS]; /* serialized work */
    ULONG ResumeKept;               /* devices restored in place          */
    ULONG ResumeKeepRefused;        /* not kept, by XhciEnumResumeKeep    */
    ULONG ResumeKeepFailed;         /* kept, then dropped: the restore
                                     * failed                              */
    /* ResumePhase is XHCI98_RESUME_PENDING from the
     * controller's suspend (hcd_power.c, hcdSuspendSettled) to its resume's
     * end - in hcdResume when that failed (XHCI98_RESUME_FAILED) or did not
     * re-initialize, else at the end of the thread's invalidation pass
     * (HcdEnumService) - and MarkGen counts those ends, so a device's
     * QuietMark counts for one sleep only. Controller lock. */
    ULONG ResumePhase;
    ULONG MarkGen;

    ULONG TerminalReleased;
    /* Retry evidence belongs to the controller work sequence. RetryBreak
     * is published and consumed under the controller lock. */
    XHCI_TOL_RETRY_PORT RetryPort[XHCI_MAX_ROOT_PORTS];
    ULONG RetrySweep[XHCI_MAX_ROOT_PORTS];
    UCHAR RetryManaged[XHCI_MAX_ROOT_PORTS];
    UCHAR RetryFeed[XHCI_MAX_ROOT_PORTS];
    ULONG RetryHaveLast;
    ULONG RetryLast;
    ULONG RetryBreak;
    /* Serialized resume only, controller lock held: admitted note value. */
    ULONG RetryResumeTerminal;
    /* A transfer was published on a controller not initialized since the
     * save gate armed (hcd_dev.c, XhciSlotSaveBusy; hcd_io.c,
     * HcdIoMapped): the saved image is not committed, or not restored. */
    ULONG SavePublished;
    ULONG EnumTeardownPending;     /* set at attach, cleared after teardown */
    ULONG EnumDetachRequested;      /* the root hub is going               */
    RDCU_EVENT EnumDetachDone;
    ULONG ScratchTainted;           /* a timed-out EP0 transfer may DMA    */
    /* the slot whose EP0 transfer
     * the thread's wait abandoned for a cycle, 0 for none. The controller
     * may still own that TD and write the scratch, so no thread control
     * transfer goes out until that slot's Disable Slot completes or HCRST
     * takes it; a Disable Slot that fails sets ScratchTainted. Thread
     * only. ThreadEp0Dev: the device the thread's control transfer is
     * outstanding on, NULL between them, under the controller lock, so a
     * cycle mark for it can end the wait (HcdTolCycleMark). */
    ULONG ScratchHeld;
    struct _HCD_USB_DEVICE *ThreadEp0Dev;
    ULONG SlotSweep;                /* Abandoned records await Disable Slot */
    volatile ULONG CmdDonePA;       /* the completed command's TRB        */

    XHCI_LEFT_DEBT Left;
    ULONG CmdWaitLeave;

    XHCI_CMD_ABORT_MARK CmdAbort;
    ULONG IsolationApplies;
    /* Nonzero only inside XhciAdaptStreamsOpen (record 0123): its commands
     * wait as on a listed controller, whatever IsolationApplies says, so a
     * clean abort fails the device and not the controller. No route leave
     * comes with it. */
    ULONG StreamsOpenAlone;

    ULONG InputHeldSlot;

    ULONG CmdTeardown;
    ULONG EnumCommandsAborted;      /* the verdict "aborted" (25)         */
    ULONG CmdWaitLefts;             /* waits a route's bit ended          */
    ULONG CmdVerdictWaits;
    ULONG CmdLeftRefused;           /* submissions refused under the debt */
    ULONG CmdEnableRefused;         /* Enable Slots refused while held    */
    ULONG CmdLeftSettled;           /* debts cleared                      */

    XHCI_ENUM_DEFERS EnumDefers;
    ULONG EnumDeferredResumed;      /* deferred ports put back to Empty   */
    ULONG EnumDeferredDropped;      /* obligations that no longer applied */
    ULONG CmdSettleCommands;        /* settlement commands that succeeded */
    ULONG CmdFrozenRefused;         /* a frozen device's commands refused */
    ULONG DevFailedAlone;           /* devices failed alone              */
    volatile ULONG PortEvents;

    /* The poller (xhci_poller.c; record 0034, step 4): the values the
     * start settled (the host reads them into this copy), the owner state
     * and the interval observation under the poll lock (RdcuSvcPollLock,
     * after the controller lock, never before). The period's inputs:
     * PollPortsBusy, published by the thread under the controller lock;
     * PollLastEvents and PollLastEventTime, the poll run's own under the
     * controller lock. PollContainAsked: the thread asked a recovery to
     * contain an owed retirement. PollOwedState: the bus state of
     * Poll.Owed, under the poll lock. */
    XHCI_TICK_CTL Tick;          /* controller lock; record 0076 */
    /* Connected interval from start/delivery; controller lock or work. */
    ULONG PollConnected;
    XHCI_POLL_VALUES PollValues;
    XHCI_POLL_STATE Poll;
    XHCI_POLL_OBS PollObs;
    ULONG PollPortsBusy;
    ULONG PollLastEvents;
    ULONG PollLastEventTime;
    ULONG PollEventSeen;
    ULONG PollContainAsked;
    ULONG PollOwedState;            /* XHCI_POLL_BUS_* of Poll.Owed; PollLock */
#if defined(XHCI_FLAVOUR_QEMU)
    /* The test build's dead line (record 15 section 11), latched at each
     * start by the host, N + 1 in the value (0 off), latched N ms after
     * the start's grant; from then the ISR queues no drain and its claims
     * are withheld from the watcher (QemuDeadClaims, which the host's
     * interrupt entry counts) and every look reads asserted. */
    ULONG QemuDeadLine;
    volatile ULONG QemuDeadLatched;
    ULONG QemuDeadAt;
    volatile LONG QemuDeadClaims;
#endif

    ULONG StrictOn;

    ULONG StreamDeqRepair;
    XHCI_STRICT_RUN Strict;
#if defined(XHCI_FLAVOUR_QEMU)

    ULONG QemuBigRefuse;

    ULONG QemuIsoRing;
#endif
#if defined(XHCI_FLAVOUR_QEMU)

    ULONG QemuSuspHoldDx;
#endif
#if defined(XHCI_FLAVOUR_QEMU)
    XHCI_TEST_INPUT TestInput;
    XHCI_TEST_FAULT TestFault;
    XHCI_TEST_ENGINE TestEngine;
#endif
#if defined(XHCI_FLAVOUR_QEMU)

    XHCI_TEST_ROUTES TestRoutes;
#endif
    ULONG DoorWithdrawn;            /* past the deadline, taken off EP0    */
    /* The device matrix's counters (xhci_counters.h), zeroed at every
     * start; CountersStart numbers the starts, from 1 and across every
     * controller of this image (hcd_log.c), so the harness can
     * tell a restart from a block that did not move. */
    /* Record 0082: private attempted-start facts. Exclusive start work;
     * no contract lock, invalidated by the first reset and consumed by
     * the adapter's reset. Never a host-maintained part-state slot. */
    /* Exclusive lifecycle/start work, no contract lock: adapter alone
     * writes mapping/started, part power grants own only actual power. */
    ULONG QuirkMapped;
    ULONG QuirkStarted;
    ULONG QuirkPowerAllowed;
    ULONG QuirkPowerOwned;
    /* Controller lock; allocation to destruction, never reset at start. */
    ULONG FlushBusy;
    ULONG AttemptPrepared;
    ULONG MsiAvoidDecided;
    ULONG QuirkAttemptIdentity;
    ULONG QuirkAttemptKnown;
    XHCIHC_COUNTERS Counters;
    /* The serial-number instance ids (33.2; hcd_enum.c, hcd_pdo.c), by
     * the controller thread: devices named by their serial, devices whose
     * serial string was read but is no instance id, devices whose read
     * failed every try, and devices whose serial a listed PDO of the same
     * VID and PID already carried - each of the last three on the
     * location form. Never zeroed. */
    ULONG SerialIdsTaken;
    ULONG SerialIdsRefused;
    ULONG SerialReadsFailed;
    /* arrivals deferred for a failed serial read at a port that
     * remembers their serial form, those a later read published, and
     * those whose reads were all spent. Never zeroed; thread only. */
    ULONG SerialDeferrals;
    ULONG SerialDeferOk;
    ULONG SerialDeferFailed;

    XHCI_ID_PLACE IdPlaces[HCD_ID_PLACES];
    ULONG IdPlaceClock;

    ULONG FastPollMode;
    ULONG FastPollOpened;
    ULONG FastPollFallbacks;
    /* The kept controller sequence's state, as the miniport's extension. */
    XHCI_EXTENSION Hc;

    ULONG SettleAsked;
    ULONG SettleDone;
    ULONG SettleCapMs;
    ULONG SettlePortMs;
    ULONG SettleWaits;
    ULONG SettleTimeouts;
    ULONG SettleAborts;
    ULONG SettleDeferrals;
    ULONG SettleLastMs;
    ULONG SettleDeferredNow;        /* a port deferred; thread only       */
    /* A root link's warm reset still in progress past this is the
     * controller's failure (hcd_enum.c): one deadline for every root link
     * in recovery, armed again by each warm reset, by the thread alone,
     * and stopped as it leaves (rdc-usb-windows's rdcu_hcd_ctl.c), where
     * it is also initialised (record 0050, section 5, pair 1). */
    XHCI_DEADLINE LinkRecoverTimer;
    struct {
        ULONG RootPort;             /* 0: the entry is free               */
        ULONG Route;                /* the hub's own Route String         */
        ULONG Number;               /* the port on that hub               */
    } SettleDeferHub[HCD_SETTLE_DEFER_HUB];
    ULONG SettleDeferHubFull;       /* a deferral did not fit: every hub
                                     * port rebuilt is taken as deferred */

    ULONG SuspOn;
    ULONG PowerEpoch;
    ULONG PowerDown;
    ULONG WakeSeq;
    ULONG ClockResolutionMs;    /* Host contract clock, from start */
    ULONG SuspClockMs;
    XHCI_SUSP_FUNC SuspFuncs[XHCI_FUNC_MAX];
    RDCU_XHCI_SUSP_FACTS SuspFacts;
    RDCU_XHCI_SUSP_ACTION SuspAction;
    XHCI_SUSP_IDLE_FUNC SuspIdle[XHCI_FUNC_MAX];
    /* 36.33's bounded log lines: notes taken this start (hcdSuspNote), and
     * the port of the callback just claimed, noted outside the lock. */
    volatile LONG SuspNotes;
    ULONG SuspNoteCallPort;

    ULONG HubSpeedFallback;
    ULONG HubSpeedNotes;

    ULONG Usb2Bos;
    /* The devices whose read did not end cleanly (xhci_enum.h), kept for
     * this start: a controller recovery does not clear it. */
    XHCI_ENUM_BOS_MEMO Usb2BosMemo;
    /* The transfer size:
     * the readings since the start, zeroed and the value latched by each
     * start (hcd_ctl.c), and the class drivers' records (hcd_urb.c), kept
     * across starts. Controller lock, but CommandBytes, which only a start
     * writes, before any device PDO can ask. */
    XHCI_XSTAT Xstat;
    XHCI_XPIPE_STATS Xpipe;         /* 36.24; controller lock            */
    /* the stream trace, live
     * and the last capture, and the capture's number, reason, time and the
     * live head at it. Controller lock. */
    ULONG TraceHead;
    ULONG Trace[XHCI_SNAPSHOT_TRACE_ENTRIES][XHCI_SNAPSHOT_TRACE_ENTRY_WORDS];
    ULONG TraceCap[XHCI_SNAPSHOT_TRACE_ENTRIES]
                  [XHCI_SNAPSHOT_TRACE_ENTRY_WORDS];
    ULONG TraceCapSeq;
    ULONG TraceCapWhy;
    ULONG TraceCapAt;
    ULONG TraceCapHead;

    ULONG ShutLatched;
    /* The DMA adapter's map-register grant as the start applied it (the
     * test build's cut included), which the direct path's chunk plan and
     * wide claim read (xhci_xferio.c, hcdPlanChunk, hcdWideClaim): the
     * host writes it at each start, under the controller lock, after its
     * adapter has given the grant and before anything is enumerated.
     * Appended at the end, so that no field moves (design record 0058,
     * step 2, question 893). */
    ULONG MapGrant;
    /* The adapter's own grant, before the test build's cut, which the
     * promotion's decision reads (xhci_xferio.c, XhciXferPromoteDecide):
     * only the register-free grant promotes. The host writes it beside
     * MapGrant. Appended at the end, so that no field moves (design
     * record 0058, step 3, question 893). */
    ULONG MapGrantRaw;
    /* The log export's state of the notes (xhci_logx.c; design record
     * 0060, section 5.1, question 1180), under the controller lock: Valid
     * and Epoch, the start epoch the rest belongs to, reset by the first
     * look that finds StartEpoch another (Clears kept); Drained, the bytes
     * the drains took this start; DrainEnd and LastByte, the front's
     * position and the byte taken at the last drain that took one;
     * Untouched, nothing yet left the ring this start; DroppedSeen, the
     * overwrites at the last look, and DroppedSinceDrain, a look saw more
     * since that drain; ClearAt, ClearLive and Clears, the last clear's
     * record number, whether it is within 2^31 records, and the clears
     * counted. Appended at the end, so that no field moves. */
    struct {
        ULONG Valid;
        ULONG Epoch;
        ULONG Drained;
        ULONG DrainEnd;
        ULONG LastByte;
        ULONG Untouched;
        ULONG DroppedSeen;
        ULONG DroppedSinceDrain;
        ULONG ClearAt;
        ULONG ClearLive;
        ULONG Clears;
    } Logx;
    /* The host's clock (RdcuSvcClockMs) at the last reading of MFINDEX
     * that moved the published frame number (XhciFrameRead and
     * XhciFrameSample, xhci_init.c), for the lap's guard of design record
     * 0063, section 4.1, rule 5; controller lock. Appended at the end,
     * outside the extension, so that no field moves. */
    ULONG FrameClockMs;
} XHCI_CORE, *PXHCI_CORE;

#define XhciCoreFromExt(ext) \
    ((PXHCI_CORE)((PUCHAR)(ext) - XHCI_FIELD_OFFSET(XHCI_CORE, Hc)))

PXHCI_CORE XhciCoreCreate(PVOID host);
VOID XhciCoreFree(PXHCI_CORE core);

/* Read after capability validation, in the same contexts as HcInfo. */
#define HCD_ISO_PIPE_MODE(hc) \
    (((hc)->Hc.HcInfo.Lec ? XHCI_PIPE_ISO_LEC : 0UL) | \
     ((hc)->Hc.IsoTbcEnabled ? XHCI_PIPE_ISO_ETE : 0UL) | \
     ((hc)->Hc.HcInfo.HciVersion < XHCI_HCIVERSION_1_0 ? \
          XHCI_PIPE_ISO_PRE_1_0 : 0UL))

#endif
