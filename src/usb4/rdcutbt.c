/*
 * rdcutbt.c - the connection manager's adapter: tiers A and P of src/usb4
 * run through the host contract (design record 0051, section 5; record
 * 0005, section 6.2; roadmap task 5.4). Its entries are rdcutbt.h's.
 *
 * It fills TBT_HOST (tbt_ring.h) and TBT_CFG (tbt_hw.h) from the services
 * of rdcuhost.h, carries a host's asks out as passes of one resumable work
 * entry, samples the host interface's liveness (cm_live.h) and hands the
 * tunnel changes out one by one. It is polled: no ring interrupt, no
 * upcall, no networking, and tier P is not called (record 0051, section
 * 5.2, "Left out of the first form").
 *
 * The sequences are tier A's own, in the order its other user runs them
 * (xHCI98 3.6.0.0, src/cm/cm_nhi.c, cm_thr.c and cm_power.c:
 * the activation, the liveness actions, the probe, preparation and recovery,
 * the suspend, resume and stop, the configuration space's access, Bus Master
 * and force power were written after those files and follow them closely;
 * docs/legal-provenance.md); a step of a pass that fails ends that pass.
 * What a recovery of a lost host interface cannot do here is the PCI side:
 * the host is told with one RESYNC and reads every tunnel port again, and
 * the ports whose tunnel the recovery took down are rebuilt only once the
 * host has drained it.
 *
 * Contexts: the work context of the host interface's handle for every
 * function but RdcuTbtAsk and what it calls (tbtAskAllowed), which may run
 * in deferred context and beside the work entry. No lock is taken or held.
 *
 * C89, no C runtime library.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcuhost.h"
#include "rdcutbt.h"
#include "rdcutypes.h"
#include "tbt_regs.h"
#include "tbt_ring.h"
#include "tbt_hw.h"
#include "tbt_icm.h"
#include "tbt_u4cm.h"
#include "cm_live.h"
#include "cm_vals.h"
#include "cm_statb.h"
#include "rdcutbv.h"

/* What RdcuTbtCreate states (docs/testing/rdcutbt.md): the stack from MSVC
   6.0's frames on x86 (at most 11,716 bytes) with an allowance for the
   host's services, provisional for another compiler; the runs measured on
   the fake fabric. */
#define TBT_WORK_STACK_BYTES    16384UL
#define TBT_LONGEST_RUN_US      100000UL
#define TBT_STOPPING_RUN_US     10000UL

/* A stopping wait's make-up, in steps (record 0051, section 5.4). */
#define TBT_STALL_STEP_US       50UL

/* With nothing to do, the host is asked again after this. */
#define TBT_NOTHING_MS          1000UL

/* The size register as the software connection manager programs it. */
#define TBT_U4_RX_SIZE          (TBT_RING_U4_ENTRIES | (TBT_RING_BUF_BYTES << TBT_RX_BUFSIZE_SHIFT))
#define TBT_SIZE_OFFSET         (TBT_RX_RING(0) + TBT_RING_SIZE_REG)

#define TBT_PCI_COMMAND         0x04UL
#define TBT_PCI_MEMORY          0x0002UL
#define TBT_PCI_BUS_MASTER      0x0004UL

/* Where the instance is (Phase). FAILED is a start or resume that did not
   leave a connection manager running; INERT a start that selected none. */
#define TBT_PH_NEW              0UL
#define TBT_PH_RUN              1UL
#define TBT_PH_INERT            2UL
#define TBT_PH_FAILED           3UL
#define TBT_PH_SUSPENDED        4UL
#define TBT_PH_STOPPED          5UL

typedef struct _TBT_END {
    ULONG Ready;
    ULONG Kind;
    RDCU_STATUS Status;
} TBT_END;

/* A carried record as RDCU_TBT_CARRY holds it: when it was written, by what
   function's instance, and tier A's own record. */
#define TBT_CARRY_MS            120000UL

typedef struct _TBT_CARRY_IN {
    ULONG Mark;                     /* RDCU_TBT_CARRY_MARK */
    ULONG Format;                   /* RDCU_TBT_CARRY_FORMAT */
    ULONG Bytes;                    /* sizeof(TBT_CARRY_IN) */
    ULONG Ids;                      /* PCI dword 0 */
    ULONG SubVendor;
    ULONG WrittenMs;
    TBT_U4_CARRY Carry;
} TBT_CARRY_IN;

RDCU_C_ASSERT(TbtCarryFits, sizeof(TBT_CARRY_IN) <= sizeof(RDCU_TBT_CARRY));
/* Tier A's record changed: raise RDCU_TBT_CARRY_FORMAT with this figure. */
RDCU_C_ASSERT(TbtCarryFormat, RDCU_TBT_CARRY_FORMAT == 1UL && sizeof(TBT_U4_CARRY) == 396);

typedef struct _TBT_ADAPT_COUNTERS {
    ULONG LogDropped;       /* lines the host dropped */
    ULONG AskOverwritten;   /* an ask published over one not yet claimed */
    ULONG Replaced;         /* asks a stop replaced */
    ULONG Reentries;        /* an entry called from inside another */
    ULONG CfgFailures;      /* configuration accesses refused or not whole */
    ULONG MadeUpMs;         /* stopping sleeps made up by stalls */
    ULONG Polls;
    ULONG Samples;
    ULONG Recovered;
    ULONG RecoverRefused;
} TBT_ADAPT_COUNTERS;

struct RdcuTbt {
    RDCU_HOST *HostHandle;

    /* The asks (record 0051, section 5.2.1). StopWord is stored by
       RdcuTbtAsk(_STOP) alone and never cleared; AskWord holds one kind
       published by RdcuTbtAsk and is emptied by the work entry's exchange
       alone. Asked is set by any ask and read by the destruction. */
    volatile RDCU_U32 StopWord;
    volatile RDCU_U32 AskWord;
    volatile RDCU_U32 Asked;
    RDCU_TBT_START Start;           /* copied before the start is published */
    RDCU_SETTING Settings[RDCU_TBT_SET_COUNT];
    TBT_END End;                    /* the start, suspend or resume last claimed */
    TBT_END StopEnd;
    RDCU_TBT_STARTED Started;
    TBT_CARRY_IN CarryIn;           /* as the start gave it */
    TBT_CARRY_IN CarryOut;          /* as the stop leaves it */
    ULONG StartBegun;

    ULONG InEntry;                  /* an entry runs, or is parked */
    volatile ULONG Phase;           /* TBT_PH_* */
    ULONG Kind;                     /* RDCU_TBT_KIND_*, of what was activated */

    TBT_HOST Host;
    TBT_CFG Cfg;
    const TBT_HW_PROFILE *Hw;
    TBT_HW_SELECTION Sel;
    TBT_HW_POWER Power;
    CM_VALUES Values;
    ULONG PcieTunnel;               /* RDCU_TBT_SET_PCIE_TUNNEL as taken: 0 or 1 */
    TBT_RING Ring;
    TBT_U4_CONFIG U4Config;
    union {
        TBT_U4CM U4;
        TBT_ICM Icm;
    } Cm;

    /* The ring block. */
    void *Block;
    RDCU_DEVADDR BlockDev;
    ULONG BlockBytes;

    /* Access, as the liveness gate takes it. */
    CM_LIVE Live;
    ULONG AccessClass;              /* CM_ACCESS_* of the sequence running */
    ULONG RecOnes;                  /* an all-ones read inside a recovery's attempt */
    ULONG CfgWriteFailures;
    ULONG ForcePowerRefused;
    ULONG BusMasterSetHere;
    ULONG LiveIds;                  /* PCI dword 0 and BAR0 as the start read them */
    ULONG LiveBar0;
    ULONG LiveBar0Hi;
    ULONG LiveNeedBm;
    ULONG GoneDone;                 /* the loss for good told once */

    /* The fine clock. */
    ULONG FineLast;
    ULONG FineCpu;
    ULONG FineRest;                 /* counts short of a whole millisecond */
    ULONG FineUs;                   /* the whole milliseconds, in microseconds */

    /* The poll. */
    ULONG PollMs;                   /* when the next poll pass is due */
    ULONG ResyncFlags;              /* RDCU_TBT_ACTF_* of a RESYNC owed */
    ULONG ResyncOwed;
    ULONG Barred;                   /* bit port - 1: barred until the host drained */
    ULONG Drained;                  /* RdcuTbtNextAction answered RDCU_FALSE since */

    TBT_ADAPT_COUNTERS Counters;

    /* The view's status record (record 0064, section 3.2), built by
       RdcuTbtView alone. */
    UCHAR ViewStatus[CM_ST_MAX_BYTES];
};

/* ---------------------------------------------------------------------- */
/* Small helpers                                                          */
/* ---------------------------------------------------------------------- */

/* Context: Any; never waits. */
static VOID tbtZero(PVOID p, RDCU_SIZE bytes)
{
    PUCHAR b;

    b = (PUCHAR)p;
    while (bytes != 0) {
        *b++ = 0;
        bytes--;
    }
}

/* Context: Any; never waits. */
static VOID tbtCopy(PVOID to, const void *from, RDCU_SIZE bytes)
{
    PUCHAR d;
    const UCHAR *s;

    d = (PUCHAR)to;
    s = (const UCHAR *)from;
    while (bytes != 0) {
        *d++ = *s++;
        bytes--;
    }
}

/* "cm: <label> <value in hexadecimal>", one line; a dropped one counted.
   Context: Any; never waits. */
static VOID tbtLog(RDCU_TBT *t, const char *label, ULONG value)
{
    char line[96];
    ULONG n;
    ULONG i;
    ULONG d;

    n = 0;
    line[n++] = 'c';
    line[n++] = 'm';
    line[n++] = ':';
    line[n++] = ' ';
    while (*label != 0 && n < 80) {
        line[n++] = *label++;
    }
    line[n++] = ' ';
    for (i = 0; i < 8; i++) {
        d = (value >> (28 - 4 * i)) & 0xFUL;
        line[n++] = (char)(d < 10 ? '0' + d : 'a' + (d - 10));
    }
    line[n] = 0;
    if (!RdcuSvcLogLine(line)) {
        t->Counters.LogDropped++;
    }
}

/* The cancel word read gone: the gate shut for good.
   Context: Work; never waits. */
static BOOLEAN tbtGone(RDCU_TBT *t)
{
    if (RdcuSvcWaitCancelled(t->HostHandle) != RDCU_CANCEL_GONE) {
        return FALSE;
    }
    if (!t->Live.Revoked) {
        CmLiveRevoke(&t->Live);
    }
    return TRUE;
}

/* Whether ordinary work may reach the host interface.
   Context: Work; never waits. */
static BOOLEAN tbtTransport(RDCU_TBT *t)
{
    return (BOOLEAN)(!tbtGone(t) && CmLiveTransport(&t->Live));
}

/* ---------------------------------------------------------------------- */
/* TBT_HOST                                                               */
/* ---------------------------------------------------------------------- */

/* Context: Any; never waits. */
static BOOLEAN tbtInBar(RDCU_TBT *t, ULONG offset)
{
    return (BOOLEAN)(t->Start.Bar0.Length >= 4 && (offset & 3UL) == 0 &&
                     (RDCU_SIZE)offset <= t->Start.Bar0.Length - 4);
}

/* One register under an access class: all ones where the gate refuses it,
   as a window that does not decode reads.
   Context: Work; never waits. */
static ULONG tbtReadAs(RDCU_TBT *t, ULONG cls, ULONG offset)
{
    ULONG v;

    if (!tbtInBar(t, offset)) {
        return 0xFFFFFFFFUL;
    }
    if (tbtGone(t) || !CmLiveAdmits(&t->Live, cls)) {
        t->Live.Counters.RefusedReads++;
        return 0xFFFFFFFFUL;
    }
    v = RdcuSvcRegRead32(t->Start.Bar0.Base, offset);
    if (v == 0xFFFFFFFFUL && (t->Live.State == CM_LIVE_PREPARING ||
                              t->Live.State == CM_LIVE_RECOVERING)) {
        t->RecOnes = 1;
    }
    return v;
}

/* Context: Work; never waits. */
static ULONG tbtRead32(PVOID context, ULONG offset)
{
    RDCU_TBT *t;

    t = (RDCU_TBT *)context;
    return tbtReadAs(t, t->AccessClass, offset);
}

/* Context: Work; never waits. */
static VOID tbtWrite32(PVOID context, ULONG offset, ULONG value)
{
    RDCU_TBT *t;

    t = (RDCU_TBT *)context;
    if (!tbtInBar(t, offset)) {
        return;
    }
    if (t->AccessClass == CM_ACCESS_PROBE || t->AccessClass == CM_ACCESS_PREPARE ||
        tbtGone(t) || !CmLiveAdmits(&t->Live, t->AccessClass)) {
        t->Live.Counters.RefusedWrites++;
        return;
    }
    RdcuSvcRegWrite32(t->Start.Bar0.Base, offset, value);
}

/* Context: Work; never waits. */
static VOID tbtStall(PVOID context, ULONG microseconds)
{
    (VOID)context;
    RdcuSvcStall(microseconds);
}

/* A wait of at least what was asked, as tier A's deadlines count it. A
   sleep RDCU_CANCEL_STOPPING ended is made up whole by stalls, counted by
   what they asked and not by a clock, whose one step may be 16 ms; the
   sleep's own part, perhaps nothing, is not counted. RDCU_CANCEL_GONE ends
   it at once, as it ends every wait.
   Context: Work; may wait. */
static VOID tbtSleep(PVOID context, ULONG milliseconds)
{
    RDCU_TBT *t;
    ULONG ms;
    ULONG us;

    t = (RDCU_TBT *)context;
    if (RdcuSvcSleep(t->HostHandle, milliseconds) != RDCU_WAIT_CANCELLED) {
        return;
    }
    for (ms = 0; ms < milliseconds; ms++) {
        for (us = 0; us < 1000UL; us += TBT_STALL_STEP_US) {
            if (RdcuSvcWaitCancelled(t->HostHandle) == RDCU_CANCEL_GONE) {
                return;
            }
            RdcuSvcStall(TBT_STALL_STEP_US);
        }
        t->Counters.MadeUpMs++;
    }
}

/* Context: Work; never waits. */
static ULONG tbtNowMs(PVOID context)
{
    (VOID)context;
    return RdcuSvcClockMs();
}

/* The fine count's low word made microseconds, by whole milliseconds and
   the counts short of one, in 32 bits. A difference is held so that neither
   sum overflows; a gap longer than the low word's wrap, and a reading on
   another processor, only make the clock slow. Never fast: the divisor of
   the part below a millisecond is rounded up.
   Context: Work; never waits. */
static ULONG tbtClockUs(PVOID context)
{
    RDCU_TBT *t;
    RDCU_U32 lo;
    RDCU_U32 hi;
    RDCU_U32 cpu;
    ULONG rate;
    ULONG counts;
    ULONG ms;

    t = (RDCU_TBT *)context;
    rate = t->Start.FineRate;
    RdcuSvcClockFine(&lo, &hi, &cpu);
    counts = lo - t->FineLast;
    if (cpu != t->FineCpu) {
        counts = 0;
    }
    t->FineLast = lo;
    t->FineCpu = cpu;
    if (counts > 0xFFFFFFFFUL - t->FineRest) {
        counts = 0xFFFFFFFFUL - t->FineRest;
    }
    counts += t->FineRest;
    ms = counts / rate;
    t->FineRest = counts % rate;
    if (ms > 4000000UL) {
        ms = 4000000UL;
    }
    t->FineUs += ms * 1000UL;
    if (rate <= 4000000UL) {
        return t->FineUs + (t->FineRest * 1000UL) / rate;
    }
    return t->FineUs + t->FineRest / ((rate - 1UL) / 1000UL + 1UL);
}

/* Context: Any; never waits. */
static VOID tbtHostLog(PVOID context, const char *label, ULONG value)
{
    tbtLog((RDCU_TBT *)context, label, value);
}

/* Tier A's access gate (record 0051, section 5.4): gone, or the liveness
   gate refusing the class of the sequence running; never a stop asked.
   Context: Work; never waits. */
static BOOLEAN tbtCancelled(PVOID context)
{
    RDCU_TBT *t;

    t = (RDCU_TBT *)context;
    if (tbtGone(t)) {
        return TRUE;
    }
    if (t->RecOnes && (t->AccessClass == CM_ACCESS_PREPARE ||
                       t->AccessClass == CM_ACCESS_RECOVERY)) {
        return TRUE;
    }
    return (BOOLEAN)!CmLiveAdmits(&t->Live, t->AccessClass);
}

/* ---------------------------------------------------------------------- */
/* TBT_CFG                                                                */
/* ---------------------------------------------------------------------- */

/* One dword of the function's own configuration space; all ones when it
   could not be read whole, or after the gate shut for good.
   Context: Work; may wait. */
static ULONG tbtCfgRead(PVOID context, ULONG offset)
{
    RDCU_TBT *t;
    UCHAR b[4];
    RDCU_U32 moved;

    t = (RDCU_TBT *)context;
    moved = 0;
    if (tbtGone(t) ||
        RdcuSvcPciRead(t->HostHandle, offset, b, 4, &moved) != RDCU_OK ||
        moved != 4) {
        t->Counters.CfgFailures++;
        return 0xFFFFFFFFUL;
    }
    if (b[0] == 0xFF && b[1] == 0xFF && b[2] == 0xFF && b[3] == 0xFF &&
        (t->AccessClass == CM_ACCESS_PREPARE || t->AccessClass == CM_ACCESS_RECOVERY)) {
        t->RecOnes = 1;
    }
    return (ULONG)b[0] | ((ULONG)b[1] << 8) | ((ULONG)b[2] << 16) |
           ((ULONG)b[3] << 24);
}

/* `bytes` (2 or 4) at offset. A preparation writes the Command register and
   the platform's two registers alone.
   Context: Work; may wait. */
static BOOLEAN tbtCfgPut(RDCU_TBT *t, ULONG offset, ULONG value, ULONG bytes)
{
    UCHAR b[4];
    RDCU_U32 moved;

    b[0] = (UCHAR)(value & 0xFF);
    b[1] = (UCHAR)((value >> 8) & 0xFF);
    b[2] = (UCHAR)((value >> 16) & 0xFF);
    b[3] = (UCHAR)((value >> 24) & 0xFF);
    moved = 0;
    if (tbtGone(t) || t->AccessClass == CM_ACCESS_PROBE ||
        !CmLiveAdmits(&t->Live, t->AccessClass) ||
        (t->AccessClass == CM_ACCESS_PREPARE && offset != TBT_PCI_COMMAND &&
         offset != TBT_ICL_VS_CAP_22 && offset != TBT_ICL_VS_CAP_15) ||
        RdcuSvcPciWrite(t->HostHandle, offset, b, bytes, &moved) != RDCU_OK ||
        moved != bytes) {
        t->Counters.CfgFailures++;
        return FALSE;
    }
    return TRUE;
}

/* Context: Work; may wait. */
static VOID tbtCfgWrite(PVOID context, ULONG offset, ULONG value)
{
    RDCU_TBT *t;

    t = (RDCU_TBT *)context;
    if (!tbtCfgPut(t, offset, value, 4)) {
        t->CfgWriteFailures++;
        if (offset == TBT_ICL_VS_CAP_22) {
            t->ForcePowerRefused = 1;
        }
    }
}

/* The Command register's Bus Master bit: set only where it was clear, the
   setting recorded, and read back; cleared only where set here. One word,
   so that the status half's write-one-to-clear bits are left alone; a
   register that does not answer is never written.
   Context: Work; may wait. */
static BOOLEAN tbtBusMaster(RDCU_TBT *t, BOOLEAN on)
{
    ULONG v;

    v = tbtCfgRead(t, TBT_PCI_COMMAND);
    if (v == 0xFFFFFFFFUL) {
        return FALSE;
    }
    if (on) {
        if ((v & TBT_PCI_BUS_MASTER) == 0) {
            if (!tbtCfgPut(t, TBT_PCI_COMMAND,
                           (v & 0xFFFFUL) | TBT_PCI_BUS_MASTER, 2)) {
                return FALSE;
            }
            t->BusMasterSetHere = 1;
            v = tbtCfgRead(t, TBT_PCI_COMMAND);
            return (BOOLEAN)(v != 0xFFFFFFFFUL && (v & TBT_PCI_BUS_MASTER) != 0);
        }
        return TRUE;
    }
    if (t->BusMasterSetHere && (v & TBT_PCI_BUS_MASTER) != 0 &&
        tbtCfgPut(t, TBT_PCI_COMMAND, v & 0xFFFFUL & ~TBT_PCI_BUS_MASTER, 2)) {
        t->BusMasterSetHere = 0;
    }
    return TRUE;
}

/* The platform's own sequence, its refused writes a failure; a claim on
   force power whose write was refused does not stand. May wait.
   Context: Work; may wait. */
static BOOLEAN tbtPlatformInit(RDCU_TBT *t)
{
    ULONG before;
    BOOLEAN owned;
    LONG rc;

    before = t->CfgWriteFailures;
    owned = t->Power.ForcePowerSetHere;
    t->ForcePowerRefused = 0;
    rc = TbtHwPlatformInit(t->Hw, &t->Cfg, &t->Host, &t->Power);
    if (!owned && t->Power.ForcePowerSetHere && t->ForcePowerRefused) {
        t->Power.ForcePowerSetHere = FALSE;
    }
    return (BOOLEAN)(rc == TBT_OK && t->CfgWriteFailures == before);
}

/* ---------------------------------------------------------------------- */
/* The start                                                              */
/* ---------------------------------------------------------------------- */

/* The hardware row as cm_vals.c's start decision names it.
   Context: Any; never waits. */
static ULONG tbtProfileOf(const TBT_HW_PROFILE *hw)
{
    if (hw == NULL) {
        return CM_PROFILE_UNKNOWN;
    }
    if (hw->Icm == &TbtIcmProfileFalconRidge) {
        return CM_PROFILE_ICM_FR;
    }
    if (hw->Icm == &TbtIcmProfileAlpineRidge) {
        return CM_PROFILE_ICM_AR;
    }
    if (hw->Icm == &TbtIcmProfileTitanRidge) {
        return hw->Ownership == TBT_HW_OWN_AUTH_DONE ? CM_PROFILE_ICM_MR
                                                     : CM_PROFILE_ICM_TR;
    }
    if (hw->Icm == &TbtIcmProfileIceLake) {
        return hw->Ownership == TBT_HW_OWN_AUTH_DONE ? CM_PROFILE_ICM_TGL
                                                     : CM_PROFILE_ICM_ICL;
    }
    return CM_PROFILE_USB4;
}

/* Context: Work; never waits. */
static VOID tbtTakeValues(RDCU_TBT *t)
{
    const RDCU_SETTING *s;

    s = t->Settings;
    CmValuesDefault(&t->Values);
    CmValuesTake(&t->Values, CM_VAL_MODE, 1, s[RDCU_TBT_SET_MODE].Value);
    CmValuesTake(&t->Values, CM_VAL_APPROVE, 1, s[RDCU_TBT_SET_APPROVE].Value);
    CmValuesTake(&t->Values, CM_VAL_POLL_IDLE_MS, 1, s[RDCU_TBT_SET_POLL_IDLE_MS].Value);
    CmValuesTake(&t->Values, CM_VAL_CMD_TIMEOUT_MS, 1, s[RDCU_TBT_SET_CMD_TIMEOUT_MS].Value);
    CmValuesTake(&t->Values, CM_VAL_APPROVE_TIMEOUT_MS, 1, s[RDCU_TBT_SET_APPROVE_TIMEOUT_MS].Value);
    CmValuesTake(&t->Values, CM_VAL_USB3_TUNNEL, 1, s[RDCU_TBT_SET_USB3_TUNNEL].Value);
    CmValuesTake(&t->Values, CM_VAL_LANE_BONDING, 1, s[RDCU_TBT_SET_LANE_BONDING].Value);
    CmValuesTake(&t->Values, CM_VAL_PREOS_CLEANUP, 1, s[RDCU_TBT_SET_PREOS_CLEANUP].Value);
    CmValuesTakeAsmPcie7(&t->Values, 1, s[RDCU_TBT_SET_ASM_PCIE7].Value);
    CmValuesTakeUsb4V2(&t->Values, 1, s[RDCU_TBT_SET_USB4_V2].Value);
    CmValuesTakeGen4Elr(&t->Values, 1, s[RDCU_TBT_SET_GEN4_RECOVERY].Value);
    CmValuesTakeSleepEntry(&t->Values, 1, s[RDCU_TBT_SET_SLEEP_ENTRY].Value);
    /* RdcUsbCmPcieTunnel (record 0064, section 5): 0 or 1, another value
       the default, 1, and logged. */
    t->PcieTunnel = RDCU_TBT_SET_PCIE_TUNNEL_DEFAULT;
    if (s[RDCU_TBT_SET_PCIE_TUNNEL].Value == 0) {
        t->PcieTunnel = 0;
    } else if (s[RDCU_TBT_SET_PCIE_TUNNEL].Value != 1) {
        tbtLog(t, "set.pcie-tunnel.refused", s[RDCU_TBT_SET_PCIE_TUNNEL].Value);
    }
}

/* Context: Work; never waits. */
static VOID tbtAccessors(RDCU_TBT *t)
{
    RDCU_U32 hi;
    RDCU_U32 lo;
    RDCU_U32 cpu;
    ULONG rate;

    t->Host.Context = t;
    t->Host.Read32 = tbtRead32;
    t->Host.Write32 = tbtWrite32;
    t->Host.Stall = tbtStall;
    t->Host.Sleep = tbtSleep;
    t->Host.NowMs = tbtNowMs;
    t->Host.BootMs = NULL;   /* RdcuSvcClockMs has no required boot origin. */
    t->Host.Log = tbtHostLog;
    t->Host.Cancelled = tbtCancelled;
    rate = t->Start.FineRate;
    if (rate != 0) {
        RdcuSvcClockFine(&lo, &hi, &cpu);
        t->FineLast = lo;
        t->FineCpu = cpu;
        t->Host.ClockUs = tbtClockUs;
        t->Host.TickUs = 999UL / rate + 1UL;
    } else {
        /* Tier A's stand-in, NowMs times 1000, moves by the clock's step. */
        t->Host.ClockUs = NULL;
        t->Host.TickUs = t->Start.ClockResolutionMs * 1000UL;
    }
    t->Cfg.Context = t;
    t->Cfg.Read32 = tbtCfgRead;
    t->Cfg.Write32 = tbtCfgWrite;
}

/* Context: Work; never waits. */
static RDCU_STATUS tbtInert(RDCU_TBT *t, ULONG why)
{
    t->Started.Kind = RDCU_TBT_KIND_NONE;
    t->Started.Inert = why;
    t->Started.Reason = t->Sel.Reason;
    t->Phase = TBT_PH_INERT;
    tbtLog(t, "start.inert", why);
    return RDCU_OK;
}

/* Context: Work; never waits. */
static RDCU_STATUS tbtStartFailed(RDCU_TBT *t, RDCU_STATUS status)
{
    if (tbtGone(t)) {
        status = RDCU_E_GONE;
    }
    CmLiveDisarm(&t->Live);
    t->Phase = TBT_PH_FAILED;
    tbtLog(t, "start.failed", (ULONG)(-status));
    return status;
}

/* The block and the Bus Master bit. Tier A asks for ring memory below 4 GB,
   aligned to 16 bytes; 64 KiB is the boundary no block of its crosses.
   Context: Work; may wait. */
static RDCU_STATUS tbtActivate(RDCU_TBT *t, ULONG bytes)
{
    t->Block = RdcuSvcDmaAlloc(t->HostHandle, bytes, TBT_RING_DMA_ALIGN,
                               0x10000UL, &t->BlockDev);
    if (t->Block == RDCU_NULL) {
        return RDCU_E_NOMEM;
    }
    t->BlockBytes = bytes;
    if (!tbtBusMaster(t, TRUE)) {
        return RDCU_E_IO;
    }
    return RDCU_OK;
}

/* The monitor armed on the size register as the ring start left it. FALSE:
   the host interface does not answer.
   Context: Work; never waits. */
static BOOLEAN tbtArm(RDCU_TBT *t)
{
    ULONG v;
    ULONG want;

    v = tbtReadAs(t, CM_ACCESS_PROBE, TBT_SIZE_OFFSET);
    want = t->Ring.Entries | (TBT_RING_BUF_BYTES << TBT_RX_BUFSIZE_SHIFT);
    if (v == 0xFFFFFFFFUL) {
        return FALSE;
    }
    if (v != want) {
        if (t->Kind == RDCU_TBT_KIND_SOFTWARE) {
            return FALSE;
        }
        /* Readable but not as written: all-ones detection alone. */
        tbtLog(t, "live.no-readback", v);
        v = 0;
    }
    return CmLiveArm(&t->Live, v, RdcuSvcClockMs());
}

/* Whether the block given is a record this adapter reads and recent enough.
   Context: Work; never waits. */
static BOOLEAN tbtCarryReads(const RDCU_TBT *t)
{
    return (BOOLEAN)(t->CarryIn.Mark == RDCU_TBT_CARRY_MARK &&
                     t->CarryIn.Format == RDCU_TBT_CARRY_FORMAT &&
                     t->CarryIn.Bytes == sizeof(TBT_CARRY_IN) &&
                     t->CarryIn.Carry.Valid &&
                     RdcuSvcClockMs() - t->CarryIn.WrittenMs <= TBT_CARRY_MS);
}

/* Whether it is this function's too. The age is
   compared on the 32-bit clock's wrap, as tier A compares.
   Context: Work; never waits. */
static BOOLEAN tbtCarryHolds(RDCU_TBT *t)
{
    return (BOOLEAN)(tbtCarryReads(t) &&
                     t->CarryIn.Ids == t->LiveIds &&
                     t->CarryIn.SubVendor == (t->Start.Subsystem & 0xFFFFUL));
}

/* What the stopped instance hands on. A software one that reached its host
   router: tier A's own answer. One that did not, whatever its start ended
   for, left every tunnel as it was: what it was given, with the time it was
   written, the clean-up's mark kept only at the clean-up's setting, as tier
   A has it. A firmware one that began, or an interface that is gone: none.
   Context: Work; never waits. */
static VOID tbtCarryOut(RDCU_TBT *t)
{
    tbtZero(&t->CarryOut, sizeof(t->CarryOut));
    if (tbtGone(t) || (t->Kind == RDCU_TBT_KIND_FIRMWARE && t->Cm.Icm.Ring != NULL)) {
        return;
    }
    if (t->Kind != RDCU_TBT_KIND_SOFTWARE || t->Cm.U4.Ring == NULL ||
        !t->Cm.U4.HostReached) {
        if (tbtCarryReads(t)) {
            t->CarryOut = t->CarryIn;
            if (t->StartBegun && t->Values.Value[CM_VAL_PREOS_CLEANUP] != 2) {
                t->CarryOut.Carry.Cleaned = FALSE;
            }
        }
        return;
    }
    TbtU4GetCarry(&t->Cm.U4, &t->CarryOut.Carry);
    if (!t->CarryOut.Carry.Valid) {
        tbtZero(&t->CarryOut, sizeof(t->CarryOut));
        return;
    }
    t->CarryOut.Mark = RDCU_TBT_CARRY_MARK;
    t->CarryOut.Format = RDCU_TBT_CARRY_FORMAT;
    t->CarryOut.Bytes = sizeof(TBT_CARRY_IN);
    t->CarryOut.Ids = t->LiveIds;
    t->CarryOut.SubVendor = t->Start.Subsystem & 0xFFFFUL;
    t->CarryOut.WrittenMs = RdcuSvcClockMs();
}

/* Context: Work; may wait. */
static RDCU_STATUS tbtStartSoftware(RDCU_TBT *t)
{
    RDCU_STATUS status;
    LONG rc;

    t->Kind = RDCU_TBT_KIND_SOFTWARE;
    status = tbtActivate(t, TBT_RING_U4_DMA_BYTES);
    if (status != RDCU_OK) {
        return tbtStartFailed(t, status);
    }
    TbtU4DefaultConfig(&t->U4Config);
    /* Tier A's Approve gates the PCI Express tunnels alone (its two
       builds and the kids' gate, record 0064, section 5): the tunnel
       setting is folded into it. */
    t->U4Config.Approve = (BOOLEAN)(t->Values.Value[CM_VAL_APPROVE] != 0 &&
                                    t->PcieTunnel != 0);
    t->U4Config.Usb3Tunnel = (BOOLEAN)(t->Values.Value[CM_VAL_USB3_TUNNEL] != 0);
    t->U4Config.LaneBonding = (BOOLEAN)(t->Values.Value[CM_VAL_LANE_BONDING] != 0);
    t->U4Config.PreOsCleanup = t->Values.Value[CM_VAL_PREOS_CLEANUP];
    t->U4Config.AsmPcie7Credits = (BOOLEAN)(t->Values.AsmPcie7 != 0);
    t->U4Config.Usb4V2 = (BOOLEAN)(t->Values.Usb4V2 != 0);
    t->U4Config.Gen4LinkRecovery = (BOOLEAN)(t->Values.Gen4Elr != 0);
    t->U4Config.SleepEntry = (BOOLEAN)(t->Values.SleepEntry != 0);
    t->U4Config.Net = FALSE;
    t->U4Config.RingFlags = TbtHwRingFlags(t->Hw);
    t->U4Config.HostInterfaceCaps = t->Sel.Caps;
    t->U4Config.TbtHostRouter = t->Sel.Route == TBT_SW_ROUTE_TBT_HOST ?
                                t->Sel.TbtHostRouter : 0;
    /* The first poll is the next pass, the monitor armed before it. */
    t->U4Config.DeferFirstPoll = TRUE;
    t->Live.Usb4 = 1;
    TbtU4Init(&t->Cm.U4, &t->Ring, &t->Host, &t->U4Config);
    if (tbtCarryHolds(t)) {
        TbtU4SetCarry(&t->Cm.U4, &t->CarryIn.Carry);
    }
    rc = TbtU4Start(&t->Cm.U4, t->Block, t->BlockDev, t->BlockBytes);
    if (rc != TBT_OK) {
        if (!t->Cm.U4.Failed && !t->Ring.Running && !t->Ring.DmaMayRun &&
            tbtTransport(t)) {
            t->Kind = RDCU_TBT_KIND_NONE;
            return tbtInert(t, CM_INERT_RING_REFUSED);
        }
        t->Started.Reason = t->Cm.U4.InertReason;
        return tbtStartFailed(t, RDCU_E_FAILED);
    }
    t->Started.Kind = RDCU_TBT_KIND_SOFTWARE;
    t->Started.Ports = t->Cm.U4.PortCount;
    if (!tbtArm(t)) {
        return tbtStartFailed(t, RDCU_E_IO);
    }
    return RDCU_OK;
}

/* Context: Work; may wait. */
static RDCU_STATUS tbtStartFirmware(RDCU_TBT *t)
{
    RDCU_STATUS status;
    LONG rc;

    t->Kind = RDCU_TBT_KIND_FIRMWARE;
    if (t->PcieTunnel == 0) {
        /* The firmware builds the tunnels of the devices it approves:
           the host leaves them out by its grant (record 0064, section 5). */
        tbtLog(t, "set.pcie-tunnel.unused", 0);
    }
    status = tbtActivate(t, TBT_RING_DMA_BYTES);
    if (status != RDCU_OK) {
        return tbtStartFailed(t, status);
    }
    TbtIcmInit(&t->Cm.Icm, t->Hw->Icm, &t->Ring, &t->Host,
               TbtHwRingFlags(t->Hw));
    TbtIcmSetApprovePolicy(&t->Cm.Icm,
                           (BOOLEAN)(t->Values.Value[CM_VAL_APPROVE] != 0));
    TbtIcmSetTimeouts(&t->Cm.Icm, t->Values.Value[CM_VAL_CMD_TIMEOUT_MS],
                      t->Values.Value[CM_VAL_APPROVE_TIMEOUT_MS]);
    TbtIcmSetReadVersion(&t->Cm.Icm, TRUE);
    TbtIcmSetNetConfig(&t->Cm.Icm, FALSE, 0);
    rc = TbtIcmStart(&t->Cm.Icm, t->Block, t->BlockDev, t->BlockBytes);
    if (rc != TBT_OK) {
        if (!t->Cm.Icm.Failed && !t->Ring.Running && !t->Ring.DmaMayRun &&
            tbtTransport(t)) {
            t->Kind = RDCU_TBT_KIND_NONE;
            return tbtInert(t, CM_INERT_RING_REFUSED);
        }
        return tbtStartFailed(t, RDCU_E_FAILED);
    }
    t->Started.Kind = RDCU_TBT_KIND_FIRMWARE;
    if (!tbtArm(t)) {
        TbtIcmUnbind(&t->Cm.Icm);
        t->Cm.Icm.Failed = TRUE;
        return tbtStartFailed(t, RDCU_E_IO);
    }
    return RDCU_OK;
}

/* Context: Work; may wait. */
static RDCU_STATUS tbtStartPass(RDCU_TBT *t)
{
    RDCU_STATUS status;
    ULONG mode;
    ULONG why;
    BOOLEAN ready;

    t->StartBegun = 1;
    tbtTakeValues(t);
    tbtAccessors(t);
    CmLiveInit(&t->Live, 0, t->Values.Value[CM_VAL_POLL_IDLE_MS]);
    t->AccessClass = CM_ACCESS_ORDINARY;
    if (tbtGone(t)) {
        return tbtStartFailed(t, RDCU_E_GONE);
    }
    mode = t->Values.Value[CM_VAL_MODE];
    if (mode == CM_MODE_OFF) {
        return tbtInert(t, CM_INERT_MODE_OFF);
    }
    /* What a recovery finds the same function by. */
    t->LiveIds = tbtCfgRead(t, 0x00);
    t->LiveBar0 = tbtCfgRead(t, 0x10);
    t->LiveBar0Hi = (t->LiveBar0 & 0x6UL) == 0x4UL ? tbtCfgRead(t, 0x14) : 0;
    if (t->LiveIds != ((t->Start.Id.Device << 16) | (t->Start.Id.Vendor & 0xFFFFUL)) ||
        t->LiveBar0 == 0xFFFFFFFFUL) {
        return tbtStartFailed(t, RDCU_E_IO);
    }
    t->Hw = TbtHwMatch(t->Start.Id.Vendor, t->Start.Id.Device,
                       t->Start.Id.Class, (BOOLEAN)(mode == CM_MODE_FORCE_ICM));
    why = CmStartDecision(mode, tbtProfileOf(t->Hw),
                          t->Start.Id.Vendor == TBT_HW_VENDOR_INTEL ? 1UL : 0UL,
                          CM_PROFILES_BUILT);
    if (why != CM_INERT_NONE) {
        return tbtInert(t, why);
    }
    ready = tbtPlatformInit(t);
    TbtHwSelect(t->Hw, &t->Host, ready, t->Start.Subsystem,
                (BOOLEAN)(mode == CM_MODE_FORCE_SW), &t->Sel);
    if (tbtGone(t)) {
        return tbtStartFailed(t, RDCU_E_GONE);
    }
    t->Started.Reason = t->Sel.Reason;
    switch (t->Sel.Outcome) {
    case TBT_SEL_SOFTWARE:
        if (mode == CM_MODE_FORCE_ICM) {
            return tbtInert(t, CM_INERT_FORCE_ICM_REFUSED);
        }
        status = tbtStartSoftware(t);
        break;
    case TBT_SEL_ICM:
        status = tbtStartFirmware(t);
        break;
    case TBT_SEL_SAFE_MODE:
        return tbtInert(t, CM_INERT_SAFE_MODE);
    default:
        return tbtInert(t, CM_INERT_SELECTION);
    }
    if (status == RDCU_OK && t->Phase == TBT_PH_NEW) {
        if (tbtGone(t)) {
            return tbtStartFailed(t, RDCU_E_GONE);
        }
        t->Phase = TBT_PH_RUN;
        t->PollMs = RdcuSvcClockMs();
    }
    return status;
}

/* ---------------------------------------------------------------------- */
/* A lost host interface                                                  */
/* ---------------------------------------------------------------------- */

/* Context: Work; never waits. */
static VOID tbtOweResync(RDCU_TBT *t, ULONG flags)
{
    t->ResyncOwed = 1;
    t->ResyncFlags = flags;
    t->Drained = 0;
}

/* The firmware client: every entry leaves as unavailable, with a RESYNC of
   its own (TbtIcmLost). The software one: contained, its queue retired, and
   the RESYNC is the adapter's. No register is touched.
   Context: Work; never waits. */
static VOID tbtLost(RDCU_TBT *t)
{
    if (t->Kind == RDCU_TBT_KIND_FIRMWARE) {
        TbtIcmLost(&t->Cm.Icm);
        return;
    }
    if (t->Kind != RDCU_TBT_KIND_SOFTWARE) {
        return;
    }
    if (!t->Cm.U4.Contained) {
        TbtU4Contain(&t->Cm.U4);
        tbtOweResync(t, RDCU_TBT_ACTF_UNAVAILABLE);
    }
    CmLiveContain(&t->Live, RdcuSvcClockMs());
}

/* A stop, a power ask or the cancel word waiting: a recovery is not begun
   and not committed over one.
   Context: Work; never waits. */
static BOOLEAN tbtStopWaiting(RDCU_TBT *t)
{
    return (BOOLEAN)(t->StopWord != 0 || t->AskWord != 0 ||
                     RdcuSvcWaitCancelled(t->HostHandle) != RDCU_CANCEL_NONE);
}

/* The function still the one the start found, its BAR where it was. The
   Command register as read is left in *cmd.
   Context: Work; may wait. */
static ULONG tbtProbeHeader(RDCU_TBT *t, PULONG cmd)
{
    ULONG ids;
    ULONG bar;
    ULONG hi;

    ids = tbtCfgRead(t, 0x00);
    bar = tbtCfgRead(t, 0x10);
    hi = (t->LiveBar0 & 0x6UL) == 0x4UL ? tbtCfgRead(t, 0x14) : 0;
    *cmd = tbtCfgRead(t, TBT_PCI_COMMAND);
    if (ids == 0xFFFFFFFFUL) {
        return CM_LIVE_PROBE_ONES;
    }
    if (ids != t->LiveIds || *cmd == 0xFFFFFFFFUL) {
        return CM_LIVE_PROBE_OTHER;
    }
    if (bar == 0 || bar == 0xFFFFFFFFUL ||
        (bar & ~0xFUL) != (t->LiveBar0 & ~0xFUL) || hi != t->LiveBar0Hi) {
        return CM_LIVE_PROBE_BAR;
    }
    return CM_LIVE_PROBE_OK;
}

/* The firmware client's precondition and recovery (cm_live.h).
   Context: Work; may wait. */
static BOOLEAN tbtIcmValidate(RDCU_TBT *t)
{
    TBT_HW_SELECTION sel;
    ULONG cmd;

    if (tbtProbeHeader(t, &cmd) != CM_LIVE_PROBE_OK ||
        (cmd & TBT_PCI_MEMORY) == 0) {
        return FALSE;
    }
    t->LiveNeedBm = (cmd & TBT_PCI_BUS_MASTER) == 0 ? 1UL : 0UL;
    if (tbtReadAs(t, CM_ACCESS_PROBE, TBT_HI_CAPS) == 0xFFFFFFFFUL) {
        return FALSE;
    }
    t->AccessClass = CM_ACCESS_PROBE;
    if (!t->Live.Full && !TbtRingIntact(&t->Ring)) {
        t->AccessClass = CM_ACCESS_ORDINARY;
        return FALSE;
    }
    TbtHwSelect(t->Hw, &t->Host, TRUE, t->Start.Subsystem, FALSE, &sel);
    t->AccessClass = CM_ACCESS_ORDINARY;
    return (BOOLEAN)(sel.Outcome == TBT_SEL_ICM);
}

/* Context: Work; may wait. */
static VOID tbtIcmRecover(RDCU_TBT *t, BOOLEAN full)
{
    ULONG episode;
    ULONG v;
    LONG rc;

    episode = CmLiveEpisode(&t->Live);
    CmLiveTransition(&t->Live, TRUE);
    t->AccessClass = CM_ACCESS_RECOVERY;
    t->RecOnes = 0;
    rc = TBT_E_STATE;
    if (!t->LiveNeedBm || tbtBusMaster(t, TRUE)) {
        rc = TbtIcmRecover(&t->Cm.Icm, full);
    }
    t->AccessClass = CM_ACCESS_ORDINARY;
    CmLiveTransition(&t->Live, FALSE);
    v = tbtReadAs(t, CM_ACCESS_PROBE, TBT_SIZE_OFFSET);
    if (CmLiveRecovered(&t->Live, episode, (BOOLEAN)(rc == TBT_OK), v,
                        RdcuSvcClockMs())) {
        t->Counters.Recovered++;
        tbtLog(t, "live.recovered", episode);
        return;
    }
    t->Counters.RecoverRefused++;
    (VOID)CmLiveReconcileOwed(&t->Live);
    tbtLost(t);
    tbtLog(t, "live.recover-failed", (ULONG)(-rc));
}

/* Context: Work; may wait. */
static VOID tbtLiveActions(RDCU_TBT *t, ULONG act)
{
    ULONG more;

    if (act & CM_LIVE_ACT_LOG) {
        tbtLog(t, "live.state", (CmLiveEpisode(&t->Live) << 8) | t->Live.State);
    }
    if (act & CM_LIVE_ACT_CONTAIN) {
        tbtLost(t);
        return;
    }
    if (act & CM_LIVE_ACT_RECONCILE) {
        /* Told first: a recovery retires what is queued, and the host drains
           only after this call returns. The next sample asks for the
           validation again. */
        tbtLost(t);
        return;
    }
    if (act & CM_LIVE_ACT_VALIDATE) {
        more = CmLiveValidated(&t->Live, tbtIcmValidate(t));
        if (more & CM_LIVE_ACT_LOG) {
            tbtLog(t, "live.state", (CmLiveEpisode(&t->Live) << 8) | t->Live.State);
        }
        if (more & CM_LIVE_ACT_RECONCILE) {
            tbtLost(t);
        }
        if (more & (CM_LIVE_ACT_RECOVER_LIGHT | CM_LIVE_ACT_RECOVER_FULL)) {
            tbtIcmRecover(t, (BOOLEAN)((more & CM_LIVE_ACT_RECOVER_FULL) != 0));
        }
    }
}

/* The software connection manager's preparation, under the PREPARE class:
   decoding and Bus Master back, the platform's step, the selection again on
   reads with its outcome unchanged.
   Context: Work; may wait. */
static BOOLEAN tbtU4Prepare(RDCU_TBT *t, ULONG cmd)
{
    TBT_HW_SELECTION sel;
    ULONG v;
    ULONG both;

    both = TBT_PCI_MEMORY | TBT_PCI_BUS_MASTER;
    t->AccessClass = CM_ACCESS_PREPARE;
    if ((cmd & both) != both) {
        if (!tbtCfgPut(t, TBT_PCI_COMMAND, (cmd & 0xFFFFUL) | both, 2)) {
            t->AccessClass = CM_ACCESS_ORDINARY;
            return FALSE;
        }
        if ((cmd & TBT_PCI_BUS_MASTER) == 0) {
            t->BusMasterSetHere = 1;
        }
        v = tbtCfgRead(t, TBT_PCI_COMMAND);
        if (v == 0xFFFFFFFFUL || (v & both) != both) {
            t->AccessClass = CM_ACCESS_ORDINARY;
            return FALSE;
        }
    }
    if (!tbtPlatformInit(t)) {
        t->AccessClass = CM_ACCESS_ORDINARY;
        return FALSE;
    }
    t->AccessClass = CM_ACCESS_PROBE;
    TbtHwSelect(t->Hw, &t->Host, TRUE, t->Start.Subsystem, t->Sel.Forced, &sel);
    v = tbtReadAs(t, CM_ACCESS_PROBE, TBT_SIZE_OFFSET);
    t->AccessClass = CM_ACCESS_ORDINARY;
    if (sel.Caps == 0xFFFFFFFFUL || v == 0xFFFFFFFFUL) {
        t->RecOnes = 1;
        return FALSE;
    }
    return (BOOLEAN)(sel.Outcome == TBT_SEL_SOFTWARE &&
                     TBT_HI_CAPS_VERSION(sel.Caps) == TBT_HI_CAPS_VERSION(t->Sel.Caps));
}

/* The commit's rest: the ports whose tunnel the recovery took down barred
   until the host has drained the RESYNC.
   Context: Work; never waits. */
static VOID tbtU4Committed(RDCU_TBT *t)
{
    ULONG i;

    TbtU4RecoverCommit(&t->Cm.U4);
    t->Barred = 0;
    for (i = 1; i <= t->Cm.U4.PortCount && i <= TBT_U4_MAX_PORTS; i++) {
        if (TbtU4TakeDebt(&t->Cm.U4, i)) {
            TbtU4SetBarred(&t->Cm.U4, i, TRUE);
            t->Barred |= 1UL << (i - 1);
        }
    }
    tbtOweResync(t, RDCU_TBT_ACTF_RECOVERED);
    t->Phase = TBT_PH_RUN;
    t->PollMs = RdcuSvcClockMs();
    t->Counters.Recovered++;
    tbtLog(t, "u4.recovered", CmLiveEpisode(&t->Live));
}

/* Context: Work; may wait. */
static VOID tbtU4RecoverPass(RDCU_TBT *t)
{
    ULONG episode;
    ULONG sample;
    LONG rc;
    BOOLEAN final;
    BOOLEAN ones;

    episode = CmLiveEpisode(&t->Live);
    final = FALSE;
    ones = FALSE;
    rc = TBT_E_STOPPED;
    t->AccessClass = CM_ACCESS_RECOVERY;
    if (!tbtStopWaiting(t)) {
        rc = TbtU4Recover(&t->Cm.U4, &final);
    }
    sample = tbtReadAs(t, CM_ACCESS_PROBE, TBT_SIZE_OFFSET);
    if (rc == TBT_OK && t->RecOnes) {
        rc = TBT_E_HW;
    }
    if (rc == TBT_OK && sample != TBT_U4_RX_SIZE) {
        rc = TBT_E_HW;
    }
    if (rc == TBT_OK && tbtStopWaiting(t)) {
        rc = TBT_E_STOPPED;
    }
    if (rc == TBT_OK &&
        CmLiveU4Recovered(&t->Live, episode, TRUE, FALSE, FALSE, sample,
                          RdcuSvcClockMs())) {
        t->AccessClass = CM_ACCESS_ORDINARY;
        tbtU4Committed(t);
        return;
    }
    if (!final) {
        /* A stop or a power ask waiting asks no second outage of the next
           attempt. */
        ones = (BOOLEAN)(t->RecOnes || sample == 0xFFFFFFFFUL || tbtStopWaiting(t));
    }
    /* Before the gate falls back to contained, which would refuse the ring
       stop it makes; a second call finds nothing to do. */
    TbtU4RecoverFail(&t->Cm.U4);
    t->AccessClass = CM_ACCESS_ORDINARY;
    (VOID)CmLiveU4Recovered(&t->Live, episode, FALSE, final, ones, sample,
                            RdcuSvcClockMs());
    t->Counters.RecoverRefused++;
    tbtLog(t, "u4.recover-failed", (ULONG)(-rc));
    if (final) {
        /* Contained for good: read as gone (record 0051, section 5.4). */
        RdcuSvcWaitCancel(t->HostHandle, RDCU_CANCEL_GONE);
        (VOID)tbtGone(t);
    }
}

/* Context: Work; may wait. */
static VOID tbtU4Probe(RDCU_TBT *t, ULONG now)
{
    ULONG act;
    ULONG cmd;
    BOOLEAN ok;

    act = CmLiveProbe(&t->Live, now, tbtProbeHeader(t, &cmd));
    if (act & CM_LIVE_ACT_SNAPSHOT) {
        TbtU4Snapshot(&t->Cm.U4);
    }
    if (act & CM_LIVE_ACT_LOG) {
        tbtLog(t, "live.state", (CmLiveEpisode(&t->Live) << 8) | t->Live.State);
    }
    if ((act & CM_LIVE_ACT_PREPARE) == 0) {
        return;
    }
    t->RecOnes = 0;
    ok = tbtU4Prepare(t, cmd);
    if (t->RecOnes) {
        ok = FALSE;
    }
    if (tbtStopWaiting(t)) {
        ok = FALSE;
        t->RecOnes = 1;
    }
    act = CmLivePrepared(&t->Live, ok, (BOOLEAN)(t->RecOnes != 0));
    if (act & CM_LIVE_ACT_RECOVER_FULL) {
        tbtU4RecoverPass(t);
    } else {
        t->Counters.RecoverRefused++;
    }
}

/* ---------------------------------------------------------------------- */
/* The passes                                                             */
/* ---------------------------------------------------------------------- */

/* Context: Work; may wait. */
static VOID tbtPollPass(RDCU_TBT *t, ULONG now)
{
    ULONG v;
    ULONG i;

    if (t->Barred != 0 && t->Drained && !t->ResyncOwed) {
        for (i = 1; i <= TBT_U4_MAX_PORTS; i++) {
            if (t->Barred & (1UL << (i - 1))) {
                TbtU4SetBarred(&t->Cm.U4, i, FALSE);
            }
        }
        t->Barred = 0;
    }
    if (CmLiveDue(&t->Live, now)) {
        t->Counters.Samples++;
        if (t->Live.State == CM_LIVE_CONTAINED) {
            tbtU4Probe(t, now);
        } else {
            v = tbtReadAs(t, CM_ACCESS_PROBE, TBT_SIZE_OFFSET);
            tbtLiveActions(t, CmLiveSample(&t->Live, now, v));
        }
    }
    if (!tbtTransport(t) || (LONG)(RdcuSvcClockMs() - t->PollMs) < 0) {
        return;
    }
    t->Counters.Polls++;
    if (t->Kind == RDCU_TBT_KIND_SOFTWARE) {
        TbtU4Poll(&t->Cm.U4);
    } else {
        TbtIcmPoll(&t->Cm.Icm);
    }
    t->PollMs = RdcuSvcClockMs() + t->Values.Value[CM_VAL_POLL_IDLE_MS];
}

/* Context: Work; may wait. */
static RDCU_STATUS tbtSuspendPass(RDCU_TBT *t)
{
    BOOLEAN access;

    access = tbtTransport(t);
    if (t->Phase == TBT_PH_RUN) {
        /* A monitored instance stops being sampled; one the gate closed
           stays closed, so that nothing of it touches the interface. */
        if (access) {
            CmLiveDisarm(&t->Live);
        }
        if (t->Kind == RDCU_TBT_KIND_SOFTWARE) {
            TbtU4Suspend(&t->Cm.U4);
        } else {
            TbtIcmSuspend(&t->Cm.Icm);
            if (access && (t->Hw->Flags & TBT_HW_ICL_POWER) != 0) {
                (VOID)TbtHwPlatformSuspend(t->Hw, &t->Cfg, &t->Host, TRUE, FALSE);
            }
        }
        t->Phase = TBT_PH_SUSPENDED;
    }
    return tbtGone(t) ? RDCU_E_GONE : RDCU_OK;
}

/* A resume that leaves no connection manager running. A software one whose
   host interface was lost stays contained and probed (RUN); any other ends
   FAILED.
   Context: Work; never waits. */
static RDCU_STATUS tbtResumeFailed(RDCU_TBT *t, BOOLEAN lost)
{
    t->Phase = TBT_PH_FAILED;
    if (lost) {
        tbtLost(t);
        if (t->Kind == RDCU_TBT_KIND_SOFTWARE && !tbtGone(t)) {
            t->Phase = TBT_PH_RUN;
        }
    }
    tbtLog(t, "resume.failed", lost ? 1UL : 0UL);
    return tbtGone(t) ? RDCU_E_GONE : RDCU_E_FAILED;
}

/* Context: Work; may wait. */
static RDCU_STATUS tbtResumePass(RDCU_TBT *t)
{
    LONG rc;

    if (t->Kind == RDCU_TBT_KIND_SOFTWARE && !tbtGone(t) &&
        t->Live.State == CM_LIVE_CONTAINED) {
        /* Contained across the sleep: nothing written, probed at once. */
        if (CmLiveU4Wake(&t->Live) & CM_LIVE_ACT_SNAPSHOT) {
            TbtU4Snapshot(&t->Cm.U4);
        }
        return tbtResumeFailed(t, TRUE);
    }
    if (!tbtTransport(t)) {
        return tbtResumeFailed(t, TRUE);
    }
    if (!tbtPlatformInit(t) || !tbtBusMaster(t, TRUE)) {
        /* No ring was restarted. */
        return tbtResumeFailed(t, FALSE);
    }
    if (t->Kind == RDCU_TBT_KIND_SOFTWARE) {
        rc = TbtU4Resume(&t->Cm.U4);
        if (!tbtTransport(t) ||
            tbtReadAs(t, CM_ACCESS_PROBE, TBT_SIZE_OFFSET) != TBT_U4_RX_SIZE) {
            return tbtResumeFailed(t, TRUE);
        }
        if (rc != TBT_OK && (rc != TBT_E_STATE || t->Cm.U4.Failed)) {
            return tbtResumeFailed(t, FALSE);
        }
    } else {
        rc = TbtIcmResume(&t->Cm.Icm);
        if (rc != TBT_OK) {
            return tbtResumeFailed(t, FALSE);
        }
    }
    if (!tbtArm(t)) {
        if (t->Kind == RDCU_TBT_KIND_FIRMWARE) {
            TbtIcmUnbind(&t->Cm.Icm);
            t->Cm.Icm.Failed = TRUE;
        }
        return tbtResumeFailed(t, TRUE);
    }
    t->Phase = TBT_PH_RUN;
    t->PollMs = RdcuSvcClockMs();
    return rc == TBT_E_STATE ? RDCU_E_BUSY : RDCU_OK;
}

/* Whether force power this instance set may be given back: never with a
   router connected, or with anything unknown about a port (tbt_hw.h,
   TbtHwPlatformShutdown). Read before the rings stop.
   Context: Work; may wait. */
static BOOLEAN tbtMayClearPower(RDCU_TBT *t)
{
    const TBT_U4_PORT *p;
    ULONG i;

    if (t->Kind == RDCU_TBT_KIND_FIRMWARE) {
        return TRUE;
    }
    if (t->Phase != TBT_PH_RUN || t->Cm.U4.Failed || t->Cm.U4.Suspended ||
        t->Power.FwReadyFailed || t->Cm.U4.PortCount == 0 ||
        !TbtU4AllPortsDisconnected(&t->Cm.U4) ||
        TbtU4AnyRouterConnected(&t->Cm.U4)) {
        return FALSE;
    }
    for (i = 1; i <= t->Cm.U4.PortCount; i++) {
        p = TbtU4Port(&t->Cm.U4, i);
        if (p == NULL || p->State != TBT_U4_EMPTY || p->Dev.Present ||
            p->CheckPending || p->UnplugPending || p->HostResidual ||
            p->AsFoundOwed) {
            return FALSE;
        }
    }
    return TRUE;
}

/* Context: Work; may wait. */
static RDCU_STATUS tbtStopPass(RDCU_TBT *t)
{
    RDCU_STATUS status;
    BOOLEAN mayClear;
    BOOLEAN access;

    status = RDCU_OK;
    mayClear = FALSE;
    /* Suspended, the rings were stopped and the function may be out of D0. */
    access = (BOOLEAN)(t->Kind != RDCU_TBT_KIND_NONE &&
                       t->Phase != TBT_PH_SUSPENDED && tbtTransport(t));
    if (t->Kind == RDCU_TBT_KIND_SOFTWARE && t->Cm.U4.Ring != NULL) {
        if (access && !t->Cm.U4.Contained) {
            if (t->Power.ForcePowerSetHere) {
                mayClear = tbtMayClearPower(t);
            }
            TbtU4Stop(&t->Cm.U4);
        } else if (t->Phase != TBT_PH_SUSPENDED) {
            access = FALSE;
            TbtU4Contain(&t->Cm.U4);
            TbtU4Stop(&t->Cm.U4);
        }
    } else if (t->Kind == RDCU_TBT_KIND_FIRMWARE && t->Cm.Icm.Ring != NULL) {
        if (access) {
            mayClear = TRUE;
            TbtIcmUnbind(&t->Cm.Icm);
        }
    }
    tbtCarryOut(t);
    if (t->Block != RDCU_NULL) {
        if (t->Ring.DmaMayRun) {
            RdcuSvcDmaKeep(t->HostHandle);
            status = RDCU_E_KEPT;
            tbtLog(t, "stop.kept", 1);
        } else {
            RdcuSvcDmaFree(t->HostHandle, t->Block, t->BlockBytes);
        }
        t->Block = RDCU_NULL;
    }
    if (access && tbtTransport(t)) {
        if (status == RDCU_OK) {
            (VOID)tbtBusMaster(t, FALSE);
        }
        (VOID)TbtHwPlatformShutdown(t->Hw, &t->Cfg, &t->Power, mayClear);
    }
    CmLiveDisarm(&t->Live);
    t->Barred = 0;
    t->Phase = TBT_PH_STOPPED;
    return status;
}

/* Context: Work; never waits. */
static VOID tbtEndAsk(RDCU_TBT *t, ULONG kind, RDCU_STATUS status)
{
    t->End.Kind = kind;
    t->End.Status = status;
    t->End.Ready = 1;
}

/* ---------------------------------------------------------------------- */
/* The entries                                                            */
/* ---------------------------------------------------------------------- */

/* Context: Work; never waits. */
RDCU_STATUS RdcuTbtCreate(RDCU_HOST *host, RDCU_TBT **tbt,
                          RDCU_TBT_NEEDS *needs)
{
    RDCU_TBT *t;

    *tbt = RDCU_NULL;
    needs->WorkStackBytes = TBT_WORK_STACK_BYTES;
    needs->LongestRunUs = TBT_LONGEST_RUN_US;
    needs->StoppingRunUs = TBT_STOPPING_RUN_US;
    t = (RDCU_TBT *)RdcuSvcMemAlloc(sizeof(*t));
    if (t == RDCU_NULL) {
        return RDCU_E_NOMEM;
    }
    tbtZero(t, sizeof(*t));
    t->HostHandle = host;
    CmLiveInit(&t->Live, 0, 0);
    *tbt = t;
    return RDCU_OK;
}

/* Whether the state takes `kind` now. Phase is the work entry's; the host
   asks only after the last end was read, so it does not move under this.
   Context: Work, deferred; never waits. */
static BOOLEAN tbtAskAllowed(const RDCU_TBT *t, ULONG kind,
                             const RDCU_TBT_START *start)
{
    ULONG i;

    switch (kind) {
    case RDCU_TBT_ASK_START:
        if (t->Phase != TBT_PH_NEW || start == RDCU_NULL ||
            (start->Version >> 16) != RDCU_CONTRACT_MAJOR ||
            (start->Version & 0xFFFFUL) < 7UL ||
            start->Size != sizeof(RDCU_TBT_START) ||
            start->Bar0.Kind != RDCU_WINDOW_MEMORY ||
            start->Bar0.Base == RDCU_NULL || start->Bar0.Length < 4 ||
            start->Settings == RDCU_NULL ||
            start->SettingCount < RDCU_TBT_SET_COUNT ||
            start->SettingsVersion < RDCU_TBT_SET_TABLE_VERSION ||
            start->ClockResolutionMs == 0 || start->ClockResolutionMs > 16UL) {
            return FALSE;
        }
        for (i = 0; i < RDCU_TBT_SET_COUNT; i++) {
            if (start->Settings[i].Id != i) {
                return FALSE;
            }
        }
        return TRUE;
    case RDCU_TBT_ASK_SUSPEND:
        return (BOOLEAN)(t->Phase == TBT_PH_RUN || t->Phase == TBT_PH_INERT ||
                         t->Phase == TBT_PH_FAILED);
    case RDCU_TBT_ASK_RESUME:
        return (BOOLEAN)(t->Phase == TBT_PH_SUSPENDED ||
                         t->Phase == TBT_PH_INERT || t->Phase == TBT_PH_FAILED);
    default:
        return FALSE;
    }
}

/* Context: Work, deferred; beside a running or parked RdcuTbtWork too; never waits. */
RDCU_STATUS RdcuTbtAsk(RDCU_TBT *tbt, RDCU_U32 kind,
                       const RDCU_TBT_START *start)
{
    ULONG i;

    if (kind == RDCU_TBT_ASK_STOP) {
        tbt->Asked = 1;
        (VOID)RdcuSvcAtomicXchg(&tbt->StopWord, 1);
        RdcuSvcWakeWork(tbt->HostHandle);
        return RDCU_OK;
    }
    if (tbt->StopWord != 0 || tbt->Phase == TBT_PH_STOPPED) {
        return RDCU_E_CANCELLED;
    }
    if (!tbtAskAllowed(tbt, kind, start)) {
        return RDCU_E_PARAM;
    }
    if (kind == RDCU_TBT_ASK_START) {
        tbt->Start = *start;
        for (i = 0; i < RDCU_TBT_SET_COUNT; i++) {
            tbt->Settings[i] = start->Settings[i];
        }
        tbt->Start.Settings = tbt->Settings;
        tbtZero(&tbt->CarryIn, sizeof(tbt->CarryIn));
        if (start->Carry != RDCU_NULL) {
            tbtCopy(&tbt->CarryIn, start->Carry, sizeof(tbt->CarryIn));
        }
        tbt->Start.Carry = RDCU_NULL;
    }
    tbt->Asked = 1;
    /* The exchange orders the copy above before the publication. A stop
       that comes between the read above and this point is found by the work
       entry, which this wakes whether or not one did. */
    if (RdcuSvcAtomicXchg(&tbt->AskWord, kind) != 0) {
        tbt->Counters.AskOverwritten++;
        tbtLog(tbt, "ask.overwritten", kind);
    }
    RdcuSvcWakeWork(tbt->HostHandle);
    return RDCU_OK;
}

/* When the host should call again, nothing asked.
   Context: Work; never waits. */
static ULONG tbtNextDue(RDCU_TBT *t, ULONG now)
{
    ULONG due;
    ULONG wait;

    if (t->Phase != TBT_PH_RUN) {
        return now + TBT_NOTHING_MS;
    }
    wait = CmLiveWaitMs(&t->Live);
    due = now + (wait != 0 ? wait : TBT_NOTHING_MS);
    if (wait != 0 && t->Live.HaveLast) {
        due = t->Live.LastMs + wait;
    }
    if (CmLiveTransport(&t->Live) && (LONG)(t->PollMs - due) < 0) {
        due = t->PollMs;
    }
    return (LONG)(due - now) < 0 ? now : due;
}

/* Context: Work; may wait, and parks on a host with no thread. */
RDCU_U32 RdcuTbtWork(RDCU_TBT *tbt, RDCU_U32 *not_before)
{
    RDCU_U32 cancel;
    RDCU_U32 stop;
    RDCU_U32 kind;
    RDCU_U32 result;

    if (tbt->InEntry) {
        tbt->Counters.Reentries++;
        *not_before = RdcuSvcClockMs() + TBT_NOTHING_MS;
        return RDCU_WORK_IDLE;
    }
    tbt->InEntry = 1;
    result = RDCU_WORK_IDLE;
    /* The claim (record 0051, section 5.2.1): the stop's word read, then the
       ask taken by the exchange. An ask taken with the stop clear is begun,
       whatever is published from here on. */
    cancel = RdcuSvcWaitCancelled(tbt->HostHandle);
    stop = tbt->StopWord;
    kind = RdcuSvcAtomicXchg(&tbt->AskWord, 0);
    if (stop != 0 || cancel == RDCU_CANCEL_STOPPING ||
        tbt->Phase == TBT_PH_STOPPED) {
        if (kind != 0) {
            tbtEndAsk(tbt, kind, RDCU_E_CANCELLED);
            tbt->Counters.Replaced++;
            result = RDCU_WORK_PASS_DONE;
        }
        if (tbt->Phase != TBT_PH_STOPPED) {
            tbt->StopEnd.Status = tbtStopPass(tbt);
            tbt->StopEnd.Kind = RDCU_TBT_ASK_STOP;
            tbt->StopEnd.Ready = 1;
            result = RDCU_WORK_PASS_DONE;
        }
    } else if (kind != 0) {
        switch (kind) {
        case RDCU_TBT_ASK_START:
            tbtEndAsk(tbt, kind, tbtStartPass(tbt));
            break;
        case RDCU_TBT_ASK_SUSPEND:
            tbtEndAsk(tbt, kind, tbtSuspendPass(tbt));
            break;
        default:
            tbtEndAsk(tbt, kind, tbt->Phase == TBT_PH_SUSPENDED ?
                      tbtResumePass(tbt) :
                      (tbt->Phase == TBT_PH_FAILED ? RDCU_E_FAILED : RDCU_OK));
            break;
        }
        result = RDCU_WORK_PASS_DONE;
    } else if (tbt->Phase == TBT_PH_RUN) {
        if (tbtGone(tbt)) {
            if (!tbt->GoneDone) {
                tbt->GoneDone = 1;
                tbtLost(tbt);
            }
        } else {
            tbtPollPass(tbt, RdcuSvcClockMs());
        }
    }
    *not_before = tbtNextDue(tbt, RdcuSvcClockMs());
    tbt->InEntry = 0;
    return result;
}

/* Context: Work; never waits. */
RDCU_BOOL RdcuTbtEnded(RDCU_TBT *tbt, RDCU_U32 kind, RDCU_STATUS *status,
                       RDCU_TBT_STARTED *started)
{
    TBT_END *e;

    if (tbt->InEntry) {
        tbt->Counters.Reentries++;
        return RDCU_FALSE;
    }
    e = kind == RDCU_TBT_ASK_STOP ? &tbt->StopEnd : &tbt->End;
    if (!e->Ready || e->Kind != kind) {
        return RDCU_FALSE;
    }
    *status = e->Status;
    if (kind == RDCU_TBT_ASK_START && started != RDCU_NULL) {
        *started = tbt->Started;
    }
    e->Ready = 0;
    return RDCU_TRUE;
}

/* Context: Work; never waits. */
RDCU_BOOL RdcuTbtNextAction(RDCU_TBT *tbt, RDCU_TBT_ACTION *action)
{
    TBT_U4_ACTION u;
    TBT_ICM_ACTION a;

    if (tbt->InEntry) {
        tbt->Counters.Reentries++;
        return RDCU_FALSE;
    }
    tbtZero(action, sizeof(*action));
    if (tbt->Kind == RDCU_TBT_KIND_SOFTWARE && TbtU4NextAction(&tbt->Cm.U4, &u)) {
        action->Kind = u.Kind == TBT_U4_ACT_TUNNEL_UP ? RDCU_TBT_ACT_UP :
                       u.Kind == TBT_U4_ACT_TUNNEL_DOWN ? RDCU_TBT_ACT_DOWN :
                       u.Kind == TBT_U4_ACT_DEEP_REMOVED ? RDCU_TBT_ACT_DEEP :
                       RDCU_TBT_ACT_RESYNC;
        action->Port = u.Port;
        action->Kid = u.Kid;
        action->Generation = u.Generation;
        action->PcieDown = u.PcieDown;
        action->MapValid = u.MapValid ? RDCU_TRUE : RDCU_FALSE;
        action->MapRid = u.MapRid;
        return RDCU_TRUE;
    }
    if (tbt->Kind == RDCU_TBT_KIND_FIRMWARE && TbtIcmNextAction(&tbt->Cm.Icm, &a)) {
        action->Kind = a.Kind == TBT_ICM_ACT_TUNNEL_UP ? RDCU_TBT_ACT_UP :
                       a.Kind == TBT_ICM_ACT_TUNNEL_DOWN ? RDCU_TBT_ACT_DOWN :
                       RDCU_TBT_ACT_RESYNC;
        if (a.Why == TBT_ICM_WHY_UNAVAILABLE) {
            action->Flags = RDCU_TBT_ACTF_UNAVAILABLE;
        }
        action->Port = a.Link;
        action->Generation = a.Serial;
        action->Depth = a.Depth;
        return RDCU_TRUE;
    }
    if (tbt->ResyncOwed) {
        action->Kind = RDCU_TBT_ACT_RESYNC;
        action->Flags = tbt->ResyncFlags;
        tbt->ResyncOwed = 0;
        return RDCU_TRUE;
    }
    tbt->Drained = 1;
    return RDCU_FALSE;
}

/* Context: Work; never waits. */
RDCU_STATUS RdcuTbtCarry(RDCU_TBT *tbt, RDCU_TBT_CARRY *carry)
{
    tbtZero(carry, sizeof(*carry));
    if (tbt->InEntry) {
        tbt->Counters.Reentries++;
        return RDCU_E_BUSY;
    }
    if (tbt->Phase != TBT_PH_STOPPED) {
        return RDCU_E_BUSY;
    }
    if (!tbt->StartBegun) {
        /* A start a stop replaced, perhaps after the stop's pass. */
        tbtCarryOut(tbt);
    }
    tbtCopy(carry, &tbt->CarryOut, sizeof(tbt->CarryOut));
    return RDCU_OK;
}

/* Context: Work, between RdcuTbtWork's calls; never waits; calls no
   service (rdcutbt.h). */
RDCU_STATUS RdcuTbtView(RDCU_TBT *tbt, void *buffer, RDCU_SIZE max,
                        RDCU_SIZE *bytes)
{
    TBT_VIEW_IN in;

    if (bytes == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    *bytes = 0;
    if (buffer == RDCU_NULL || max < sizeof(RDCU_TBT_VIEW_HEAD)) {
        return RDCU_E_PARAM;
    }
    if (tbt->InEntry) {
        tbt->Counters.Reentries++;
        return RDCU_E_BUSY;
    }
    /* No kind before a start was asked and ran: a stop asked first leaves
       the phase stopped with no start behind it. */
    in.Kind = (tbt->Start.Size == 0 || !tbt->StartBegun || tbt->Phase == TBT_PH_NEW) ?
              RDCU_TBT_VIEW_NONE : tbt->Started.Kind;
    in.Ids = tbt->Start.Size == 0 ? RDCU_TBT_VIEW_NONE :
             ((tbt->Start.Id.Vendor & 0xFFFFUL) | ((tbt->Start.Id.Device & 0xFFFFUL) << 16));
    in.U4 = NULL;
    in.Icm = NULL;
    in.Status = tbt->ViewStatus;
    /* Tier A's state is read only while a connection manager runs or
       is suspended: after a stop, or a start that ended inert or
       failed, the host alone. */
    if (tbt->Phase == TBT_PH_RUN || tbt->Phase == TBT_PH_SUSPENDED) {
        if (tbt->Kind == RDCU_TBT_KIND_SOFTWARE) {
            in.U4 = &tbt->Cm.U4;
        } else if (tbt->Kind == RDCU_TBT_KIND_FIRMWARE) {
            in.Icm = &tbt->Cm.Icm;
        }
    }
    return TbtViewBuild(&in, buffer, max, bytes);
}

/* Context: Work; never waits. */
RDCU_STATUS RdcuTbtDestroy(RDCU_TBT *tbt)
{
    if (tbt->InEntry) {
        tbt->Counters.Reentries++;
        return RDCU_E_BUSY;
    }
    if (tbt->Asked != 0 &&
        (tbt->Phase != TBT_PH_STOPPED || tbt->AskWord != 0 ||
         tbt->End.Ready || tbt->StopEnd.Ready)) {
        return RDCU_E_BUSY;
    }
    RdcuSvcMemFree(tbt);
    return RDCU_OK;
}
