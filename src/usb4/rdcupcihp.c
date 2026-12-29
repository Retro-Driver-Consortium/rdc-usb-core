/*
 * rdcupcihp.c - PCI Express hot plug done by the driver through the host
 * contract: the entries of rdcutbt.h's hot plug part (design record 0059,
 * section 6, step 2) over tbt_pcihp.c, the configuration space by
 * RdcuSvcPciReadAt and RdcuSvcPciWriteAt with the reach they state for a
 * grant, the time by RdcuSvcClockMs.
 *
 * Contexts: the work context of the hot plug's handle for every function
 * but RdcuPciHpKick, which may run in deferred context and beside the work
 * entry, and touches nothing but its port's kick word. No lock is taken or
 * held.
 *
 * C89, no C runtime library.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcuhost.h"
#include "rdcutbt.h"
#include "rdcutypes.h"
#include "tbt_pcihp.h"

/* The work stack a host with no thread gives (docs/testing/pcihp.md). */
#define HP_WORK_STACK_BYTES     RDCU_PCIHP_WORK_STACK_BYTES

#define HP_LOC_BUS(l)   (((l) >> 8) & 0xFFUL)
#define HP_LOC_DEV(l)   (((l) >> 3) & 0x1FUL)
#define HP_LOC_FN(l)    ((l) & 0x7UL)

struct RdcuPciHp {
    RDCU_HOST          *Host;
    volatile RDCU_U32   Kick[TBT_PCIHP_MAX_PORTS];  /* one word per port */
    ULONG               LogDropped;
    ULONG               Enabled;
    ULONG               NotSupplied;    /* a read answered RDCU_E_NOT_SUPPLIED */
    TBT_PCIHP           State;
};

/* "pcihp: <label> <value in hexadecimal>"; tbt_pcihp.c's labels carry the
   prefix. A dropped line counted. Context: work; never waits. */
static VOID hpLogLine(PVOID context, const char *label, ULONG value)
{
    RDCU_PCIHP *hp;
    char line[96];
    ULONG n;
    ULONG i;
    ULONG d;

    hp = (RDCU_PCIHP *)context;
    n = 0;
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
        hp->LogDropped++;
    }
}

/* A dword of another function's configuration space; tbt_pcihp.c's bdf is
   the contract's location. An absent ID reads as all ones. Other failed
   reads return 0 (and leave the value all ones). Context: work; may wait. */
static ULONG hpCfgRead(PVOID context, ULONG bdf, ULONG offset, PULONG value)
{
    RDCU_PCIHP *hp;
    UCHAR b[4];
    RDCU_U32 moved;
    RDCU_STATUS st;

    hp = (RDCU_PCIHP *)context;
    *value = 0xFFFFFFFFUL;
    moved = 0;
    if (RdcuSvcWaitCancelled(hp->Host) == RDCU_CANCEL_GONE) {
        return 0;
    }
    st = RdcuSvcPciReadAt(hp->Host, HP_LOC_BUS(bdf), HP_LOC_DEV(bdf),
                          HP_LOC_FN(bdf), offset, b, 4, &moved);
    if (st == RDCU_E_NOT_SUPPLIED) {
        hp->NotSupplied = 1;
    }
    if (st != RDCU_OK || moved != 4) {
        /* Some hosts can return only the invalid Vendor ID for an empty
           slot. Confirm it with an exact word read: a short or failed
           dword alone says nothing about whether the function is there. */
        if (offset != XHCI_TBT_CFG_ID ||
            (st != RDCU_E_IO && st != RDCU_E_SHORT && st != RDCU_OK) ||
            RdcuSvcWaitCancelled(hp->Host) == RDCU_CANCEL_GONE) {
            return 0;
        }
        moved = 0;
        st = RdcuSvcPciReadAt(hp->Host, HP_LOC_BUS(bdf), HP_LOC_DEV(bdf),
                             HP_LOC_FN(bdf), offset, b, 2, &moved);
        return st == RDCU_OK && moved == 2 && b[0] == 0xFF && b[1] == 0xFF;
    }
    *value = (ULONG)b[0] | ((ULONG)b[1] << 8) | ((ULONG)b[2] << 16) |
             ((ULONG)b[3] << 24);
    return 1;
}

/* `width` bytes (1, 2 or 4) written at an offset aligned to them: 1 only
   when the whole width was. Context: work; may wait. */
static ULONG hpCfgWrite(PVOID context, ULONG bdf, ULONG offset, ULONG width,
                        ULONG value)
{
    RDCU_PCIHP *hp;
    UCHAR b[4];
    RDCU_U32 moved;
    ULONG i;

    hp = (RDCU_PCIHP *)context;
    if ((width != 1 && width != 2 && width != 4) ||
        (offset & (width - 1UL)) != 0) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        b[i] = (UCHAR)((value >> (8 * i)) & 0xFFUL);
    }
    moved = 0;
    if (RdcuSvcWaitCancelled(hp->Host) == RDCU_CANCEL_GONE ||
        RdcuSvcPciWriteAt(hp->Host, HP_LOC_BUS(bdf), HP_LOC_DEV(bdf),
                          HP_LOC_FN(bdf), offset, b, width, &moved) !=
            RDCU_OK ||
        moved != width) {
        return 0;
    }
    return 1;
}

/* Context: any; never waits. */
static VOID hpZero(PVOID p, RDCU_SIZE bytes)
{
    PUCHAR b;

    b = (PUCHAR)p;
    while (bytes != 0) {
        *b++ = 0;
        bytes--;
    }
}

/* The setting, held to its range: 0 or 1, else the default. */
static ULONG hpEnabled(const RDCU_PCIHP_GRANT *grant)
{
    const RDCU_SETTING *s;

    s = &grant->Settings[RDCU_PCIHP_SET_ENABLE];
    if (s->State == RDCU_SET_FOUND && s->Value <= 1UL) {
        return s->Value;
    }
    return RDCU_PCIHP_SET_ENABLE_DEFAULT;
}

RDCU_STATUS RdcuPciHpCreate(RDCU_HOST *host, const RDCU_PCIHP_GRANT *grant,
                            RDCU_PCIHP **hp, RDCU_PCIHP_NEEDS *needs,
                            RDCU_U32 *refused)
{
    RDCU_PCIHP *h;
    TBT_PCIHP_IO io;
    RDCU_U32 moved;
    RDCU_STATUS st;
    ULONG which;
    ULONG rc;
    ULONG i;

    if (hp != RDCU_NULL) {
        *hp = RDCU_NULL;
    }
    if (refused != RDCU_NULL) {
        *refused = 0;
    }
    if (host == RDCU_NULL || grant == RDCU_NULL || hp == RDCU_NULL ||
        needs == RDCU_NULL || refused == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    needs->WorkStackBytes = HP_WORK_STACK_BYTES;
    if (grant->Size < sizeof(*grant) ||
        (grant->Version >> 16) != RDCU_CONTRACT_MAJOR ||
        (grant->Version & 0xFFFFUL) < 12UL ||
        grant->Settings == RDCU_NULL ||
        grant->SettingCount < RDCU_PCIHP_SET_COUNT ||
        grant->SettingsVersion < RDCU_PCIHP_SET_TABLE_VERSION ||
        (grant->Count != 0 && grant->Ports == RDCU_NULL)) {
        return RDCU_E_PARAM;
    }
    for (i = 0; i < RDCU_PCIHP_SET_COUNT; i++) {
        if (grant->Settings[i].Id != i) {
            return RDCU_E_PARAM;
        }
    }
    /* Whether the write is supplied: a call of no length writes nothing
       (question 1208). */
    moved = 0;
    st = RdcuSvcPciWriteAt(host, 0, 0, 0, 0, RDCU_NULL, 0, &moved);
    if (st != RDCU_OK) {
        return st == RDCU_E_NOT_SUPPLIED ? RDCU_E_NOT_SUPPLIED : RDCU_E_IO;
    }
    h = (RDCU_PCIHP *)RdcuSvcMemAlloc(sizeof(*h));
    if (h == RDCU_NULL) {
        return RDCU_E_NOMEM;
    }
    hpZero(h, sizeof(*h));
    h->Host = host;
    h->Enabled = hpEnabled(grant);
    io.Read = hpCfgRead;
    io.Write = hpCfgWrite;
    io.Log = hpLogLine;
    io.Context = h;
    which = 0;
    rc = TbtPciHpInit(&h->State, &io, grant->Ports,
                      h->Enabled ? grant->Count : 0UL, &which);
    if (rc != TBT_PCIHP_OK) {
        st = (rc != TBT_PCIHP_ACCESS) ? RDCU_E_PARAM
             : h->NotSupplied ? RDCU_E_NOT_SUPPLIED : RDCU_E_IO;
        RdcuSvcMemFree(h);
        *refused = which;
        return st;
    }
    h->State.OldHost = ((grant->Version & 0xFFFFUL) < 50UL) ? 1UL : 0UL;
    *hp = h;
    return RDCU_OK;
}

RDCU_U32 RdcuPciHpWork(RDCU_PCIHP *hp, RDCU_U32 *not_before)
{
    ULONG kicks;
    ULONG next;
    ULONG i;

    kicks = 0;
    for (i = 0; i < TBT_PCIHP_MAX_PORTS; i++) {
        if (RdcuSvcAtomicXchg(&hp->Kick[i], 0) != 0) {
            kicks |= 1UL << i;
        }
    }
    if (RdcuSvcWaitCancelled(hp->Host) == RDCU_CANCEL_GONE) {
        /* Nothing more is read or written. */
        *not_before = RdcuSvcClockMs() + TBT_PCIHP_PERIOD_MS;
        return RDCU_WORK_IDLE;
    }
    TbtPciHpWork(&hp->State, RdcuSvcClockMs(), kicks, &next);
    *not_before = next;
    return RDCU_WORK_IDLE;
}

RDCU_STATUS RdcuPciHpKick(RDCU_PCIHP *hp, RDCU_U32 location)
{
    ULONG i;

    /* The ports are fixed at the creation: read beside the work entry. */
    i = TbtPciHpPortIndex(&hp->State, location);
    if (i >= TBT_PCIHP_MAX_PORTS) {
        return RDCU_E_PARAM;
    }
    (VOID)RdcuSvcAtomicXchg(&hp->Kick[i], 1);
    RdcuSvcWakeWork(hp->Host);
    return RDCU_OK;
}

RDCU_BOOL RdcuPciHpEvent(RDCU_PCIHP *hp, RDCU_PCIHP_EVENT *event)
{
    TBT_PCIHP_EVENT e;

    if (!TbtPciHpEvent(&hp->State, &e)) {
        return RDCU_FALSE;
    }
    event->Kind = e.Kind;
    event->Port = e.Port;
    event->Location = e.Bdf;
    event->Id = e.Id;
    event->Class = e.Class;
    event->Generation = e.Generation;
    event->Start = e.Start ? RDCU_TRUE : RDCU_FALSE;
    event->Why = e.Why;
    event->Outcome = e.Outcome;
    event->WinOutcome = e.WinOutcome;
    return RDCU_TRUE;
}

RDCU_STATUS RdcuPciHpClaim(RDCU_PCIHP *hp, RDCU_U32 location,
                           RDCU_U32 generation)
{
    if (!TbtPciHpClaim(&hp->State, location, generation)) {
        return RDCU_E_PARAM;
    }
    RdcuSvcWakeWork(hp->Host);
    return RDCU_OK;
}

RDCU_STATUS RdcuPciHpStopped(RDCU_PCIHP *hp, RDCU_U32 location,
                             RDCU_U32 generation)
{
    if (!TbtPciHpStopped(&hp->State, location, generation)) {
        return RDCU_E_PARAM;
    }
    RdcuSvcWakeWork(hp->Host);
    return RDCU_OK;
}

RDCU_STATUS RdcuPciHpStopRefused(RDCU_PCIHP *hp, RDCU_U32 location,
                                 RDCU_U32 generation, RDCU_U32 reason)
{
    if (!TbtPciHpStopRefused(&hp->State, location, generation, reason)) {
        return RDCU_E_PARAM;
    }
    RdcuSvcWakeWork(hp->Host);
    return RDCU_OK;
}

RDCU_STATUS RdcuPciHpDestroy(RDCU_PCIHP *hp)
{
    if (hp == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    RdcuSvcMemFree(hp);
    return RDCU_OK;
}
