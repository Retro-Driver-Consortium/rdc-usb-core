/*
 * tbt_pcihp.h - PCI Express hot plug done by the driver (design record
 * 0059): the ports the host grants watched, a card or dock that arrives
 * behind one given bus numbers and windows by tbt_brnum.c and its
 * functions' memory BARs here, the USB host controllers among them told to
 * the host to start, the slot's power and attention button, and removal.
 *
 * For the systems whose PCI driver does none of it: DOS and Windows 3.x on
 * it, Windows 95, NT 3.1 to 4.0 (record 0059, section 1). Written new here;
 * WINUSB 1.2's pcihp.c and WINUSB 1.4's hot plug section of usbcore.c are
 * the reference for the behaviour (record 0059, sections 2 and 3), no code
 * of theirs is taken.
 *
 * Pure: the configuration space through the caller's accessors (the
 * XHCI_TBT_READ and XHCI_TBT_WRITE of tbt_topo.h, the write of 1, 2 or 4
 * bytes naturally aligned), the time given by the caller with each call.
 * No wait of its own: every delay is a deadline (TbtPciHpWork's *nextMs);
 * an accessor may wait, and on a host with no thread the caller's work
 * stack parks around it (record 0007). Not reentrant: the caller runs one
 * entry at a time for one state. Host suite: tests\host\test_pcihp.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef TBT_PCIHP_H
#define TBT_PCIHP_H

#include "tbt_brnum.h"

/* Bounds. Ports: WINUSB 1.4's HP_MAX. Functions told at once, over every
   port. Functions met in one walk of a chain, bridges included (at most
   XHCI_TBT_BRNUM_MAX_BRIDGES of them). Guards: one per Root or Downstream
   Port met below a watched port in one arrival. */
#define TBT_PCIHP_MAX_PORTS     16UL
#define TBT_PCIHP_MAX_TOLD      32UL
#define TBT_PCIHP_MAX_NODES     48UL
#define TBT_PCIHP_MAX_GUARDS    XHCI_TBT_BRNUM_MAX_BRIDGES
#define TBT_PCIHP_MAX_EVENTS    72UL    /* past what one look makes      */
#define TBT_PCIHP_MAX_JOURNAL   48UL    /* functions one pass writes */

/* Times, in milliseconds (record 0059, sections 5.2 and 5.6). */
#define TBT_PCIHP_PERIOD_MS     1000UL  /* the watch                     */
#define TBT_PCIHP_TRY_MS        500UL   /* between two tries             */
#define TBT_PCIHP_TRIES         6UL
#define TBT_PCIHP_LINK_MS       100UL   /* after Link Active reads set   */
#define TBT_PCIHP_NOLINK_MS     1100UL  /* where Link Active is not reported */
#define TBT_PCIHP_CMD_MS        1000UL  /* a Slot Control command        */
#define TBT_PCIHP_WINDOW_MS     5000UL  /* the attention button's window */
#define TBT_PCIHP_POWEROFF_MS   1000UL  /* power off to indicator off    */

/* TbtPciHpInit's results. */
#define TBT_PCIHP_OK            0UL
#define TBT_PCIHP_BAD_PORT      1UL     /* *which: not a hot plug port   */
#define TBT_PCIHP_ACCESS        2UL     /* *which: a read failed         */
#define TBT_PCIHP_NO_WRITER     3UL     /* io->Write NULL                */

/* A port's state (record 0059, section 5.6). */
#define TBT_PCIHP_S_EMPTY       0UL
#define TBT_PCIHP_S_POWERING    1UL     /* the power-on command running  */
#define TBT_PCIHP_S_SETTLING    2UL     /* the guard, then the tries     */
#define TBT_PCIHP_S_PLACED      3UL
#define TBT_PCIHP_S_REFUSED     4UL
#define TBT_PCIHP_S_STOP_WINDOW 5UL
#define TBT_PCIHP_S_STOPPING    6UL
#define TBT_PCIHP_S_POWERING_OFF 7UL
#define TBT_PCIHP_S_EJECTED     8UL

/* Events, oldest first (TbtPciHpEvent). */
#define TBT_PCIHP_EV_PLACED     1UL     /* a function placed             */
#define TBT_PCIHP_EV_STOP       2UL     /* the host to stop a function   */
#define TBT_PCIHP_EV_GONE       3UL     /* a function told is gone       */
#define TBT_PCIHP_EV_REFUSED    4UL     /* a port refused                */
#define TBT_PCIHP_EV_KEPT       5UL     /* a stop asked is withdrawn: the
                                           slot stays powered (record 0124) */

/* Why the host refuses a stop (TbtPciHpStopRefused); the smallest of those
   given on a port is the one told and logged. */
#define TBT_PCIHP_STOP_UNWRITTEN    1UL /* data not written to a device  */
#define TBT_PCIHP_STOP_IN_USE       2UL /* a device cannot be removed    */
#define TBT_PCIHP_STOP_OTHER        3UL

/* TBT_PCIHP_EVENT.Why for EV_REFUSED: brnum, the outcomes of tbt_brnum.c
   in Outcome and WinOutcome; the rest this file's. */
#define TBT_PCIHP_WHY_BRNUM     1UL
#define TBT_PCIHP_WHY_TRIES     2UL     /* nothing ready after the tries */
#define TBT_PCIHP_WHY_FOREIGN   3UL     /* a function below decodes      */
#define TBT_PCIHP_WHY_LINK      4UL     /* a link dropped while settling */
#define TBT_PCIHP_WHY_CHAIN     5UL     /* a chain kept from before does
                                           not hold together            */
#define TBT_PCIHP_WHY_PLACE     6UL     /* a BAR did not fit, or a write
                                           did not hold                 */
#define TBT_PCIHP_WHY_ACCESS    7UL     /* a read or write failed        */
#define TBT_PCIHP_WHY_ROOM      8UL     /* more than the journal holds   */

typedef struct _TBT_PCIHP_EVENT {
    ULONG Kind;             /* TBT_PCIHP_EV_*                              */
    ULONG Port;             /* the watched port's location (XHCI_TBT_BDF)  */
    ULONG Bdf;              /* the function's, XHCI_TBT_NO_BDF for REFUSED */
    ULONG Id;               /* its identity dword (00h)                    */
    ULONG Class;            /* its class code (08h 31:8)                   */
    ULONG Generation;       /* never 0                                     */
    ULONG Start;            /* PLACED: 1 for an OHCI, EHCI or xHCI, the
                               host's to start; 0 for the rest (a UHCI,
                               no I/O window being opened, among them)     */
    ULONG Why;              /* REFUSED: TBT_PCIHP_WHY_*; KEPT:
                               TBT_PCIHP_STOP_*                            */
    ULONG Outcome;          /* REFUSED: tbt_brnum.c's Outcome ...          */
    ULONG WinOutcome;       /* ... and WinOutcome                          */
} TBT_PCIHP_EVENT, *PTBT_PCIHP_EVENT;

/* The accessors and the log. Read: a dword-aligned offset, 1 when the
   access was made. Write: 1, 2 or 4 bytes at an offset aligned to the
   length, 1 only when the whole length was written; after 0 the register
   is unknown (the write may have taken effect). Log may be NULL. */
typedef VOID (*TBT_PCIHP_LOG)(PVOID context, const char *label, ULONG value);

typedef struct _TBT_PCIHP_IO {
    XHCI_TBT_READ Read;
    XHCI_TBT_WRITE Write;
    TBT_PCIHP_LOG Log;
    PVOID Context;
} TBT_PCIHP_IO;

/* One guard: a Root or Downstream Port met below a watched port, and the
   wait before any access to its secondary bus (record 0059, section 5.1,
   rule 1). Kept for one arrival, across every attempt and rollback. */
typedef struct _TBT_PCIHP_GUARD {
    ULONG Bdf;
    ULONG Id;
    ULONG IsPort;           /* a Root or Downstream Port: 0, nothing kept  */
    ULONG Cap;              /* its PCI Express capability's offset         */
    ULONG Report;           /* Link Active reported                        */
    ULONG Started;          /* the guard begun                             */
    ULONG Deadline;         /* its end                                     */
    ULONG Passed;           /* an attempt went past it                     */
    ULONG ClearAt;          /* the attempt that first read Link Active
                               clear with no guard begun, 0 none           */
    ULONG Seen;             /* the attempt that last looked at it          */
    ULONG Verdict;          /* that attempt's (pass, pending, down, drop)  */
} TBT_PCIHP_GUARD, *PTBT_PCIHP_GUARD;

/* One function met by a walk of a chain. */
typedef struct _TBT_PCIHP_NODE {
    ULONG Bdf;
    ULONG Id;
    ULONG Layout;           /* 0 an endpoint, 1 a bridge                   */
    ULONG Class;
    ULONG Cmd;              /* 04h as read, Command 15:0                   */
    ULONG Parent;           /* the node of its bus's bridge, or NODE_PORT  */
    ULONG Buses;            /* a bridge's 18h                              */
    ULONG Mem;              /* ... 20h                                     */
    ULONG Pf;               /* ... 24h                                     */
    ULONG PfUp;             /* ... 28h and 2Ch where 64-bit                */
    ULONG PfLimit;
    ULONG Bar[6];           /* 10h to 24h as read (a bridge's two)         */
    ULONG Size[6];          /* each memory BAR's size, 0 none or not sized */
    ULONG Place[6];         /* the address given, 0 none                   */
    ULONG Held[6];          /* a kept BAR's size, its address in Place     */
    ULONG Multi;            /* its header's Multi-Function bit             */
    ULONG Fresh;            /* a bridge numbered or reopened by this pass  */
    ULONG Skip;             /* not placed (decodes, or does not fit)       */
} TBT_PCIHP_NODE;

/* A function told to the host. */
typedef struct _TBT_PCIHP_TOLD {
    ULONG Used;
    ULONG Port;             /* the index of its watched port               */
    ULONG Bdf;
    ULONG Id;
    ULONG Class;
    ULONG Multi;            /* its header's Multi-Function bit, as read
                               before it was told: a walk after reads only
                               its identity (record 0059, section 6.1)     */
    ULONG Generation;
    ULONG Start;
    ULONG Claimed;          /* not started, but the host's to stop        */
    ULONG StopAsked;
    ULONG Stopped;
    ULONG Refused;          /* 1: the stop asked was answered as refused   */
    ULONG Base[6];          /* each memory BAR as told, the intervals a look
                               again keeps in use without touching it      */
    ULONG Size[6];
} TBT_PCIHP_TOLD;

/* One watched port. */
typedef struct _TBT_PCIHP_PORT {
    ULONG Bdf;
    ULONG Id;
    ULONG Cap;              /* the PCI Express capability's offset         */
    ULONG Caps;             /* PCI Express Capabilities register (15:0)    */
    ULONG SlotCap;
    ULONG Report;           /* Link Active reported                        */
    ULONG State;            /* TBT_PCIHP_S_*                               */
    ULONG Due;              /* the next look                               */
    ULONG EventMs;          /* the event that added the card               */
    ULONG LinkMs;           /* the look that first read Link Active set    */
    ULONG LinkSeen;         /* ... read, LinkMs valid                      */
    ULONG Tries;            /* counted tries of this arrival               */
    ULONG Attempts;         /* every attempt of this arrival, counted or not */
    ULONG CmdBusy;          /* a Slot Control command not yet completed    */
    ULONG CmdDeadline;
    ULONG Deadline;         /* the state's own (window, power off)         */
    ULONG Present;          /* at the last look                            */
    ULONG Looked;           /* looked at once at least: Due valid          */
    ULONG NextTry;          /* the next attempt, once the guard has ended  */
    ULONG Button;           /* an attention button press not yet acted on  */
    ULONG Refused;          /* the request's smallest TBT_PCIHP_STOP_*, 0
                               none: kept when the refuser leaves          */
    ULONG Left;             /* a function left or could not be read during
                               a request: the button takes no power off
                               this card                                   */
    ULONG Unacked;          /* Slot Status events whose clear failed: read
                               set again, the same latch, not a new event  */
    ULONG Rescan;           /* a look again of a placed port: 1 owed, 2
                               running                                     */
    ULONG Guards;
    TBT_PCIHP_GUARD Guard[TBT_PCIHP_MAX_GUARDS];
} TBT_PCIHP_PORT, *PTBT_PCIHP_PORT;

/* A write a pass made, for its rollback. */
typedef struct _TBT_PCIHP_JOURNAL {
    ULONG Node;             /* the node written                            */
    ULONG Bars;             /* BARs written, bit per BAR                   */
    ULONG Cmd;              /* Command written                             */
    ULONG Failed;           /* a bridge's own transaction failed           */
} TBT_PCIHP_JOURNAL;

typedef struct _TBT_PCIHP {
    TBT_PCIHP_IO Io;
    ULONG Ports;
    TBT_PCIHP_PORT Port[TBT_PCIHP_MAX_PORTS];
    TBT_PCIHP_TOLD Told[TBT_PCIHP_MAX_TOLD];
    TBT_PCIHP_EVENT Event[TBT_PCIHP_MAX_EVENTS];
    ULONG EventHead;
    ULONG EventCount;
    ULONG EventsLost;       /* events past the queue's room                */
    ULONG Generation;       /* the last given                              */
    ULONG StaleAnswers;     /* TbtPciHpStopped naming no stop asked        */
    ULONG KickPending;      /* kicks given while a look waited for room    */
    ULONG Now;              /* the time of the running entry               */
    ULONG Commit;           /* 1: the command running carries out a request
                               and is not made for a card changed          */
    ULONG OldHost;          /* 1: a host of a minor below 50, which knows no
                               KEPT: set by the adapter after the init     */
    /* The attempt running: the accessors' state inside tbt_brnum.c's
       stages and this file's own walk. */
    ULONG AtPort;           /* the port's index, TBT_PCIHP_MAX_PORTS none  */
    ULONG AtSec;            /* its secondary and subordinate bus           */
    ULONG AtSub;
    ULONG AtLast;           /* the attempt is the last of the tries        */
    ULONG AtAgain;          /* the attempt is a look again of a placed port */
    ULONG InBrnum;          /* inside tbt_brnum.c's stages                 */
    ULONG Pending;          /* a guard met not yet ended                   */
    ULONG PendingMs;        /* the earliest such deadline                  */
    ULONG Dropped;          /* a link dropped after its guard began        */
    ULONG Foreign;          /* an endpoint with I/O Space or Bus Master    */
    ULONG ForeignBdf;
    ULONG NewPass;          /* a guard passed for the first time           */
    ULONG Failed;           /* a read failed                               */
    ULONG Seen[TBT_PCIHP_MAX_NODES];      /* functions the accessors met  */
    ULONG SeenLayout[TBT_PCIHP_MAX_NODES];
    ULONG SeenBuses[TBT_PCIHP_MAX_NODES]; /* a bridge's 18h as last known */
    ULONG SeenId[TBT_PCIHP_MAX_NODES];    /* its identity as first read    */
    ULONG SeenCount;
    XHCI_TBT_CFG Cfg;       /* the guarded accessors given tbt_brnum.c     */
    XHCI_TBT_CFG Raw;       /* the caller's, for the capability walks      */
    XHCI_TBT_BRNUM Br;
    TBT_PCIHP_NODE Node[TBT_PCIHP_MAX_NODES];
    ULONG Nodes;
    TBT_PCIHP_JOURNAL Journal[TBT_PCIHP_MAX_JOURNAL];
    ULONG Journaled;
    ULONG Placed[TBT_PCIHP_MAX_NODES];    /* nodes this pass will tell    */
    ULONG PlacedCount;
} TBT_PCIHP, *PTBT_PCIHP;

/*
 * The state initialized over the host's grant: `ports` the locations of
 * the ports this state may watch, each read and checked as record 0059,
 * section 5.2 asks (a Root or Downstream Port with Slot Implemented and
 * Hot-Plug Capable). Nothing is written. Past TBT_PCIHP_MAX_PORTS, each
 * further port is logged and not watched (record 0059, section 5.2).
 * Returns TBT_PCIHP_OK, or a refusal with *which the index of the port
 * refused.
 */
ULONG TbtPciHpInit(PTBT_PCIHP hp, const TBT_PCIHP_IO *io, const ULONG *ports,
                   ULONG count, PULONG which);

/*
 * The work: what is due at `nowMs`, each port whose bit is set in `kicks`
 * (bit i, port i: a look asked at once, the connection manager's tunnel
 * built) looked at too. Makes no wait of its own; *nextMs the earliest
 * deadline (call again then, or sooner).
 */
VOID TbtPciHpWork(PTBT_PCIHP hp, ULONG nowMs, ULONG kicks, PULONG nextMs);

/* The index of the granted port at `bdf`, or TBT_PCIHP_MAX_PORTS. */
ULONG TbtPciHpPortIndex(const TBT_PCIHP *hp, ULONG bdf);

/* The next event, oldest first: 1 when one was given. */
ULONG TbtPciHpEvent(PTBT_PCIHP hp, PTBT_PCIHP_EVENT ev);

/*
 * The host claims a function told with Start 0 that it drives all the same:
 * the button then asks its stop and the slot's power off waits for the
 * answer, as for a function started. 1 when taken; 0 when `bdf` and
 * `generation` name no such function told (one gone among them).
 */
ULONG TbtPciHpClaim(PTBT_PCIHP hp, ULONG bdf, ULONG generation);

/*
 * The host's answer to a stop asked for the function at `bdf` told with
 * `generation`: 1 when taken; 0 when it names no stop asked (an older
 * generation among them), ignored and counted.
 */
ULONG TbtPciHpStopped(PTBT_PCIHP hp, ULONG bdf, ULONG generation);

/*
 * The host's other answer to a stop asked: the function cannot be stopped,
 * `reason` a TBT_PCIHP_STOP_*. Once every stop asked on the port is
 * answered, one such answer keeps the slot powered (record 0124). 1 when
 * taken; 0, counted, when it names no stop asked, and 0 for another reason.
 */
ULONG TbtPciHpStopRefused(PTBT_PCIHP hp, ULONG bdf, ULONG generation,
                          ULONG reason);

#endif /* TBT_PCIHP_H */
