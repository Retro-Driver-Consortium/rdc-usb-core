/*
 * cm_statb.h - the builder of the status record (cm_status.h): pure, with
 * no kit or system header, host-tested by tests/xhci98/test_cm_status.c.
 * rdc-usb-windows's driver publishes what it builds; the contract's view
 * (rdcutbt.h's RdcuTbtView, src/usb4/rdcutbv.c, design record 0064) reads
 * its routers from it.
 *
 * Context: any; no lock, no allocation. The caller passes a snapshot it
 * owns (the connection manager's work context reads its own state).
 */

#ifndef CM_STATB_H
#define CM_STATB_H

#include "tbt_icm.h"
#include "tbt_u4cm.h"
#include "tbt_topo.h"
#include "cm_status.h"

/* The domain's side of the record: what is not in TBT_ICM or TBT_U4CM. */
typedef struct _CM_STATUS_IN {
    ULONG NhiId;            /* vendor 15:0, device 31:16                   */
    ULONG Profile;          /* CM_PROFILE_*                                */
    ULONG Stage;            /* CM_ST_STAGE_*                               */
    ULONG Inert;            /* CM_INERT_*                                  */
    ULONG Cm;               /* CM_ST_CM_*                                  */
    ULONG PortCount;        /* the tunnel-port set, up to CM_ST_MAX_PORTS  */
    ULONG PortBdf[CM_ST_MAX_PORTS];
    ULONG PortActive;       /* bit n: an active member                     */
    ULONG PathCount[CM_ST_MAX_PORTS];   /* 0 where unknown                 */
    ULONG Path[CM_ST_MAX_PORTS][CM_ST_PATH_MAX];
    ULONG Echo;             /* the ask last read                          */
    ULONG IcmNoUsb3;        /* a Thunderbolt 3 ICM host (Falcon, Alpine or
                               Titan Ridge, not Maple Ridge): no USB3
                               tunnel exists                              */
    ULONG Handover;         /* the handover's tier in bits 2:0, bit 3
                               written this boot (CmOscReport); NT: bit 4
                               the guard's skip, 5 a timeout this boot, 6
                               an unknown board at reads 0, 7 no routine
                               route, 8 the deferral's bound, 9 ECAM
                               needing reads 1; every system: 10 the same
                               code refused at
                               RdcUsbCmAsm4242Structural 0                */
    ULONG Blocked;          /* bit n: port n blocked by a 9x eject; bit
                               4 + n: an eject in progress there
                               (CM_ST_F_BLOCKED_*, CM_ST_F_EJECTING_SHIFT)  */
    ULONG KidBridge[4];     /* kid slot n+1's chain port (XHCI_TBT_BDF) while
                               its occupancy stands, else 0              */
    ULONG InferPort;        /* the USB4 port whose
                               PCIe tunnel an inferred eject tore down and
                               the read-back confirmed closed, for its
                               connection now, else 0                    */
    ULONG InferBdf;         /* the member it reached                     */
} CM_STATUS_IN, *PCM_STATUS_IN;

/*
 * The record into buf (at least CM_ST_MAX_BYTES), from `in` and whichever
 * connection manager runs: `icm` under CM_ST_CM_ICM, `u4` (with `binds`,
 * the port-to-bridge correspondence, or NULL) under CM_ST_CM_USB4; both
 * NULL otherwise. The stamp is left 0 (CmStatusStamp).
 * Returns the record's length in bytes.
 */
ULONG CmStatusBuild(UCHAR *buf, const CM_STATUS_IN *in, const TBT_ICM *icm,
                    const TBT_U4CM *u4, const XHCI_TBT_BINDS *binds);

/* TRUE when two records differ in anything but the stamp. */
BOOLEAN CmStatusChanged(const UCHAR *a, ULONG aBytes, const UCHAR *b,
                        ULONG bBytes);

/* The stamp: the generation, the system's uptime in seconds and the
 * system time as KeQuerySystemTime returned it (two words, no arithmetic):
 * the tool tells this boot's record from an earlier boot's by them. */
VOID CmStatusStamp(UCHAR *buf, ULONG generation, ULONG uptimeS,
                   ULONG systemLo, ULONG systemHi);

/* The Windows 98 instance path of the function at `bdf` through `cfg`'s
 * reader: up to `room` elements, leaf first, then the root bus. FALSE
 * where it cannot be read whole or is longer. PASSIVE_LEVEL where the
 * reader needs it. */
BOOLEAN CmStatusPciPath(const XHCI_TBT_CFG *cfg, ULONG bdf, PULONG path,
                        PULONG count, ULONG room);

/* The publication's state, one per NHI, rdc-usb-windows's driver's
 * (its CM_NHI.StatusPub); touched by the connection manager's thread
 * alone, but for the query name's fields (below). */
/* RdcUsbCmBridgeDiag: the bus numbering's last
 * attempt, dwords: 0 sequence, 1 port bdf, 2 outcome, 3 seen (functions
 * 23:16, bridges 15:8, tries 7:0), 4 the port's 18h, 5 window outcome,
 * 6 the port's 20h, 7 window need, 8 where, 9 undone (failed 31:16),
 * 10-11 the first two bridges' bdf, 12-13 their 18h as left, 14-15 their
 * 20h as left, 16 flags (bit 0 held by a child devnode, bit 1 PCI.VXD's
 * guard refused, bit 2 the port read up), 17 the guard's reading, 18 the
 * interrupt lines (outcome 7:0, the port's line 15:8, its pin 23:16),
 * 19 their counts (functions 7:0, set 15:8, kept 23:16, other pin 31:24). */
#define CM_BRDIAG_WORDS 20

/* RdcUsbCmNoIrqDiag: the last
 * no-interrupt attempt of any member, twelve dwords as cm_noirq.h's
 * CM_NI_DIAG_WORDS lays them out (0 the sequence). */
#define CM_NIDIAG_WORDS 12

/* RdcUsbCmQueryName's longest name with its terminator, as the driver's
 * CM_Q_NAME_CHARS (kept until written). */
#define CM_ST_QNAME_CHARS 24

typedef struct _CM_STATUS_PUB {
    PVOID DevKey;           /* the hardware key, opened in the start      */
    PVOID DrvKey;           /* the driver key, for the ask                */
    ULONG Echo;             /* the ask last read                          */
    ULONG AskAtMs;          /* when it was read                           */
    ULONG Started;          /* a pass has seen the instance started       */
    ULONG Published;        /* a record was written in this load          */
    ULONG Generation;
    ULONG LastBytes;        /* 0: nothing written since the start         */
    ULONG BuiltBytes;       /* Built's length, 0 before the first build:
                               the query device's record (cm_qryos.c)     */
    ULONG Writes;
    ULONG Failures;
    ULONG LastError;        /* the last failed write's NTSTATUS           */
    ULONG Dirty;            /* the last write failed: try again           */
    ULONG Deferred;         /* 9x: writes left away from S0             */
    /* RdcUsbCmQueryName as last asked for (QNameSeq) and as last written
     * (QNameWritten), under the NHI's BrDiagLock: set by the PnP
     * dispatch, written by it or by the thread's next pass. */
    ULONG QNameSeq;
    ULONG QNameWritten;
    ULONG QNameChars;
    WCHAR QName[CM_ST_QNAME_CHARS];
    ULONG PathBdf[CM_ST_MAX_PORTS];     /* 98: the paths computed, for   */
    ULONG PathCount[CM_ST_MAX_PORTS];   /* these members (0: unknown)    */
    ULONG PathAtMs[CM_ST_MAX_PORTS];    /* when an unknown one was tried */
    ULONG Path[CM_ST_MAX_PORTS][CM_ST_PATH_MAX];
    UCHAR Last[CM_ST_MAX_BYTES];
    UCHAR Built[CM_ST_MAX_BYTES];
} CM_STATUS_PUB;

#endif /* CM_STATB_H */
