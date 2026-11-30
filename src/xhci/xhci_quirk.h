/*
 * xhci_quirk.h - Linux's xHCI controller quirks, their pure half.
 *
 * Fourteen registry values, one per quirk taken, each a REG_DWORD in the
 * controller's driver key read at every start: 0 off, 1 the controllers
 * Linux names, 2 every controller where the fix is generic xHCI
 * behaviour. A fifteenth, RdcUsbXhciStreamDequeueAvoid, is this driver's
 * own and no Linux quirk: the same three values over a list of its own
 * (the Intel 7 Series xHCI), read and reported as the fourteen are. On the
 * three vendor-register quirks a 2 is read as 1; absent, another type or
 * any other number is the default (1, or 0 for RdcUsbXhciShutdownReset).
 * Each quirk's list is matched against the PCI vendor and device dword
 * alone. No revision is matched: Linux keys a revision only on 1B73:1000,
 * and the quirk taken there (the longer halt bound) costs a healthy
 * controller nothing. The fifteenth id, 1002:7316, joins
 * RdcUsbIntervalCap's list in xhci_tol.c and has no value of its own.
 *
 * Every id and every Linux flag here was read in Linux's
 * drivers/usb/host/xhci-pci.c at torvalds/linux commit c6859eed755d; the
 * code is this driver's own, written fresh, and copies none of Linux's.
 *
 * What each quirk does is done where it acts - the start, the D3 path, the
 * rings, the link machine, the stream layout - and each says so beside its
 * site. This file holds the values, the match, the state a start fills and
 * the packed word the counter block and the log carry.
 *
 * DDK-free: part of the pure core. C89. IRQL: any; nothing here takes a lock
 * or touches a register, except XhciQuirkAsmWait, which runs at its
 * callbacks' IRQL (the driver's read is PASSIVE_LEVEL).
 */

#ifndef XHCI_QUIRK_H
#define XHCI_QUIRK_H

#include "xhci_types.h"

/* The quirks, in one fixed order: the index of every table
 * here and of the counter block's packed words (xhci_counters.h). */
#define XHCI_QK_MSI_AVOID           0UL     /* RdcUsbXhciMsiAvoid             */
#define XHCI_QK_STREAMS_OFF         1UL     /* RdcUsbXhciStreamsOff           */
#define XHCI_QK_RESUME_REINIT       2UL     /* RdcUsbXhciResumeReinit         */
#define XHCI_QK_SHUT_TO_EHCI        3UL     /* RdcUsbXhciIntelShutdownToEhci  */
#define XHCI_QK_SHUT_RESET          4UL     /* RdcUsbXhciShutdownReset        */
#define XHCI_QK_HALT_DELAY          5UL     /* RdcUsbXhciSuspendHaltDelay     */
#define XHCI_QK_HALT_TIMEOUT        6UL     /* RdcUsbXhciSuspendHaltTimeout   */
#define XHCI_QK_ASM_FLOW            7UL     /* RdcUsbXhciAsmediaFlowControl   */
#define XHCI_QK_TI_CAP              8UL     /* RdcUsbXhciTiIntervalCap        */
#define XHCI_QK_STUCK_LINK          9UL     /* RdcUsbXhciStuckLinkReset       */
#define XHCI_QK_RING_PAD            10UL    /* RdcUsbXhciStreamRingPad        */
#define XHCI_QK_LINK_NOOP           11UL    /* RdcUsbXhciControlLinkNoOp      */
#define XHCI_QK_ISOCH_SUCCESS       12UL    /* RdcUsbXhciIsochSpuriousSuccess */
#define XHCI_QK_AMD_BIT             13UL    /* RdcUsbXhciAmdSuspendBitClear   */
#define XHCI_QK_DEQ_AVOID           14UL    /* RdcUsbXhciStreamDequeueAvoid   */
#define XHCI_QK_COUNT               15UL

/* The quirks whose packed words lie together in the counter block (words
 * 199 to 212); XHCI_QK_DEQ_AVOID's is word 325 (QuirkStreamDequeueAvoid). */
#define XHCI_QK_COUNT_BLOCK         14UL

/*
 * The registry value names, in XHCI_QK_* order, as one list: the pure table
 * (XhciQuirkValueName, xhci_quirk.c) and the driver's registry reads
 * (hcd_quirk.c, as wide strings) are both expanded from it, so the two
 * cannot drift. `X` is applied to each name's string literal.
 */
#define XHCI_QK_VALUE_NAMES(X)                                         \
    X("RdcUsbXhciMsiAvoid")                                                  \
    X("RdcUsbXhciStreamsOff")                                                \
    X("RdcUsbXhciResumeReinit")                                              \
    X("RdcUsbXhciIntelShutdownToEhci")                                       \
    X("RdcUsbXhciShutdownReset")                                             \
    X("RdcUsbXhciSuspendHaltDelay")                                          \
    X("RdcUsbXhciSuspendHaltTimeout")                                        \
    X("RdcUsbXhciAsmediaFlowControl")                                        \
    X("RdcUsbXhciTiIntervalCap")                                             \
    X("RdcUsbXhciStuckLinkReset")                                            \
    X("RdcUsbXhciStreamRingPad")                                             \
    X("RdcUsbXhciControlLinkNoOp")                                           \
    X("RdcUsbXhciIsochSpuriousSuccess")                                      \
    X("RdcUsbXhciAmdSuspendBitClear")                                        \
    X("RdcUsbXhciStreamDequeueAvoid")

/* How a value was found, the read status apart from the value. */
#define XHCI_QK_FOUND_NONE          0UL     /* absent, or no driver key     */
#define XHCI_QK_FOUND_DWORD         1UL
#define XHCI_QK_FOUND_OTHER         2UL     /* present, another type        */

/* What the value read became (the dump's "normalization"). */
#define XHCI_QK_NORM_READ           0UL     /* taken as read                */
#define XHCI_QK_NORM_ABSENT         1UL     /* the default                  */
#define XHCI_QK_NORM_TYPE           2UL     /* another type: the default    */
#define XHCI_QK_NORM_NUMBER         3UL     /* another number: the default  */
#define XHCI_QK_NORM_TWO_AS_ONE     4UL     /* a 2 on a vendor quirk: 1     */

/* The modes. */
#define XHCI_QK_MODE_OFF            0UL
#define XHCI_QK_MODE_LISTED         1UL
#define XHCI_QK_MODE_EVERY          2UL

/* A quirk's last action (outcome), and why one was skipped or failed. */
#define XHCI_QK_OUT_NONE            0UL     /* not acted on yet, or no act  */
#define XHCI_QK_OUT_DONE            1UL
#define XHCI_QK_OUT_SKIPPED         2UL
#define XHCI_QK_OUT_FAILED          3UL

#define XHCI_QK_WHY_NONE            0UL
#define XHCI_QK_WHY_NOT_STARTED     1UL     /* no started lifetime or BAR   */
#define XHCI_QK_WHY_NOT_D0          2UL
#define XHCI_QK_WHY_UNREADABLE      3UL     /* window not decoding          */
#define XHCI_QK_WHY_ALL_ONES        4UL     /* a read of all ones           */
#define XHCI_QK_WHY_WINDOW_SMALL    5UL     /* the BAR does not reach it    */
#define XHCI_QK_WHY_NOT_HALTED      6UL     /* HCH not read set             */
#define XHCI_QK_WHY_RESET_REFUSED   7UL     /* xhciReset's rules refused    */
#define XHCI_QK_WHY_WRITE_FAILED    8UL     /* a configuration access failed */
#define XHCI_QK_WHY_READBACK        9UL     /* read back other than written */
#define XHCI_QK_WHY_BUSY            10UL    /* the write bit never cleared  */
#define XHCI_QK_WHY_READ_FF         11UL    /* the control byte read FFh    */
#define XHCI_QK_WHY_ID_UNREAD       12UL    /* no identity ever read        */
#define XHCI_QK_WHY_ID_KEPT         13UL    /* the identity kept            */
#define XHCI_QK_WHY_PSW_HELD        14UL    /* the port switchover held
                                             * this lifetime, so the
                                             * shutdown writes nothing */

/*
 * One packed word per quirk, for the counter block (words 199 to 212, and
 * 325 for RdcUsbXhciStreamDequeueAvoid) and the start's log note
 * (`quirk.<name>`):
 *
 *   bits 1:0    the mode in effect (XHCI_QK_MODE_*)
 *   bits 4:2    the normalization (XHCI_QK_NORM_*)
 *   bit 5       this controller's id is on the quirk's list
 *   bit 6       the quirk applies here (the effective policy)
 *   bit 7       overridden (RdcUsbXhciMsiAvoid under RdcUsbInterruptMode 3)
 *   bits 11:8   the last outcome (XHCI_QK_OUT_*)
 *   bits 15:12  its reason (XHCI_QK_WHY_*)
 *   bits 31:16  the value as read, low 16 bits; FFFFh when none was read
 */
#define XHCI_QK_PACK_MODE(w)        ((w) & 0x3UL)
#define XHCI_QK_PACK_NORM(w)        (((w) >> 2) & 0x7UL)
#define XHCI_QK_PACK_MATCHED        0x00000020UL
#define XHCI_QK_PACK_EFFECTIVE      0x00000040UL
#define XHCI_QK_PACK_OVERRIDDEN     0x00000080UL
#define XHCI_QK_PACK_OUT(w)         (((w) >> 8) & 0xFUL)
#define XHCI_QK_PACK_WHY(w)         (((w) >> 12) & 0xFUL)
#define XHCI_QK_PACK_RAW(w)         (((w) >> 16) & 0xFFFFUL)

/* Not a value read: the raw field of an absent or mistyped value. */
#define XHCI_QK_RAW_NONE            0xFFFFFFFFUL

/*
 * The start's reading and the lifetime's counts, in XHCI_EXTENSION (zeroed
 * with it at every start). The executors in the HCD and the core read
 * XhciQuirkOn; the counts are the counter block's words 215 onward, copied
 * by the thread's poll (hcd_log.c, HcdCountersPoll). An even number of
 * ULONGs, so the extension's amd64 parity (TrailingPad) is unchanged.
 */
typedef struct _XHCI_QUIRK_STATE {
    ULONG Raw[XHCI_QK_COUNT];       /* as read, XHCI_QK_RAW_NONE if not   */
    ULONG Mode[XHCI_QK_COUNT];
    ULONG Norm[XHCI_QK_COUNT];
    ULONG Matched[XHCI_QK_COUNT];
    ULONG On[XHCI_QK_COUNT];        /* the quirk applies here             */
    ULONG Overridden[XHCI_QK_COUNT];
    ULONG Outcome[XHCI_QK_COUNT];
    ULONG Why[XHCI_QK_COUNT];
    ULONG Identity;                 /* the PCI id the lists were matched to */
    ULONG PciRevision;              /* configuration byte 08h, or ~0      */
    /* The counts. */
    ULONG MsiRefused;               /* a message refused or stripped      */
    ULONG HaltsLong;                /* suspend halts past 32 ms           */
    ULONG HaltDelays;               /* delays before the halt             */
    ULONG SavesSkipped;             /* suspends that did not save         */
    ULONG StuckLinkResets;          /* warm resets of a stuck port        */
    ULONG PaddedBlocks;             /* stream blocks padded               */
    ULONG LinkNoOps;                /* No Op TRBs placed                  */
    ULONG IsochDropped;             /* isochronous Successes dropped      */
    ULONG TiCapped;                 /* interrupt endpoints capped         */
    ULONG AsmWrites;                /* ASMedia write sequences completed  */
    ULONG AsmGiveUps;               /* ASMedia sequences given up         */
    ULONG AmdBitClears;             /* AMD suspend bit: writes made       */
    ULONG AmdBitSkips;              /* AMD: suspends it was skipped at    */
    ULONG ShutEhciWrites;           /* shutdowns both registers wrote     */
    ULONG ShutResets;               /* HCRSTs at shutdown                 */
    ULONG ShutFlushes;              /* shutdown flushes acknowledged, drained */
    ULONG ShutFlushSinkOff;         /* ...acknowledged with the sink off  */
    ULONG ShutFlushUnacked;         /* ...not acknowledged in the bound   */
    ULONG Restores;                 /* resumes that restored (the stuck
                                     * link reset's input)                */
    ULONG Reserved;                 /* keeps the count even               */
} XHCI_QUIRK_STATE, *PXHCI_QUIRK_STATE;

XHCI_C_ASSERT(xhci_quirk_state_even,
              (sizeof(XHCI_QUIRK_STATE) % (2 * sizeof(ULONG))) == 0);

/* The value's name, its Linux flag ("none" for
 * RdcUsbXhciStreamDequeueAvoid, this driver's own) and its short log
 * label, for the log and any reader that prints them. NULL past
 * XHCI_QK_COUNT. */
const char *XhciQuirkValueName(ULONG quirk);
const char *XhciQuirkLinuxFlag(ULONG quirk);
const char *XhciQuirkLabel(ULONG quirk);

/* The default (1, or 0 for RdcUsbXhciShutdownReset), and whether a 2 is
 * offered (the generic quirks) or read as 1 (the vendor-register ones). */
ULONG XhciQuirkDefault(ULONG quirk);
ULONG XhciQuirkTwoOffered(ULONG quirk);

/* The mode a value read gives (XHCI_QK_FOUND_* as found), and through
 * `norm` what became of it. An unknown quirk is off. */
ULONG XhciQuirkMode(ULONG quirk, ULONG found, ULONG value, PULONG norm);

/* 1 when `vendorDevice` (PCI offset 0: device 31:16, vendor 15:0) is on the
 * quirk's list. VIA (1106) is vendor-wide for RdcUsbXhciResumeReinit. */
ULONG XhciQuirkMatches(ULONG quirk, ULONG vendorDevice);

/* Whether the quirk applies: every controller at 2, the listed ones at 1. */
ULONG XhciQuirkEffective(ULONG mode, ULONG matched);

/* The start: every quirk reset to its default and unread. */
VOID XhciQuirkInit(PXHCI_QUIRK_STATE st);

/* One value as read: its mode and normalization; the match not yet made.
 * Context: any. */
VOID XhciQuirkSetValue(PXHCI_QUIRK_STATE st, ULONG quirk, ULONG found,
                       ULONG value);

/* The match against `vendorDevice`, and the effective policy, for every
 * quirk but RdcUsbXhciMsiAvoid, which the start decides before the BAR is
 * mapped (XhciQuirkMsiAvoidDecide) and sets with XhciQuirkSetEffective. */
/* Context: any. */
VOID XhciQuirkMatchAll(PXHCI_QUIRK_STATE st, ULONG vendorDevice);
VOID XhciQuirkSetEffective(PXHCI_QUIRK_STATE st, ULONG quirk, ULONG matched,
                           ULONG on, ULONG overridden);

/* 1 when the quirk applies on this controller. Context: any. */
ULONG XhciQuirkOn(const XHCI_QUIRK_STATE *st, ULONG quirk);

/* The last action and why. */
VOID XhciQuirkOutcome(PXHCI_QUIRK_STATE st, ULONG quirk, ULONG outcome,
                      ULONG why);

/* The packed word above. */
ULONG XhciQuirkPacked(const XHCI_QUIRK_STATE *st, ULONG quirk);

/*
 * Whether the start avoids a message (the Fresco Logic MSI quirk).
 * `mode` is RdcUsbXhciMsiAvoid's; `identityKnown` whether an identity was
 * ever read for this FDO, `vendorDevice` that identity. 0 off; 2 always;
 * 1 on a listed controller, and on an unknown one too - a wrongly avoided
 * message costs the line or polling, a wrongly taken one could cost a dead
 * controller.
 */
ULONG XhciQuirkMsiAvoidDecide(ULONG mode, ULONG identityKnown,
                              ULONG vendorDevice);

/* HCCPARAMS1 as the stream consumers read it - MaxPSASize (bits 15:12)
 * cleared when RdcUsbXhciStreamsOff applies, so both the transport
 * decision and OPEN_STREAMS read a controller with no streams. */
ULONG XhciQuirkStreamsHcc1(ULONG streamsOff, ULONG hccparams1);

/*
 * The ASM1042A's wait for its control byte's write bit to clear before
 * each half of the vendor write. Up to `tries` reads of the byte through
 * `read`, with one `stall` after each read that finds the bit still set:
 * XHCI_QK_WHY_NONE at the first read with `busyBit` clear,
 * XHCI_QK_WHY_READ_FF at a read of FFh (the read callback returns FFh when
 * the access fails), XHCI_QK_WHY_BUSY when every read found the bit set.
 * The driver passes 1000 tries and a 50 us stall (hcd_quirk.c).
 * IRQL: the callbacks'; the driver's read needs PASSIVE_LEVEL.
 */
typedef UCHAR (*XHCI_QK_READ_BYTE)(PVOID context);
typedef VOID (*XHCI_QK_STALL)(PVOID context);

ULONG XhciQuirkAsmWait(XHCI_QK_READ_BYTE read, XHCI_QK_STALL stall,
                       PVOID context, UCHAR busyBit, ULONG tries);

#endif /* XHCI_QUIRK_H */
