/*
 * rdcutbt.h - the USB4 and Thunderbolt connection manager's part of the
 * host contract (design record 0051, section 5; roadmap task 5.4). A host
 * that runs the connection manager through the contract includes it after
 * rdcuhost.h; it is under the same version, RDCU_CONTRACT_VERSION, from
 * minor 7, and as unstable as the rest of 0.x.
 *
 * It includes no header: the state is opaque, RDCU_TBT, and no type of
 * src/usb4 crosses the boundary. No service is added: the adapter,
 * src/usb4/rdcutbt.c, asks for the memory, DMA, clock, stall, sleep, log,
 * cancel word, atomic, PCI configuration and register services of
 * rdcuhost.h alone.
 *
 * From minor 12, the part of PCI Express hot plug done by the driver
 * (design record 0059, section 6), a handle of its own, RDCU_PCIHP, at the
 * end of this header: its adapter, src/usb4/rdcupcihp.c, asks for the
 * memory, clock, log, cancel word, atomic and wake services and for
 * RdcuSvcPciReadAt and RdcuSvcPciWriteAt with the reach a grant gives them.
 *
 * From minor 17 (design record 0064): the view, RdcuTbtView, what the
 * connection manager holds of its fabric for a host's tool, built by
 * src/usb4/rdcutbv.c over the status record's builder (src/usb4/cm_status.c),
 * which a host that links rdcutbt.c links beside it; and the settings
 * table's version 2, RDCU_TBT_SET_PCIE_TUNNEL.
 *
 * The handle. The host interface (the NHI, PCI class 0C0340 and the
 * Thunderbolt controllers' own) has an RDCU_HOST of its own, with a cancel
 * word of its own, beside the one of each USB controller. Every entry below
 * runs in that handle's work context: never two at once, and the host runs
 * no other entry of the handle while RdcuTbtWork runs or is parked, but
 * RdcuTbtAsk. Nothing here takes a lock of the contract, and no lock of the
 * contract is held at any entry. A service the adapter calls may not call
 * an entry of the same handle but RdcuTbtAsk: one that does is refused
 * (RDCU_E_BUSY, RDCU_WORK_IDLE or RDCU_FALSE) and counted.
 *
 * A host with no thread runs RdcuTbtWork on a work stack of the handle's
 * own (RDCU_TBT_NEEDS), and its RdcuSvcSleep parks that stack past the
 * call's budget (record 0007). The polls of an inline wait made on this
 * handle run the deferred entries (RdcuCtlDeferred) of the host's USB
 * controllers, so that a device behind a dock keeps working through a
 * connection manager's wait, and never an RdcuTbt entry and never any
 * RdcuCtlWork.
 *
 * The cancel word of the handle. RDCU_CANCEL_GONE ends every wait and
 * every access: nothing more is read or written. RDCU_CANCEL_STOPPING ends
 * nothing: it is read at a pass boundary only, where it makes the next pass
 * the stop, and a wait it cuts short is made up by stalls. A host of this
 * handle need not set it: RdcuTbtAsk(RDCU_TBT_ASK_STOP) is the stop. When
 * the recovery of a lost host interface ends for good (its rings could not
 * be proven stopped) the adapter reads the interface as gone and calls
 * RdcuSvcWaitCancel(host, RDCU_CANCEL_GONE) itself; a register that reads
 * all ones is not that, and may be recovered from in a later pass.
 *
 * The fine count. RdcuSvcClockFine is here a clock and not statistics
 * alone: the connection manager's microsecond clock is made of it where
 * RDCU_TBT_START.FineRate is not 0. It may run slow or stand still (every
 * wait also counts the time it asked for); it may not run fast, so FineRate
 * is rounded up. A reading on another processor than the one before counts
 * no time.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUTBT_H
#define RDCUTBT_H

#if !defined(RDCUHOST_H)
#error rdcutbt.h is included after rdcuhost.h
#endif

/* The connection manager's state for one host interface. */
typedef struct RdcuTbt      RDCU_TBT;

/* ---- What a host gives and gets ------------------------------------ */

/* The settings, pushed by index, the rules of RDCU_START.Settings: entry i
   carries Id i, every one is required, an index is never renumbered or
   reused, a new one takes the next index and the table's version goes up.
   A value outside its range is held to it or replaced by the default, as
   cm_vals.c has it. The stored name of each in rdc-usb-windows is given;
   the names and defaults a host stores are the maintainers'. Version 2
   (minor 17; record 0064, section 5): RDCU_TBT_SET_PCIE_TUNNEL. */
#define RDCU_TBT_SET_TABLE_VERSION      2UL
#define RDCU_TBT_SET_MODE               0UL     /* RdcUsbCmMode: 0 off, 1 automatic, 2 the firmware client on an unlisted Intel id, 3 the software one forced */
#define RDCU_TBT_SET_APPROVE            1UL     /* RdcUsbCmApprove: 0 or 1 */
#define RDCU_TBT_SET_POLL_IDLE_MS       2UL     /* RdcUsbCmPollIdleMs */
#define RDCU_TBT_SET_CMD_TIMEOUT_MS     3UL     /* RdcUsbCmCmdTimeoutMs */
#define RDCU_TBT_SET_APPROVE_TIMEOUT_MS 4UL     /* RdcUsbCmApproveTimeoutMs */
#define RDCU_TBT_SET_USB3_TUNNEL        5UL     /* RdcUsbCmUsb3Tunnel: 0 or 1 */
#define RDCU_TBT_SET_LANE_BONDING       6UL     /* RdcUsbCmLaneBonding: 0 or 1 */
#define RDCU_TBT_SET_PREOS_CLEANUP      7UL     /* RdcUsbCmPreOsCleanup: 0, 1 or 2 */
#define RDCU_TBT_SET_ASM_PCIE7          8UL     /* RdcUsbCmAsmediaPcie7Credits: 0 or 1 */
#define RDCU_TBT_SET_USB4_V2            9UL     /* RdcUsbCmUsb4V2: 0 or 1 */
#define RDCU_TBT_SET_GEN4_RECOVERY      10UL    /* RdcUsbCmGen4LinkRecovery: 0 or 1 */
#define RDCU_TBT_SET_SLEEP_ENTRY        11UL    /* RdcUsbCmSleepEntry: 0 or 1 */
/* The software connection manager's PCI Express tunnels: 0 none is built
   and no new router chained behind one is served, 1 (the default) as
   RdcUsbCmApprove has them; another value is taken as 1 and logged. Not
   used under the firmware's connection manager, whose tunnels a host
   leaves out by its grant (record 0064, section 5). The stored name is
   proposed. */
#define RDCU_TBT_SET_PCIE_TUNNEL        12UL    /* RdcUsbCmPcieTunnel: 0 or 1 */
#define RDCU_TBT_SET_PCIE_TUNNEL_DEFAULT 1UL
#define RDCU_TBT_SET_COUNT              13UL

/* What a software instance hands the next one on the same function: the
   tunnels it owns and whether the clean-up at start has run, kept by the
   host in this block between the two (across a stop and a start, a state's
   destruction and the next one's creation), never across a restart of the
   system. Opaque, all zero for none. Its age is held to two minutes of
   RdcuSvcClockMs and its function's identity is checked: an older one, or
   another function's, is taken for none. Word 0 marks a block as one of
   these, word 1 is the format it was written in and word 2 the bytes of it
   that hold the record: a block whose three are not those of the adapter
   that reads it is taken for none and discarded, so that a host may keep it
   across a change of the adapter. Once a start's ask is accepted the
   host's copy is spent: it zeroes it and keeps what RdcuTbtCarry gives at
   the end. */
#define RDCU_TBT_CARRY_WORDS    128UL
#define RDCU_TBT_CARRY_MARK     0x43425452UL    /* word 0 */
#define RDCU_TBT_CARRY_FORMAT   1UL             /* word 1: goes up with any change of what follows */
typedef struct RdcuTbtCarryBlock {
    RDCU_U32    Word[RDCU_TBT_CARRY_WORDS];
} RDCU_TBT_CARRY;

/* What the host gives with the start's ask. Read during RdcuTbtAsk only;
   the adapter copies it, the settings included. */
typedef struct RdcuTbtStart {
    RDCU_U32            Version;        /* RDCU_CONTRACT_VERSION the host implements */
    RDCU_U32            Size;           /* sizeof(RDCU_TBT_START) */
    RDCU_PCI_ID         Id;
    RDCU_U32            Subsystem;      /* PCI dword 2Ch: subsystem vendor 15:0, device 31:16 */
    RDCU_WINDOW         Bar0;           /* RDCU_WINDOW_MEMORY */
    const RDCU_SETTING *Settings;       /* SettingCount entries, by index */
    RDCU_U32            SettingCount;   /* at least RDCU_TBT_SET_COUNT */
    RDCU_U32            SettingsVersion;    /* RDCU_TBT_SET_TABLE_VERSION the host filled */
    RDCU_U32            ClockResolutionMs;  /* RdcuSvcClockMs's, 1 to 16 */
    RDCU_U32            FineRate;       /* RdcuSvcClockFine counts per ms, rounded up; 0: none; any value */
    const RDCU_TBT_CARRY *Carry;        /* what the instance before on this function left; RDCU_NULL: none */
} RDCU_TBT_START;

/* What a start ended with. */
#define RDCU_TBT_KIND_NONE      0UL     /* no connection manager runs: the interface is left as it was */
#define RDCU_TBT_KIND_FIRMWARE  1UL     /* the client of the controller's firmware connection manager */
#define RDCU_TBT_KIND_SOFTWARE  2UL     /* the USB4 software connection manager */

typedef struct RdcuTbtStarted {
    RDCU_U32    Kind;                   /* RDCU_TBT_KIND_* */
    RDCU_U32    Inert;                  /* KIND_NONE: why (cm_vals.h's CM_INERT_*), for the log */
    RDCU_U32    Reason;                 /* the selection's reason (tbt_hw.h's TBT_INERT_*), for the log */
    RDCU_U32    Ports;                  /* KIND_SOFTWARE: the host router's USB4 ports */
} RDCU_TBT_STARTED;

/* What RdcuTbtCreate states, before any step that can wait. The stack,
   provisional: MSVC 6.0's frames on x86 summed down the deepest path of
   every sequence RdcuTbtWork runs (a start, a pass, a recovery, a suspend, a
   resume and the stop), each recursion once more, and the rest of it, some
   4,600 bytes, for what the host's services put on it, the controllers'
   deferred runs nested in an inline wait and their callbacks among them; a
   host whose services need more adds it. Open Watcom's frames were measured
   on one run and not summed (docs/testing/rdcutbt.md). The runs: measured on
   the fake fabric and rounded up, not bounds of a real host interface; a
   busy-poll is not broken by parking, so a host whose budget is shorter is
   overrun by it. */
typedef struct RdcuTbtNeeds {
    RDCU_U32    WorkStackBytes;         /* the work stack a host with no thread gives */
    RDCU_U32    LongestRunUs;           /* the longest stall run between two sleeps */
    RDCU_U32    StoppingRunUs;          /* the stalls of the stop's pass with
                                           RDCU_CANCEL_STOPPING set, its sleeps
                                           made up by stalls */
} RDCU_TBT_NEEDS;

/* The asks. */
#define RDCU_TBT_ASK_START      1UL
#define RDCU_TBT_ASK_SUSPEND    2UL
#define RDCU_TBT_ASK_RESUME     3UL
#define RDCU_TBT_ASK_STOP       4UL

/* One queued action: a change the host's PCI side follows (re-enumerating
   the tunnel's port; on a host with no hot plug of its own, its own). */
#define RDCU_TBT_ACT_UP         1UL     /* a PCIe tunnel came up */
#define RDCU_TBT_ACT_DOWN       2UL     /* a PCIe tunnel went down */
#define RDCU_TBT_ACT_RESYNC     3UL     /* every tunnel port as changed */
#define RDCU_TBT_ACT_DEEP       4UL     /* a router below depth 1 left */

/* RESYNC or DOWN: the host interface stopped answering. Presence is
   unknown: nothing is proven about what is behind the port. */
#define RDCU_TBT_ACTF_UNAVAILABLE   0x00000001UL
/* RESYNC: the host interface recovered in place. The ports whose tunnel the
   recovery took down are rebuilt only after the host has drained this
   action (RdcuTbtNextAction answering RDCU_FALSE). */
#define RDCU_TBT_ACTF_RECOVERED     0x00000002UL

typedef struct RdcuTbtAction {
    RDCU_U32    Kind;                   /* RDCU_TBT_ACT_* */
    RDCU_U32    Flags;                  /* RDCU_TBT_ACTF_* */
    RDCU_U32    Port;                   /* host USB4 port, 1-based; firmware: the link */
    RDCU_U32    Kid;                    /* a chained tunnel's router, 1-based; 0: the port's own */
    RDCU_U32    Generation;             /* the connection's (the kid's for a kid); firmware: the entry's stamp */
    RDCU_U32    PcieDown;               /* software: the host router's PCIe Down adapter; 0 none */
    RDCU_BOOL   MapValid;               /* software: the host router named the port's bridge */
    RDCU_U32    MapRid;                 /* that bridge's bus, device and function (requester id) */
    RDCU_U32    Depth;                  /* firmware: the device's depth on the link; else 0 */
} RDCU_TBT_ACTION;

/* ---- The entries: defined by src/usb4/rdcutbt.c, called by the host -- */

/* Creates the state for one host interface: allocated, initialized whole,
   host bound to it. Touches no hardware, never waits and never parks. *needs
   receives what a host with no thread must give before its first ask. On
   failure *tbt is RDCU_NULL and nothing is left acquired.
   Context: work; no contract lock held. */
RDCU_STATUS RdcuTbtCreate(RDCU_HOST *host, RDCU_TBT **tbt,
                          RDCU_TBT_NEEDS *needs);

/* Asks for one step, carried out by RdcuTbtWork as a pass of its own: this
   call records it and calls RdcuSvcWakeWork, and touches no hardware.
   start is the start's, RDCU_NULL for the others. A stop may be asked at
   any time, more than once, and always wins: an ask not yet begun is
   replaced (its end RDCU_E_CANCELLED), one begun runs to its end and the
   stop follows. The others are asked one at a time, the next only after
   the last one's end was read; a host that does not is counted and logged,
   and what it overwrote has no end. A state takes one start in its life.
   Returns RDCU_OK; RDCU_E_CANCELLED for a start, suspend or resume once a
   stop was asked or has run (nothing recorded); RDCU_E_PARAM for an ask the
   state does not allow or a start that does not hold (nothing recorded).
   Context: work, deferred; beside a running or parked RdcuTbtWork too. Never
   waits. */
RDCU_STATUS RdcuTbtAsk(RDCU_TBT *tbt, RDCU_U32 kind,
                       const RDCU_TBT_START *start);

/* The work entry: carries out the ask outstanding at a pass boundary, else,
   while started and not suspended, polls when due. Everything that waits is
   inside it. Returns RdcuCtlWork's results: RDCU_WORK_PASS_DONE when an
   ask's pass has ended, its end then readable; RDCU_WORK_IDLE with
   *not_before the next due time (call again then, or sooner on
   RdcuSvcWakeWork); and, from the host's own switch, RDCU_WORK_PARKED while
   a pass waits, the next call resuming it. Nothing is begun inside a parked
   pass. The host holds its power gate from the call that begins an ask's
   pass to the one that returns RDCU_WORK_PASS_DONE.
   Context: work; no contract lock held. May wait. */
RDCU_U32 RdcuTbtWork(RDCU_TBT *tbt, RDCU_U32 *not_before);

/* Whether the ask of kind has ended, and how; each end is read once, the
   stop's once however often the stop was asked.
   *status is the step's:
     start    RDCU_OK with *started, a KIND_NONE included; RDCU_E_NOMEM,
              RDCU_E_IO, RDCU_E_FAILED or RDCU_E_GONE when it failed: the
              state polls nothing and is stopped and destroyed;
     suspend  RDCU_OK, RDCU_E_GONE;
     resume   RDCU_OK; RDCU_E_BUSY when the connection manager runs but a
              tunnel up at the suspend could not be verified or rebuilt (its
              port is held); RDCU_E_FAILED or RDCU_E_GONE when it does not run;
     stop     RDCU_OK; RDCU_E_KEPT when the rings were not proven stopped and
              the block was kept (RdcuSvcDmaKeep).
   RDCU_E_CANCELLED for an ask a stop replaced, nothing done. started may be
   RDCU_NULL. Context: work. Never waits. */
RDCU_BOOL RdcuTbtEnded(RDCU_TBT *tbt, RDCU_U32 kind, RDCU_STATUS *status,
                       RDCU_TBT_STARTED *started);

/* The next queued action, oldest first. Called until it answers RDCU_FALSE
   after every RdcuTbtWork that returned RDCU_WORK_PASS_DONE or
   RDCU_WORK_IDLE, before the next; never while RdcuTbtWork is parked.
   Context: work. Never waits. */
RDCU_BOOL RdcuTbtNextAction(RDCU_TBT *tbt, RDCU_TBT_ACTION *action);

/* What this instance hands the next on the same function, into the host's
   block: after the stop's end was read and before the destruction, once the
   publishers of asks are quiesced. All zero for none: one that did not run
   healthy, was suspended, lost its host interface or is gone, or a firmware
   one that bound. An instance whose start never began, or ended before it
   reached the host router, whatever it ended for (nothing selected, no
   memory, a refused ring, a router that did not answer), hands on what it
   was given, no younger.
   RDCU_E_BUSY before the stop has run (the block zeroed).
   Context: work. Never waits. */
RDCU_STATUS RdcuTbtCarry(RDCU_TBT *tbt, RDCU_TBT_CARRY *carry);

/* Frees the state. Allowed before any ask was made; else only after, in
   this order, (1) every publisher of asks is quiesced by the host, so that
   no RdcuTbtAsk call is in progress and none can start, (2) RdcuTbtWork has
   been called until it returned RDCU_WORK_IDLE with the stop ended, (3)
   every end has been read by RdcuTbtEnded (and RdcuTbtCarry, where the
   host keeps it). RDCU_E_BUSY, nothing freed, when
   the state shows one of them missing (a publisher still running it cannot
   see). A kept ring block stays kept. The host frees its work stack after
   it. Context: work. Never waits. */
RDCU_STATUS RdcuTbtDestroy(RDCU_TBT *tbt);

/* ---- The view (record 0064, section 3; from minor 17) -------------- */

/* What the connection manager holds of its fabric, for a host's tool: a
   head, then nodes of one size, the host interface first. Each node has
   the fields its kind lists below; a field it holds a value in has its
   bit set in Known, and every other field is RDCU_TBT_VIEW_NONE (its name
   all zero bytes). A value of 0 is a value. Nothing in it is read for the
   view: it is what the connection manager last read on its own path. */
#define RDCU_TBT_VIEW_VERSION       1UL
#define RDCU_TBT_VIEW_NONE          0xFFFFFFFFUL
#define RDCU_TBT_VIEW_NAME_BYTES    32UL

/* The kinds, and the fields each has:
   HOST     the host interface: Type (RDCU_TBT_KIND_* of what runs), Ids;
            under the firmware's connection manager Security (its
            security level) and Firmware (its firmware's version).
   ROUTER   a router: Depth, Port (the host USB4 port it is behind), Ids, RouteLo and RouteHi,
            State (the software connection manager's port state of it in
            7:0 and why in 15:8, for the log), Approval, Gen, Lanes,
            Tunnels, Adapters (the highest adapter number), ShortId,
            Vendor, Model. The host router at depth 0 first.
   ADAPTER  an adapter read present, after its router: Depth and the route
            of its router, Port (its number), Type (RDCU_TBT_ADP_*: the
            USB4 specification's ADP_CS_2 Adapter Type), State (a lane
            adapter's LANE_ADP_CS_1 as last read).
   TUNNEL   a tunnel, after the routers it joins: Depth and the route of
            its far router, Port (the host USB4 port), Type
            (RDCU_TBT_VT_*), State (RDCU_TBT_TUN_UP, or _PRESERVED: found
            built at the start), Src (the near router's adapter), Dst (the
            far router's), NearRouteLo and NearRouteHi, BwUp and BwDown
            (Mb/s).
   DEVICE   a device the firmware's connection manager reports: Depth,
            Port (its link), Ids, the route, Approval, Gen, Lanes, Tunnels,
            ShortId, Vendor, Model. */
#define RDCU_TBT_VN_HOST            1UL
#define RDCU_TBT_VN_ROUTER          2UL
#define RDCU_TBT_VN_ADAPTER         3UL
#define RDCU_TBT_VN_TUNNEL          4UL
#define RDCU_TBT_VN_DEVICE          5UL

/* Known: the fields that hold a value. Tunnels has three, one for each
   of its states; the word is RDCU_TBT_VIEW_NONE when none is known, and a
   state not known holds RDCU_TBT_TUN_UNKNOWN in its four bits. Src and Dst
   have one each. */
#define RDCU_TBT_VK_DEPTH           0x00000001UL
#define RDCU_TBT_VK_PORT            0x00000002UL
#define RDCU_TBT_VK_IDS             0x00000004UL
#define RDCU_TBT_VK_ROUTE           0x00000008UL
#define RDCU_TBT_VK_TYPE            0x00000010UL
#define RDCU_TBT_VK_STATE           0x00000020UL
#define RDCU_TBT_VK_APPROVAL        0x00000040UL
#define RDCU_TBT_VK_GEN             0x00000080UL
#define RDCU_TBT_VK_LANES           0x00000100UL
#define RDCU_TBT_VK_TUN_PCIE        0x00000200UL
#define RDCU_TBT_VK_TUN_USB3        0x00000400UL
#define RDCU_TBT_VK_TUN_DP          0x00000800UL
#define RDCU_TBT_VK_SRC             0x00001000UL
#define RDCU_TBT_VK_DST             0x00002000UL
#define RDCU_TBT_VK_NEAR_ROUTE      0x00004000UL
#define RDCU_TBT_VK_BW              0x00008000UL
#define RDCU_TBT_VK_ADAPTERS        0x00010000UL
#define RDCU_TBT_VK_SHORT_ID        0x00020000UL
#define RDCU_TBT_VK_SECURITY        0x00040000UL
#define RDCU_TBT_VK_FIRMWARE        0x00080000UL
#define RDCU_TBT_VK_VENDOR          0x00100000UL
#define RDCU_TBT_VK_MODEL           0x00200000UL

/* Flags. */
#define RDCU_TBT_VF_USB4            0x00000001UL    /* a USB4 router (by its generation); the host: the software connection manager */
#define RDCU_TBT_VF_TBT3            0x00000002UL    /* a Thunderbolt router (by its generation) */
#define RDCU_TBT_VF_ACTIVE          0x00000004UL    /* a router approved, an adapter present, a tunnel up */
#define RDCU_TBT_VF_FOUND           0x00000008UL    /* a tunnel found built at the start; a device approved before the system started */
#define RDCU_TBT_VF_APPROVED        0x00000010UL    /* a device approved */

/* A tunnel's type. */
#define RDCU_TBT_VT_PCIE            1UL
#define RDCU_TBT_VT_USB3            2UL
#define RDCU_TBT_VT_DP              3UL

/* An adapter's type (ADP_CS_2's Adapter Type). */
#define RDCU_TBT_ADP_UNUSED         0x000000UL
#define RDCU_TBT_ADP_LANE           0x000001UL
#define RDCU_TBT_ADP_HI             0x000002UL
#define RDCU_TBT_ADP_DP_IN          0x0E0101UL
#define RDCU_TBT_ADP_DP_OUT         0x0E0102UL
#define RDCU_TBT_ADP_PCIE_DOWN      0x100101UL
#define RDCU_TBT_ADP_PCIE_UP        0x100102UL
#define RDCU_TBT_ADP_USB3_DOWN      0x200101UL
#define RDCU_TBT_ADP_USB3_UP        0x200102UL

/* The words a router and a device share with the connection manager's
   status record (src/usb4/cm_status.h, whose values these are). Approval: */
#define RDCU_TBT_APPR_APPROVED      1UL     /* the tunnel exists */
#define RDCU_TBT_APPR_BOOT          2UL     /* approved before the system started */
#define RDCU_TBT_APPR_REJECTED      3UL     /* the firmware rejected it */
#define RDCU_TBT_APPR_FAILED        4UL     /* the approval was refused */
#define RDCU_TBT_APPR_UNANSWERED    5UL     /* the approval was never answered */
#define RDCU_TBT_APPR_PENDING       6UL     /* not approved (policy), or not yet */
#define RDCU_TBT_APPR_HELD          7UL     /* the software connection manager: held, failed or unsupported */
/* Gen: the kind in 7:0, a USB4 router's USB4 Version byte or a
   Thunderbolt router's generation (1 to 3) in 15:8 where it was read (0
   there: not given). */
#define RDCU_TBT_GEN_TBT3           1UL
#define RDCU_TBT_GEN_USB4           2UL
/* Lanes. */
#define RDCU_TBT_LANES_SINGLE       1UL
#define RDCU_TBT_LANES_BONDED       2UL
/* Tunnels: PCI Express in 3:0, USB3 in 7:4, DisplayPort in 11:8; a
   tunnel node's State. */
#define RDCU_TBT_TUN_NONE           0UL
#define RDCU_TBT_TUN_UP             1UL
#define RDCU_TBT_TUN_PRESERVED      2UL     /* found built at the start, kept */
#define RDCU_TBT_TUN_FAILED         3UL
#define RDCU_TBT_TUN_EJECTED        4UL     /* torn down after an eject */
#define RDCU_TBT_TUN_UNKNOWN        5UL
#define RDCU_TBT_TUN_PCIE_SHIFT     0UL
#define RDCU_TBT_TUN_USB3_SHIFT     4UL
#define RDCU_TBT_TUN_DP_SHIFT       8UL

typedef struct RdcuTbtViewHead {
    RDCU_U32    Version;                /* RDCU_TBT_VIEW_VERSION */
    RDCU_U32    HeadBytes;              /* sizeof(RDCU_TBT_VIEW_HEAD) */
    RDCU_U32    NodeBytes;              /* sizeof(RDCU_TBT_VIEW_NODE) */
    RDCU_U32    Nodes;                  /* nodes written after the head */
    RDCU_U32    Needed;                 /* nodes a whole view has */
    RDCU_U32    Kind;                   /* RDCU_TBT_KIND_* of what runs; RDCU_TBT_VIEW_NONE before the start's end */
} RDCU_TBT_VIEW_HEAD;

typedef struct RdcuTbtViewNode {
    RDCU_U32    Kind;                   /* RDCU_TBT_VN_* */
    RDCU_U32    Known;                  /* RDCU_TBT_VK_* */
    RDCU_U32    Flags;                  /* RDCU_TBT_VF_* */
    RDCU_U32    Depth;
    RDCU_U32    Port;
    RDCU_U32    Ids;                    /* vendor 15:0, device 31:16 */
    RDCU_U32    RouteLo;
    RDCU_U32    RouteHi;
    RDCU_U32    Type;
    RDCU_U32    State;
    RDCU_U32    Approval;               /* RDCU_TBT_APPR_* */
    RDCU_U32    Gen;                    /* RDCU_TBT_GEN_* */
    RDCU_U32    Lanes;                  /* RDCU_TBT_LANES_* */
    RDCU_U32    Tunnels;                /* RDCU_TBT_TUN_* by RDCU_TBT_TUN_*_SHIFT */
    RDCU_U32    Src;
    RDCU_U32    Dst;
    RDCU_U32    NearRouteLo;
    RDCU_U32    NearRouteHi;
    RDCU_U32    BwUp;
    RDCU_U32    BwDown;
    RDCU_U32    Adapters;
    RDCU_U32    ShortId;                /* a UUID's last 16 bits, never more */
    RDCU_U32    Security;
    RDCU_U32    Firmware;
    char        Vendor[RDCU_TBT_VIEW_NAME_BYTES];   /* printable ASCII, NUL-ended */
    char        Model[RDCU_TBT_VIEW_NAME_BYTES];
} RDCU_TBT_VIEW_NODE;

/* The view into the caller's buffer: the head, then as many nodes as fit
   in max, in order (host, then each router with its adapters and the
   tunnels to it; under the firmware's connection manager the host and its
   devices alone). *bytes the head's and the nodes' bytes written; Nodes
   below Needed when the buffer is short (a host asks again with
   HeadBytes + Needed * NodeBytes). Before the start's end, and once a
   start ended with no connection manager, failed or was stopped, the host
   alone. Bandwidth is not known at version 1. RDCU_E_PARAM, nothing
   written and *bytes 0, for buffer or bytes RDCU_NULL or max below
   sizeof(RDCU_TBT_VIEW_HEAD). RDCU_E_BUSY, nothing written and *bytes 0,
   while RdcuTbtWork runs or is parked, or from inside a service the
   adapter called. The buffer has no alignment rule.
   Context: work, between RdcuTbtWork's calls. Never waits; calls no
   service. */
RDCU_STATUS RdcuTbtView(RDCU_TBT *tbt, void *buffer, RDCU_SIZE max,
                        RDCU_SIZE *bytes);

/* ---- PCI Express hot plug done by the driver (record 0059, section 6;
   from minor 12) ------------------------------------------------------ */

/* The hot plug's state, a handle of its own: it serves ports with no host
   interface too (an ExpressCard slot, a PCI Express slot), so it is not
   the connection manager's (record 0059, section 6.1). */
typedef struct RdcuPciHp    RDCU_PCIHP;

/* Its settings, pushed by index with the rules of RDCU_START.Settings, a
   table of its own as the connection manager's is (record 0059, section
   6.3; question 1207). The name a host stores it under and its default
   are the maintainers'. */
#define RDCU_PCIHP_SET_TABLE_VERSION    1UL
#define RDCU_PCIHP_SET_ENABLE           0UL     /* RdcUsbPciHotPlug: 1 every granted port watched, 0 none */
#define RDCU_PCIHP_SET_ENABLE_DEFAULT   1UL
#define RDCU_PCIHP_SET_COUNT            1UL

/* A port's location, as RdcuSvcPciReadAt takes it. */
#define RDCU_PCIHP_LOC(bus, dev, fn)    ((((RDCU_U32)(bus) & 0xFFUL) << 8) | \
                                         (((RDCU_U32)(dev) & 0x1FUL) << 3) | \
                                         ((RDCU_U32)(fn) & 0x7UL))

#define RDCU_PCIHP_PORTS_MAX    16UL    /* a further port is logged, not watched */

/* What the host gives RdcuPciHpCreate. Read during the call only. */
typedef struct RdcuPciHpGrant {
    RDCU_U32            Version;        /* RDCU_CONTRACT_VERSION the host implements */
    RDCU_U32            Size;           /* sizeof(RDCU_PCIHP_GRANT) */
    const RDCU_U32     *Ports;          /* Count locations, the ports granted */
    RDCU_U32            Count;
    const RDCU_SETTING *Settings;       /* SettingCount entries, by index */
    RDCU_U32            SettingCount;   /* at least RDCU_PCIHP_SET_COUNT */
    RDCU_U32            SettingsVersion;    /* RDCU_PCIHP_SET_TABLE_VERSION the host filled */
} RDCU_PCIHP_GRANT;

/* The work stack a host with no thread gives RdcuPciHpCreate and
   RdcuPciHpWork where its configuration services park: provisional. A host
   GCC's frames on x86 summed down the deepest path, every call through a
   pointer taken to reach each accessor and the log, each recursion to its
   bound: 2,816 bytes (docs/testing/pcihp.md); the rest, some 5,300 bytes,
   for what the host's services put on it. MSVC 6.0's and Open Watcom 2's
   frames were not summed. RdcuPciHpCreate states it again. The state it
   allocates is some 29 KB (29,664 bytes on x86). */
#define RDCU_PCIHP_WORK_STACK_BYTES     8192UL

typedef struct RdcuPciHpNeeds {
    RDCU_U32    WorkStackBytes;
} RDCU_PCIHP_NEEDS;

/* The events, oldest first. */
#define RDCU_PCIHP_EV_PLACED    1UL     /* a function given its memory BARs */
#define RDCU_PCIHP_EV_STOP      2UL     /* the host to stop a function it took */
#define RDCU_PCIHP_EV_GONE      3UL     /* a function told is gone */
#define RDCU_PCIHP_EV_REFUSED   4UL     /* a port refused, for the log */
#define RDCU_PCIHP_EV_KEPT      5UL     /* a stop asked withdrawn, the slot kept
                                           on (from minor 50) */

/* The reasons of RdcuPciHpStopRefused (from minor 50). */
#define RDCU_PCIHP_STOP_UNWRITTEN   1UL /* data not written to a device */
#define RDCU_PCIHP_STOP_IN_USE      2UL /* a device cannot be removed now */
#define RDCU_PCIHP_STOP_OTHER       3UL

typedef struct RdcuPciHpEvent {
    RDCU_U32    Kind;                   /* RDCU_PCIHP_EV_* */
    RDCU_U32    Port;                   /* the watched port's location */
    RDCU_U32    Location;               /* the function's; 0xFFFFFFFF for REFUSED */
    RDCU_U32    Id;                     /* its configuration dword 00h */
    RDCU_U32    Class;                  /* its class code, dword 08h 31:8 */
    RDCU_U32    Generation;             /* never 0; the host's answers name it */
    RDCU_BOOL   Start;                  /* PLACED: an OHCI, EHCI or xHCI, the host's to start, polled;
                                           RDCU_FALSE for the rest, a UHCI among them */
    RDCU_U32    Why;                    /* REFUSED: why, for the log; KEPT: the
                                           RDCU_PCIHP_STOP_* */
    RDCU_U32    Outcome;                /* REFUSED: the numbering's outcome, for the log */
    RDCU_U32    WinOutcome;             /* REFUSED: the windows', for the log */
} RDCU_PCIHP_EVENT;

/* The ownership. The grant is exclusive: from the creation to the
   destruction the host lets nothing else configure a granted port or
   anything below it; where it cannot hold back a configuration manager of
   the system, it does not grant the port. The functions the host starts
   from a PLACED event are its from that event on; the handle writes no
   register of them, and reads only their identity, until they are gone.
   Every configuration access of the handle is made inside RdcuPciHpWork,
   so the host's one work context serializes them; the handle's own grant
   is read at the creation. A function placed is left with Memory Space,
   I/O Space and Bus Master off and Interrupt Disable set: the host's start
   turns on what its controller needs, polled (record 0059, sections 5.3 to
   5.5). */

/* Creates the state over the host's grant: each port read and checked
   (a Root or Downstream Port with Slot Implemented and Hot-Plug Capable),
   nothing written; with RDCU_PCIHP_SET_ENABLE 0, nothing read and nothing
   watched. Needs RdcuSvcPciReadAt and RdcuSvcPciWriteAt with the reach
   they state for a grant: RDCU_E_NOT_SUPPLIED where either has no route,
   nothing left acquired. RDCU_E_PARAM where a port is not one, or the grant
   does not hold, with *refused the index of the port (else 0); RDCU_E_IO
   where a port's read failed, *refused its index. On failure *hp is
   RDCU_NULL. *needs is stated on every return but RDCU_E_PARAM for a NULL
   argument. Context: work; no contract lock held. May wait: the reads of
   the grant alone; a host whose configuration services park calls it on a
   work stack of RDCU_PCIHP_WORK_STACK_BYTES. */
RDCU_STATUS RdcuPciHpCreate(RDCU_HOST *host, const RDCU_PCIHP_GRANT *grant,
                            RDCU_PCIHP **hp, RDCU_PCIHP_NEEDS *needs,
                            RDCU_U32 *refused);

/* The work entry: what is due, every delay of the watch, the slot's power
   and the button a deadline; it makes no wait of its own. A configuration
   service it calls may wait, and on a host with no thread parks the pass
   as RdcuTbtWork's does: RDCU_WORK_PARKED from the host's own switch, the
   next call resuming it, nothing begun inside a parked pass. Returns
   RDCU_WORK_IDLE with *not_before the earliest deadline (call again then,
   or sooner on RdcuSvcWakeWork); the events it made are read after it.
   Context: work; no contract lock held. May wait. */
RDCU_U32 RdcuPciHpWork(RDCU_PCIHP *hp, RDCU_U32 *not_before);

/* A look at the granted port at location asked at once (the connection
   manager's tunnel built); touches no hardware, wakes the work entry.
   RDCU_E_PARAM for a location not granted.
   Context: work, deferred; beside a running or parked RdcuPciHpWork too.
   Never waits. */
RDCU_STATUS RdcuPciHpKick(RDCU_PCIHP *hp, RDCU_U32 location);

/* The next event, oldest first: RDCU_TRUE with *event, RDCU_FALSE when
   none. Called until RDCU_FALSE after every RdcuPciHpWork that returned,
   never while it is parked. Context: work. Never waits. */
RDCU_BOOL RdcuPciHpEvent(RDCU_PCIHP *hp, RDCU_PCIHP_EVENT *event);

/* The host claims a function told with Start RDCU_FALSE that it drives all
   the same (an NVMe controller): the attention button then asks its stop by
   a STOP event and the slot keeps its power until RdcuPciHpStopped answers
   it, or RdcuPciHpStopRefused does and the request is withdrawn once every
   stop on the port is answered. The claim holds across a withdrawn request. Without a claim such a function is asked nothing and the slot is
   powered off with it. Claimed in the work pass that read its PLACED event,
   so that the claim is there before a button's window ends. RDCU_OK;
   RDCU_E_PARAM where location and generation name no unstarted function
   told. Context: work. Never waits. */
RDCU_STATUS RdcuPciHpClaim(RDCU_PCIHP *hp, RDCU_U32 location,
                           RDCU_U32 generation);

/* The host's answer to a STOP event: the function at location, told with
   generation, is stopped. RDCU_OK; RDCU_E_PARAM for an answer naming no
   stop asked (another generation among them, or one answered already),
   ignored and counted. The slot is powered off only once every stop asked
   of it is answered and none was refused; a host that never answers leaves
   it powered, its indicator blinking and the button without effect.
   Context: work. Never waits. */
RDCU_STATUS RdcuPciHpStopped(RDCU_PCIHP *hp, RDCU_U32 location,
                             RDCU_U32 generation);

/* The host's other answer to a STOP event, from minor 50 (record 0124): the
   function cannot be stopped, for `reason`, a RDCU_PCIHP_STOP_*. Each stop
   asked takes one answer, this or RdcuPciHpStopped. Once every stop asked on
   the port is answered and one was refused, the request is withdrawn: the
   slot keeps its power, the power indicator, where the slot has one, goes
   from blinking back to on, and each function asked, one answered as stopped
   among them, is told by a KEPT event with the smallest reason given on the
   port and a new generation, which names it from then on (the old one names
   nothing: a late or repeated answer to the withdrawn request is refused).
   Such a function stays the host's as after PLACED, and no PLACED follows:
   one the host had stopped it starts again itself, or what is on it stays
   unused until the card is taken out. A press of the attention button after
   that is a new request; a press while answers are owed is dropped. While a
   Slot Control command for the indicator does not hold, KEPT waits for it.
   A function answering Configuration Request Retry Status is not taken as
   gone. From the button's press to the decision one found gone or another
   (told GONE, not KEPT; both entries answer RDCU_E_PARAM for it), answering
   Retry Status or not read, refuses the request, RDCU_PCIHP_STOP_OTHER where
   no other reason was given, and the button takes no power off that card
   again until it is out or the handle is made anew. A card seen taken out
   and put back (Presence Detect Changed) during that time is a card gone:
   GONE for every function, no KEPT, and a new arrival. A function may be
   changed after its last read and before KEPT is taken: a host reads its
   identity again before it starts one. A press while the port is stopping is
   dropped, one latched only as the request is being ended is the next one.
   Below a port that stays present a function is told by its location and its
   vendor and device ID alone: another of the same two at the same place, put
   in between two looks, is not seen as another. A host whose grant states a
   minor below 50 is served as before, and this entry answers it
   RDCU_E_PARAM. RDCU_OK; RDCU_E_PARAM, ignored, for a reason not listed or
   an answer naming no stop asked (the latter counted). Context: work. Never
   waits. */
RDCU_STATUS RdcuPciHpStopRefused(RDCU_PCIHP *hp, RDCU_U32 location,
                                 RDCU_U32 generation, RDCU_U32 reason);

/* Frees the state, after the host has stopped and removed every function
   it started from this handle's events, made a last RdcuPciHpWork that
   returned and read every event; nothing is written to the ports, the
   slots left powered as they are. Context: work. Never waits. */
RDCU_STATUS RdcuPciHpDestroy(RDCU_PCIHP *hp);

#endif /* RDCUTBT_H */
