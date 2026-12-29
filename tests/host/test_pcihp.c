/*
 * test_pcihp.c - host tests for src\usb4\tbt_pcihp.c, PCI Express hot plug
 * done by the driver (design record 0059, section 7).
 *
 * Driven over a modelled hierarchy whose configuration cycles route the
 * way bridges route them, as test_tbt_brnum.c's model does, with what hot
 * plug adds: a watched Root Port with a slot (Presence Detect State, the
 * attention button, a power controller and its indicator, Slot Control
 * commands and Command Completed), links that come up at set times behind
 * the Root Port and behind the Downstream Ports of a dock, a function that
 * answers Configuration Request Retry Status for a while, functions that
 * appear and go, BARs that size as hardware does, writes that fail or do
 * not hold. A function behind a port answers only while every port above
 * it has its link up. The model notes the first access below each port,
 * so that the guards (record 0059, section 5.1, rule 1) are checked
 * against the times the links came up; and every write to a function, so
 * that one that is not this handle's is seen never written.
 * test_pcihp_ct.c includes this file with TEST_PCIHP_MODEL_ONLY defined, for
 * the model and its cases' helpers alone.
 *
 * C89.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include "tbt_pcihp.h"
#include "test_harness.h"

#define NODE_MAX 40     /* at least TBT_PCIHP_MAX_TOLD + 2 */
#define ROOT     0xFFFFFFFFUL
#define NEVER    0xFFFFFFFFUL
#define CAP      0x40UL

/* Port at 00:01.0, its range 01..08, its memory window A0000000h-A3FFFFFFh. */
#define PORT_BDF  XHCI_TBT_BDF(0, 1, 0)
#define PORT_MEM  0xA3F0A000UL
#define WIN_LO    0xA0000000UL
#define WIN_HI    0xA3FFFFFFUL

#define CLS_XHCI  0x0C0330UL
#define CLS_EHCI  0x0C0320UL
#define CLS_UHCI  0x0C0300UL
#define CLS_NVME  0x010802UL
#define CLS_BRIDGE 0x060400UL

typedef struct _NODE {
    ULONG Parent;
    ULONG FixedBus;
    ULONG Dev;
    ULONG Fn;
    ULONG Id;
    ULONG Header;
    ULONG Class;
    ULONG Bridge;
    ULONG Buses;
    ULONG Cmd;
    ULONG Io;
    ULONG Mem;
    ULONG Pf;
    ULONG Bar[6];
    ULONG BarSize[6];       /* 0 unimplemented                             */
    ULONG BarType[6];       /* the read-only low bits (1: I/O)             */
    ULONG Sizing[6];        /* all-ones written                            */
    /* A PCI Express capability at 40h. */
    ULONG Pcie;
    ULONG PType;            /* 4 root, 5 upstream, 6 downstream            */
    ULONG LinkRep;          /* Link Active reported                        */
    ULONG SlotCap;
    ULONG SlotCtl;
    ULONG SlotSta;          /* the event bits (RW1C)                       */
    ULONG LaAt;             /* a port below: its link up from, NEVER       */
    ULONG LaDropAt;         /* ... down again from, NEVER                  */
    /* The watched port's slot. */
    ULONG CardIn;
    ULONG CardAt;           /* the card inserted at                        */
    ULONG PowerAt;          /* the slot powered at                         */
    ULONG LinkDelay;        /* the link up this long after both, NEVER     */
    ULONG NoCC;             /* commands never complete                     */
    /* The function itself. */
    ULONG AppearAt;
    ULONG GoneAt;
    ULONG CrsUntil;
    ULONG SwapId;           /* another identity from SwapAt                */
    ULONG SwapAt;
    ULONG IgnoreWrites;
    ULONG NoHold;           /* a BAR's address not held (sizing works)     */
    ULONG FailReadOff;      /* reads at this offset fail, 0 none           */
    ULONG StuckFrom;        /* from this all-ones write on (1-based), a BAR
                               keeps reading its mask: its value not put
                               back; 0 never                               */
    ULONG Ones;             /* all-ones writes to its BARs                 */
    ULONG FailBackAt;       /* the write back after this all-ones write
                               fails once, not applied; 0 never            */
    ULONG FailedBack;
    ULONG SwapOnOnes;       /* at this all-ones write, SwapId answers      */
    ULONG Swapped;
    ULONG AfterSwap;        /* writes made to it once swapped              */
    ULONG FailCtl;          /* Slot Control writes that fail, left         */
    ULONG FailSta;          /* Slot Status writes that fail, not applied,
                               left                                        */
    ULONG StaLies;          /* ... applied and answered failed, left       */
    ULONG StaWrites;        /* Slot Status writes made                     */
    ULONG FailCmdAt;        /* this Command write (1-based) fails, not
                               applied; 0 never                            */
    ULONG CmdWritesTo;      /* Command writes made to it                   */
    ULONG IgnoreCtl;        /* ... that answer done and do not hold, left  */
    ULONG Writes;           /* writes made to it                           */
    ULONG FirstAccess;      /* NEVER until accessed                        */
    ULONG FirstBelow;       /* a bridge: the first access to its secondary */
} NODE;

typedef struct _MODEL {
    NODE N[NODE_MAX];
    ULONG Count;
    ULONG Now;
    ULONG Reads;
    ULONG Writes;
    ULONG FailReadBdf;
    ULONG SizedDecoding;    /* all-ones written to a BAR while its function
                               has Memory Space on                         */
    ULONG ChangeSlot;       /* the n-th read of this port's Slot Control   */
    ULONG FailSlot;         /* the n-th read of this port's Slot Control fails */
    ULONG FailReadAfterCtl; /* 1: the read back of the next Slot Control write
                               fails, once                                 */
    ULONG ChangeAt;         /* a read of this function latches ...         */
    ULONG ChangePort;       /* ... Presence Detect Changed on this port, once */
    ULONG CmdWrites;        /* Slot Control writes                         */
    ULONG CmdAt[16];        /* ... their times                             */
    ULONG CmdVal[16];       /* ... and values                              */
} MODEL;

static MODEL m;
#if !defined(TEST_PCIHP_MODEL_ONLY)
static TBT_PCIHP hp;
#endif
static TBT_PCIHP_EVENT evs[64];
static ULONG nev;
static ULONG logs;

static VOID mreset(VOID)
{
    ULONG i;
    PUCHAR p = (PUCHAR)&m;

    for (i = 0; i < sizeof(m); i++) {
        p[i] = 0;
    }
    m.FailReadBdf = XHCI_TBT_NO_BDF;
    nev = 0;
    logs = 0;
}

static ULONG madd(ULONG parent, ULONG dev, ULONG fn, ULONG id, ULONG cls,
                  ULONG bridge)
{
    NODE *n = &m.N[m.Count];
    ULONG k;

    n->Parent = parent;
    n->Dev = dev;
    n->Fn = fn;
    n->Id = id;
    n->Class = cls;
    n->Bridge = bridge;
    n->Header = (bridge ? 1UL : 0UL) << 16;
    n->LaAt = 0;
    n->LaDropAt = NEVER;
    n->GoneAt = NEVER;
    n->LinkDelay = NEVER;
    n->FirstAccess = NEVER;
    n->FirstBelow = NEVER;
    for (k = 0; k < 6; k++) {
        n->BarSize[k] = 0;
    }
    return m.Count++;
}

/* The watched Root Port: a slot, Hot-Plug Capable; `pcp` a power
   controller with its indicator and button; `rep` Link Active reported. */
static ULONG mport(ULONG pcp, ULONG rep)
{
    ULONG i = madd(ROOT, 1, 0, 0x12348086UL, CLS_BRIDGE, 1);
    NODE *n = &m.N[i];

    n->FixedBus = 0;
    n->Buses = 0x00080100UL;
    n->Mem = PORT_MEM;
    n->Pf = 0x0000FFF0UL;
    n->Cmd = 0x0006UL;
    n->Pcie = 1;
    n->PType = 4;
    n->LinkRep = rep;
    n->SlotCap = 0x00000040UL | 0x00000020UL;   /* HPC, HPS */
    if (pcp) {
        n->SlotCap |= 0x1UL | 0x2UL | 0x10UL;   /* ABP, PCP, PIP */
        n->SlotCtl = 0x0400UL | 0x0300UL;       /* power off, indicator off */
    }
    n->LinkDelay = 50;
    return i;
}

static VOID mbar(ULONG i, ULONG k, ULONG size, ULONG type)
{
    m.N[i].BarSize[k] = size;
    m.N[i].BarType[k] = type;
}

/* A port of a dock's switch (type 4/5/6) below `parent`. */
static ULONG mswport(ULONG parent, ULONG dev, ULONG type, ULONG rep,
                     ULONG laAt)
{
    ULONG i = madd(parent, dev, 0, 0x24638086UL + (type << 16), CLS_BRIDGE,
                   1);

    m.N[i].Pcie = 1;
    m.N[i].PType = type;
    m.N[i].LinkRep = rep;
    m.N[i].LaAt = laAt;
    m.N[i].Pf = 0x0000FFF0UL;
    return i;
}

static ULONG mpowered(const NODE *p)
{
    return (p->SlotCap & 0x2UL) == 0 || (p->SlotCtl & 0x0400UL) == 0;
}

/* A port's link is up now. */
static ULONG mlink(ULONG i)
{
    NODE *n = &m.N[i];
    ULONG from;

    if (n->Parent == ROOT) {
        if (!n->CardIn || !mpowered(n) || n->LinkDelay == NEVER) {
            return 0;
        }
        from = n->CardAt;
        if ((n->SlotCap & 0x2UL) != 0 && n->PowerAt > from) {
            from = n->PowerAt;
        }
        return m.Now >= from + n->LinkDelay ? 1UL : 0UL;
    }
    if (n->LaAt == NEVER || m.Now < n->LaAt) {
        return 0;
    }
    return m.Now < n->LaDropAt ? 1UL : 0UL;
}

/* The bus a node answers on now, or ROOT. */
static ULONG mbus(ULONG i)
{
    ULONG bus;
    ULONG a;
    ULONG sec;
    ULONG sub;
    NODE *n = &m.N[i];

    if (n->Parent == ROOT) {
        return n->FixedBus;
    }
    if (m.Now < n->AppearAt || m.Now >= n->GoneAt) {
        return ROOT;
    }
    bus = (m.N[n->Parent].Buses >> 8) & 0xFFUL;
    if (bus == 0) {
        return ROOT;
    }
    for (a = n->Parent; a != ROOT; a = m.N[a].Parent) {
        sec = (m.N[a].Buses >> 8) & 0xFFUL;
        sub = (m.N[a].Buses >> 16) & 0xFFUL;
        if (bus < sec || bus > sub) {
            return ROOT;
        }
        if (m.N[a].Pcie && (m.N[a].PType == 4 || m.N[a].PType == 6) &&
            !mlink(a)) {
            return ROOT;
        }
        if (m.N[a].Parent != ROOT && mbus(a) == ROOT) {
            return ROOT;
        }
    }
    return bus;
}

static ULONG mfind(ULONG bdf)
{
    ULONG i;

    for (i = 0; i < m.Count; i++) {
        if (m.N[i].Dev == XHCI_TBT_BDF_DEV(bdf) &&
            m.N[i].Fn == XHCI_TBT_BDF_FN(bdf) &&
            mbus(i) == XHCI_TBT_BDF_BUS(bdf)) {
            return i;
        }
    }
    return ROOT;
}

/* The first access below each port, by the bus. */
static VOID mnote(ULONG bdf)
{
    ULONG i;
    ULONG bus = XHCI_TBT_BDF_BUS(bdf);

    for (i = 0; i < m.Count; i++) {
        if (m.N[i].Bridge && bus != 0 &&
            ((m.N[i].Buses >> 8) & 0xFFUL) == bus &&
            m.N[i].FirstBelow == NEVER) {
            m.N[i].FirstBelow = m.Now;
        }
    }
}

static ULONG mid(const NODE *n)
{
    if (m.Now < n->CrsUntil) {
        return 0x00000001UL;
    }
    if (n->Swapped || (n->SwapAt != 0 && m.Now >= n->SwapAt)) {
        return n->SwapId;
    }
    return n->Id;
}

static ULONG mread(PVOID context, ULONG bdf, ULONG offset, PULONG value)
{
    ULONG i;
    ULONG k;
    NODE *n;

    if (m.ChangeSlot != 0 && bdf == PORT_BDF && offset == CAP + 0x18UL &&
        --m.ChangeSlot == 0) {
        m.N[m.ChangePort].SlotSta |= 0x8UL;
    }
    if (m.FailReadAfterCtl == 2 && bdf == PORT_BDF && offset == CAP + 0x18UL) {
        m.FailReadAfterCtl = 0;
        return 0;
    }
    if (m.FailSlot != 0 && bdf == PORT_BDF && offset == CAP + 0x18UL &&
        --m.FailSlot == 0) {
        return 0;
    }
    if (m.ChangeAt != 0 && bdf == m.ChangeAt && offset == 0) {
        m.N[m.ChangePort].SlotSta |= 0x8UL;
        m.ChangeAt = 0;
    }

    (void)context;
    m.Reads++;
    if (bdf == m.FailReadBdf) {
        return 0;
    }
    mnote(bdf);
    i = mfind(bdf);
    if (i == ROOT) {
        *value = 0xFFFFFFFFUL;
        return 1;
    }
    n = &m.N[i];
    if (n->FirstAccess == NEVER) {
        n->FirstAccess = m.Now;
    }
    if (n->FailReadOff != 0 && offset == n->FailReadOff) {
        return 0;
    }
    if (offset >= 0x10UL && offset <= 0x24UL &&
        (!n->Bridge || offset <= 0x14UL)) {
        k = (offset - 0x10UL) / 4UL;
        if (n->BarSize[k] == 0) {
            *value = (k > 0 && n->BarSize[k - 1] != 0 &&
                      ((n->BarType[k - 1] >> 1) & 3UL) == 2UL)
                         ? n->Bar[k] : 0UL;
            return 1;
        }
        if (n->Sizing[k]) {
            *value = (~(n->BarSize[k] - 1UL) & ~0xFUL) | n->BarType[k];
        } else {
            *value = n->Bar[k] | n->BarType[k];
        }
        return 1;
    }
    switch (offset) {
    case 0x00UL:
        *value = mid(n);
        return 1;
    case 0x04UL:
        *value = n->Cmd | (n->Pcie ? 0x00100000UL : 0UL);
        return 1;
    case 0x08UL:
        *value = n->Class << 8;
        return 1;
    case 0x0CUL:
        *value = n->Header;
        return 1;
    case 0x34UL:
        *value = n->Pcie ? CAP : 0UL;
        return 1;
    default:
        break;
    }
    if (n->Bridge) {
        switch (offset) {
        case 0x18UL:
            *value = n->Buses;
            return 1;
        case 0x1CUL:
            *value = n->Io;
            return 1;
        case 0x20UL:
            *value = n->Mem;
            return 1;
        case 0x24UL:
            *value = n->Pf;
            return 1;
        default:
            break;
        }
    }
    if (n->Pcie) {
        switch (offset - CAP) {
        case 0x00UL:
            *value = 0x10UL | ((n->PType << 4) |
                               (n->SlotCap != 0 ? 0x0100UL : 0UL) | 2UL) << 16;
            return 1;
        case 0x0CUL:
            *value = n->LinkRep ? 0x00100000UL : 0UL;
            return 1;
        case 0x10UL:
            *value = mlink(i) ? (0x2000UL << 16) : 0UL;
            return 1;
        case 0x14UL:
            *value = n->SlotCap;
            return 1;
        case 0x18UL:
            *value = n->SlotCtl |
                     ((n->SlotSta | (n->CardIn ? 0x0040UL : 0UL)) << 16);
            return 1;
        default:
            break;
        }
    }
    *value = 0;
    return 1;
}

static ULONG mwrite(PVOID context, ULONG bdf, ULONG offset, ULONG width,
                    ULONG value)
{
    ULONG i;
    ULONG k;
    NODE *n;

    if (m.FailReadAfterCtl == 1 && bdf == PORT_BDF && offset == CAP + 0x18UL) {
        m.FailReadAfterCtl = 2;
    }

    (void)context;
    m.Writes++;
    mnote(bdf);
    i = mfind(bdf);
    if (i == ROOT) {
        return 1;
    }
    n = &m.N[i];
    n->Writes++;
    if (n->Swapped) {
        n->AfterSwap++;
    }
    if (n->FirstAccess == NEVER) {
        n->FirstAccess = m.Now;
    }
    if (n->IgnoreWrites) {
        return 1;
    }
    if (n->Pcie && width == 2 && offset == CAP + 0x18UL && n->FailCtl != 0) {
        n->FailCtl--;
        return 0;
    }
    if (n->Pcie && width == 2 && offset == CAP + 0x18UL && n->IgnoreCtl != 0) {
        n->IgnoreCtl--;
        return 1;
    }
    if (n->Pcie && width == 2 && offset == CAP + 0x18UL) {
        if ((n->SlotCtl & 0x0400UL) != 0 && (value & 0x0400UL) == 0) {
            n->PowerAt = m.Now;
        }
        n->SlotCtl = value & 0xFFFFUL;
        if (m.CmdWrites < 16) {
            m.CmdAt[m.CmdWrites] = m.Now;
            m.CmdVal[m.CmdWrites] = value & 0xFFFFUL;
        }
        m.CmdWrites++;
        if (!n->NoCC) {
            n->SlotSta |= 0x0010UL;
        }
        return 1;
    }
    if (n->Pcie && width == 2 && offset == CAP + 0x1AUL) {
        n->StaWrites++;
        if (n->FailSta != 0) {
            n->FailSta--;
            return 0;
        }
        n->SlotSta &= ~value;
        if (n->StaLies != 0) {
            n->StaLies--;
            return 0;
        }
        return 1;
    }
    if (width != 4) {
        return 1;
    }
    if (offset >= 0x10UL && offset <= 0x24UL &&
        (!n->Bridge || offset <= 0x14UL)) {
        k = (offset - 0x10UL) / 4UL;
        if (n->BarSize[k] == 0) {
            if (k > 0 && n->BarSize[k - 1] != 0) {
                n->Bar[k] = value;
            }
            return 1;
        }
        if (value == 0xFFFFFFFFUL) {
            n->Sizing[k] = 1;
            n->Ones++;
            if ((n->Cmd & 0x2UL) != 0) {
                m.SizedDecoding++;
            }
            if (n->SwapOnOnes != 0 && n->Ones == n->SwapOnOnes) {
                n->Swapped = 1;
            }
        } else if (n->FailBackAt != 0 && n->Ones == n->FailBackAt &&
                   !n->FailedBack) {
            n->FailedBack = 1;
            return 0;
        } else if (n->StuckFrom != 0 && n->Ones >= n->StuckFrom) {
            /* Stuck: the value is not put back. */
        } else if (n->NoHold && value != n->Bar[k]) {
            n->Sizing[k] = 0;
        } else {
            n->Sizing[k] = 0;
            n->Bar[k] = value & ~(n->BarSize[k] - 1UL) & ~0xFUL;
        }
        return 1;
    }
    switch (offset) {
    case 0x04UL:
        n->CmdWritesTo++;
        if (n->FailCmdAt != 0 && n->CmdWritesTo == n->FailCmdAt) {
            return 0;
        }
        n->Cmd = value & 0xFFFFUL;
        return 1;
    case 0x18UL:
        if (n->Bridge) {
            n->Buses = value;
        }
        return 1;
    case 0x1CUL:
        n->Io = value & 0xFFFFUL;
        return 1;
    case 0x20UL:
        n->Mem = value & 0xFFF0FFF0UL;
        return 1;
    case 0x24UL:
        n->Pf = value & 0xFFF0FFF0UL;
        return 1;
    default:
        return 1;
    }
}

#if !defined(TEST_PCIHP_MODEL_ONLY)
static VOID mlog(PVOID context, const char *label, ULONG value)
{
    (void)context;
    (void)label;
    (void)value;
    logs++;
}

static TBT_PCIHP_IO io = { mread, mwrite, mlog, NULL };

/* ---- driving ---------------------------------------------------------- */

static ULONG start(const ULONG *ports, ULONG count)
{
    ULONG which;

    return TbtPciHpInit(&hp, &io, ports, count, &which);
}

static VOID drain(VOID)
{
    TBT_PCIHP_EVENT e;

    while (TbtPciHpEvent(&hp, &e)) {
        if (nev < 64) {
            evs[nev++] = e;
        }
    }
}

/* The work called at each deadline it gives, up to `until`; never a wait. */
static VOID run(ULONG until)
{
    ULONG next;
    ULONG same;

    same = 0;
    for (;;) {
        TbtPciHpWork(&hp, m.Now, 0, &next);
        drain();
        if ((LONG)(next - m.Now) <= 0) {
            if (++same > 4) {
                next = m.Now + 1;
            } else {
                continue;
            }
        }
        same = 0;
        if ((LONG)(next - until) > 0) {
            m.Now = until;
            return;
        }
        m.Now = next;
    }
}

static VOID kick(VOID)
{
    ULONG next;

    TbtPciHpWork(&hp, m.Now, 1, &next);
    drain();
}
#endif /* !TEST_PCIHP_MODEL_ONLY */

static ULONG count(ULONG kind)
{
    ULONG k;
    ULONG n = 0;

    for (k = 0; k < nev; k++) {
        if (evs[k].Kind == kind) {
            n++;
        }
    }
    return n;
}

static const TBT_PCIHP_EVENT *find(ULONG kind, ULONG bdf)
{
    ULONG k;

    for (k = 0; k < nev; k++) {
        if (evs[k].Kind == kind &&
            (bdf == XHCI_TBT_NO_BDF || evs[k].Bdf == bdf)) {
            return &evs[k];
        }
    }
    return NULL;
}

static ULONG bdfOf(ULONG i)
{
    return XHCI_TBT_BDF(mbus(i), m.N[i].Dev, m.N[i].Fn);
}

/* Every memory BAR of node i placed inside [lo, hi], aligned, apart from
   the other nodes' given in `others`. */
static ULONG placedIn(ULONG i, ULONG lo, ULONG hi)
{
    ULONG k;
    NODE *n = &m.N[i];

    for (k = 0; k < 6; k++) {
        if (n->BarSize[k] == 0 || (n->BarType[k] & 1UL) != 0) {
            continue;
        }
        if (n->Bar[k] == 0 || n->Bar[k] < lo ||
            n->Bar[k] + (n->BarSize[k] - 1UL) > hi ||
            (n->Bar[k] & (n->BarSize[k] - 1UL)) != 0) {
            return 0;
        }
    }
    return 1;
}

static ULONG apart(ULONG a, ULONG b)
{
    ULONG j;
    ULONG k;

    for (j = 0; j < 6; j++) {
        for (k = 0; k < 6; k++) {
            ULONG alo = m.N[a].Bar[j];
            ULONG blo = m.N[b].Bar[k];

            if (m.N[a].BarSize[j] == 0 || m.N[b].BarSize[k] == 0 ||
                (m.N[a].BarType[j] & 1UL) || (m.N[b].BarType[k] & 1UL) ||
                (a == b && j == k)) {
                continue;
            }
            if (alo <= blo + (m.N[b].BarSize[k] - 1UL) &&
                blo <= alo + (m.N[a].BarSize[j] - 1UL)) {
                return 0;
            }
        }
    }
    return 1;
}

#if !defined(TEST_PCIHP_MODEL_ONLY)

static const ULONG one[1] = { PORT_BDF };

/* ---- the cases -------------------------------------------------------- */

static VOID testInit(VOID)
{
    ULONG ports[2];
    ULONG many[TBT_PCIHP_MAX_PORTS + 1];
    ULONG which;
    ULONG r;

    mreset();
    mport(0, 1);
    r = start(one, 1);
    CHECK_EQ(r, TBT_PCIHP_OK, "init: a hot plug Root Port granted");
    CHECK_EQ(m.Writes, 0, "init: nothing written");
    CHECK_EQ(hp.Port[0].Report, 1, "init: Link Active reported");

    mreset();
    mport(0, 1);
    m.N[0].SlotCap &= ~0x40UL;
    r = start(one, 1);
    CHECK_EQ(r, TBT_PCIHP_BAD_PORT, "init: not Hot-Plug Capable refused");

    mreset();
    mport(0, 1);
    m.N[0].PType = 5;
    r = start(one, 1);
    CHECK_EQ(r, TBT_PCIHP_BAD_PORT, "init: an Upstream Port refused");

    mreset();
    mport(0, 1);
    ports[0] = PORT_BDF;
    ports[1] = XHCI_TBT_BDF(0, 2, 0);
    r = TbtPciHpInit(&hp, &io, ports, 2, &which);
    CHECK_EQ(r, TBT_PCIHP_BAD_PORT, "init: no function there refused");
    CHECK_EQ(which, 1, "init: the second named");

    mreset();
    mport(0, 1);
    m.FailReadBdf = PORT_BDF;
    r = start(one, 1);
    CHECK_EQ(r, TBT_PCIHP_ACCESS, "init: a failed read");

    /* Seventeen ports: sixteen watched, the last logged. */
    mreset();
    for (r = 0; r <= TBT_PCIHP_MAX_PORTS; r++) {
        mport(0, 1);
        m.N[r].Dev = r + 1;
        many[r] = XHCI_TBT_BDF(0, r + 1, 0);
    }
    r = TbtPciHpInit(&hp, &io, many, TBT_PCIHP_MAX_PORTS + 1, &which);
    CHECK_EQ(r, TBT_PCIHP_OK, "init: more than sixteen ports");
    CHECK_EQ(hp.Ports, TBT_PCIHP_MAX_PORTS, "init: sixteen watched");
    CHECK(logs != 0, "init: the seventeenth logged");
    CHECK_EQ(TbtPciHpPortIndex(&hp, many[TBT_PCIHP_MAX_PORTS]),
             TBT_PCIHP_MAX_PORTS, "init: the seventeenth not watched");
}

/* A dock: a switch whose upstream port is on the slot's bus, two
   Downstream Ports, an xHCI behind the first, nothing behind the second;
   both report Link Active, the first's link up late. */
static VOID testDock(VOID)
{
    ULONG port;
    ULONG up;
    ULONG d1;
    ULONG d2;
    ULONG x;
    const TBT_PCIHP_EVENT *e;
    ULONG lo;
    ULONG hi;

    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 1, 0);
    d2 = mswport(up, 2, 6, 1, NEVER);
    x = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0x4UL);   /* 64 KiB, 64-bit */
    m.N[x].Bar[1] = 0x00000001UL;   /* its upper half, stale */
    mbar(x, 2, 0x1000UL, 0);
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "dock: init");
    run(500);
    CHECK_EQ(m.Writes, 0, "dock: an empty slot, nothing written");
    m.N[port].CardIn = 1;
    m.N[port].CardAt = m.Now;
    m.N[d1].LaAt = m.Now + 1700;    /* well after the slot's link */
    run(m.Now + 9000);
    CHECK(m.N[port].FirstBelow != NEVER, "dock: the slot's bus read");
    CHECK(m.N[port].FirstBelow >= 500 + 50 + TBT_PCIHP_LINK_MS,
          "dock: nothing below the slot before 100 ms of Link Active");
    CHECK(m.N[d1].FirstBelow >= m.N[d1].LaAt + TBT_PCIHP_LINK_MS,
          "dock: nothing below a Downstream Port before 100 ms of its link");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "dock: one placed");
    CHECK_EQ(count(TBT_PCIHP_EV_REFUSED), 0, "dock: none refused");
    e = find(TBT_PCIHP_EV_PLACED, XHCI_TBT_NO_BDF);
    if (e != NULL) {
        CHECK_EQ(e->Bdf, bdfOf(x), "dock: the xHCI's location");
        CHECK_EQ(e->Start, 1, "dock: the xHCI is the host's to start");
        CHECK_EQ(e->Class, CLS_XHCI, "dock: its class");
        CHECK_EQ(e->Id, 0x15B51022UL, "dock: its identity");
        CHECK(e->Generation != 0, "dock: a generation");
        CHECK_EQ(e->Port, PORT_BDF, "dock: its port");
    }
    lo = (m.N[d1].Mem & 0xFFF0UL) << 16;
    hi = (((m.N[d1].Mem >> 16) & 0xFFF0UL) << 16) | 0xFFFFFUL;
    CHECK(placedIn(x, lo, hi), "dock: the xHCI's BARs in its port's window");
    CHECK(lo >= WIN_LO && hi <= WIN_HI, "dock: the window in the slot's");
    CHECK_EQ(m.N[x].Bar[1], 0, "dock: a 64-bit BAR's upper half 0");
    CHECK(apart(x, x), "dock: the xHCI's BARs apart");
    CHECK_EQ(m.N[x].Cmd & 0x7UL, 0, "dock: Memory Space and Bus Master off");
    CHECK_EQ(m.N[x].Cmd & 0x400UL, 0x400UL, "dock: Interrupt Disable set");
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "dock: placed");
    CHECK_EQ((m.N[d2].Buses >> 8) & 0xFFUL, ((m.N[d2].Buses >> 16) & 0xFFUL),
             "dock: the empty port numbered with its bus empty");
    CHECK(((m.N[d2].Buses >> 8) & 0xFFUL) != 0,
          "dock: the empty port numbered at the last try");

    /* Removal: the card taken out. */
    m.N[port].CardIn = 0;
    run(m.Now + 1500);
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "dock: gone when taken out");
    e = find(TBT_PCIHP_EV_GONE, XHCI_TBT_NO_BDF);
    if (e != NULL) {
        CHECK_EQ(e->Generation, evs[0].Generation,
                 "dock: gone with its generation");
    }
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_EMPTY, "dock: empty again");
}

/* Functions straight on the slot's bus (tbt_brnum.c's NONE): an EHCI, a
   UHCI and an NVMe function, all placed and told, only the EHCI started. */
static VOID testNone(VOID)
{
    ULONG port;
    ULONG e1;
    ULONG u1;
    ULONG nv;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    e1 = madd(port, 0, 0, 0x24CD8086UL, CLS_EHCI, 0);
    m.N[e1].Header |= 0x800000UL;   /* multi-function */
    mbar(e1, 0, 0x400UL, 0);
    u1 = madd(port, 0, 1, 0x24C28086UL, CLS_UHCI, 0);
    mbar(u1, 4, 0x20UL, 1UL);       /* an I/O BAR */
    nv = madd(port, 0, 2, 0xA8041234UL, CLS_NVME, 0);
    mbar(nv, 0, 0x4000UL, 0x4UL);
    mbar(nv, 2, 0x200000UL, 0);     /* 2 MiB */
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "none: init");
    run(3000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 3, "none: three told");
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(e1));
    CHECK(e != NULL && e->Start == 1, "none: the EHCI started");
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(u1));
    CHECK(e != NULL && e->Start == 0, "none: the UHCI told, not started");
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(nv));
    CHECK(e != NULL && e->Start == 0, "none: the NVMe told, not started");
    CHECK(placedIn(e1, WIN_LO, WIN_HI) && placedIn(nv, WIN_LO, WIN_HI),
          "none: in the slot's window");
    CHECK(apart(e1, nv) && apart(nv, nv), "none: apart");
    CHECK_EQ(m.N[u1].Bar[4], 0, "none: the I/O BAR not written");
    CHECK_EQ(m.N[nv].Cmd & 0x407UL, 0x400UL, "none: NVMe left off");
}

/* A slot with a power controller and no Link Active: the power-on
   command, then nothing below for 1.1 s after it. */
static VOID testPowerOn(VOID)
{
    ULONG port;
    ULONG x;

    mreset();
    port = mport(1, 0);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "power: init");
    run(1000);
    CHECK_EQ(m.CmdWrites, 0, "power: no command on an empty slot");
    m.N[port].CardIn = 1;
    m.N[port].CardAt = m.Now;
    run(m.Now + 5000);
    CHECK(m.CmdWrites >= 1, "power: a command");
    CHECK_EQ(m.CmdVal[0] & 0x0700UL, 0x0100UL,
             "power: power on, indicator on");
    CHECK(m.N[port].FirstBelow >= m.CmdAt[0] + TBT_PCIHP_NOLINK_MS,
          "power: nothing below before 1.1 s after the power-on command");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "power: placed");
}

/* The attention button: the window, its cancel, the stop, the host's
   answers, the power off and the indicator after it, ejected. */
static VOID testButton(VOID)
{
    ULONG port;
    ULONG x;
    ULONG n0;
    ULONG gen;
    ULONG c;
    ULONG k;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "button: init");
    run(4000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "button: placed");
    e = find(TBT_PCIHP_EV_PLACED, XHCI_TBT_NO_BDF);
    gen = e != NULL ? e->Generation : 0;
    c = m.CmdWrites;
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOP_WINDOW, "button: the window");
    CHECK_EQ(m.CmdVal[c] & 0x0300UL, 0x0200UL, "button: the indicator blinks");
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "button: cancelled");
    CHECK_EQ(m.N[port].SlotCtl & 0x0300UL, 0x0100UL,
             "button: the indicator on again");
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 0, "button: nothing stopped");
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    run(m.Now + TBT_PCIHP_WINDOW_MS + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOPPING, "button: stopping");
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "button: the stop asked");
    run(m.Now + 5000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0,
             "button: no power off before the host's answer");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen + 7), 0,
             "button: an answer naming another generation ignored");
    CHECK_EQ(hp.StaleAnswers, 1, "button: and counted");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 1, "button: the answer");
    c = m.CmdWrites;
    run(m.Now + 200);
    CHECK(m.CmdWrites > c, "button: the power-off command");
    m.Now += 200;
    kick();
    CHECK_EQ(m.CmdWrites, c + 1, "button: no indicator command within 1 s");
    CHECK_EQ(m.CmdVal[c] & 0x0700UL, 0x0600UL,
             "button: power off, the indicator left blinking");
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "button: gone at the power off");
    run(m.Now + 3000);
    CHECK(m.CmdWrites > c + 1, "button: the indicator's own command");
    CHECK(m.CmdAt[c + 1] >= m.CmdAt[c] + TBT_PCIHP_POWEROFF_MS,
          "button: the indicator 1 s after the power off");
    CHECK_EQ(m.CmdVal[c + 1] & 0x0700UL, 0x0700UL, "button: indicator off");
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_EJECTED, "button: ejected");
    n0 = m.CmdWrites;
    run(m.Now + 20000);
    CHECK_EQ(m.CmdWrites, n0, "button: ejected, not powered again");
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL, "button: still off");
    /* The button again: powered on, placed again. */
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 6000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "button: powered by the button");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "button: placed again");
    for (k = 0; k < nev; k++) {
        if (evs[k].Kind == TBT_PCIHP_EV_PLACED && k > 0) {
            CHECK(evs[k].Generation != gen, "button: a new generation");
        }
    }
}

/* A function not started that the host claims is asked its stop by the
   button and holds the slot's power; one not claimed is not asked. */
static VOID testButtonClaim(VOID)
{
    ULONG port;
    ULONG n;
    ULONG x;
    ULONG gn;
    ULONG gx;
    ULONG claim;
    const TBT_PCIHP_EVENT *e;

    for (claim = 0; claim < 2; claim++) {
        mreset();
        port = mport(1, 1);
        n = madd(port, 0, 0, 0xA808144DUL, CLS_NVME, 0);
        mbar(n, 0, 0x4000UL, 0x4UL);
        m.N[port].CardIn = 1;
        CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "claim: init");
        run(4000);
        e = find(TBT_PCIHP_EV_PLACED, bdfOf(n));
        CHECK(e != NULL && e->Start == 0, "claim: told, not started");
        gn = e != NULL ? e->Generation : 0;
        CHECK_EQ(TbtPciHpClaim(&hp, bdfOf(n), gn + 7), 0,
                 "claim: another generation");
        if (claim) {
            CHECK_EQ(TbtPciHpClaim(&hp, bdfOf(n), gn), 1, "claim: taken");
        }
        m.N[port].SlotSta |= 0x1UL;
        run(m.Now + TBT_PCIHP_WINDOW_MS + 3000);
        CHECK_EQ(count(TBT_PCIHP_EV_STOP), claim, "claim: the stop asked");
        CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, claim ? 0UL : 0x0400UL,
                 "claim: power kept only while a stop is owed");
        if (claim) {
            run(m.Now + 60000);
            CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0,
                     "claim: still powered with no answer");
            CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(n), gn), 1,
                     "claim: the answer");
            run(m.Now + 3000);
            CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL,
                     "claim: powered off after it");
        }
        CHECK_EQ(TbtPciHpClaim(&hp, bdfOf(n), gn), 0, "claim: gone");
    }

    /* A claim while the port is stopping for another function. */
    mreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    m.N[x].Header |= 0x800000UL;
    mbar(x, 0, 0x10000UL, 0);
    n = madd(port, 0, 1, 0xA808144DUL, CLS_NVME, 0);
    mbar(n, 0, 0x4000UL, 0x4UL);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "claim late: init");
    run(4000);
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(x));
    gx = e != NULL ? e->Generation : 0;
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(n));
    gn = e != NULL ? e->Generation : 0;
    CHECK_EQ(TbtPciHpClaim(&hp, bdfOf(x), gx), 0,
             "claim late: a started function is not claimed");
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + TBT_PCIHP_WINDOW_MS + 1000);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "claim late: the xHCI asked");
    CHECK_EQ(TbtPciHpClaim(&hp, bdfOf(n), gn), 1, "claim late: taken");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gx), 1, "claim late: xHCI done");
    run(m.Now + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 2, "claim late: the claimed one asked");
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "claim late: still powered");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(n), gn), 1, "claim late: its answer");
    run(m.Now + 3000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL, "claim late: off");
}

/* The button's press whose Slot Status clear fails: the bit still latched
   at the next look is the same press, so the ejection it began is not
   cancelled; a press after a clear that held still cancels. */
static VOID testButtonClearFails(VOID)
{
    ULONG port;
    ULONG x;
    ULONG s;

    mreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "abclear: init");
    run(4000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "abclear: placed");
    s = m.N[port].StaWrites;
    m.N[port].FailSta = 2;
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOP_WINDOW, "abclear: the window");
    CHECK(m.N[port].StaWrites > s, "abclear: a clear made");
    CHECK_EQ(m.N[port].SlotSta & 0x1UL, 0x1UL, "abclear: the clear failed");
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOP_WINDOW,
             "abclear: still latched, not a second press");
    run(m.Now + 1000);
    CHECK_EQ(m.N[port].SlotSta & 0x1UL, 0, "abclear: cleared at last");
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOP_WINDOW,
             "abclear: the clear that held not a press");
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED,
             "abclear: a press after it cancels");
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 0, "abclear: nothing stopped");

    /* A clear that fails once, the window let run: the ejection goes on. */
    m.N[port].FailSta = 1;
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOP_WINDOW,
             "abclear: the window again");
    run(m.Now + TBT_PCIHP_WINDOW_MS + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOPPING,
             "abclear: stopping, not cancelled");
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "abclear: the stop asked");

    /* A clear answered failed that took effect: the bit read clear at the
       next look, the press forgotten, so that the next press cancels. */
    mreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "abclear: init 2");
    run(4000);
    /* No Command Completed, so that the next look reads no event at all. */
    m.N[port].NoCC = 1;
    m.N[port].StaLies = 1;
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOP_WINDOW,
             "abclear: the window, a clear answered failed");
    run(m.Now + 1000);
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED,
             "abclear: the next press cancels");
}

/* An ejected card taken out and put back: powered as any card. */
static VOID testEjectReinsert(VOID)
{
    ULONG port;
    ULONG x;
    ULONG gen;

    mreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "eject: init");
    run(4000);
    gen = nev != 0 ? evs[0].Generation : 0;
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + TBT_PCIHP_WINDOW_MS + 2000);
    (VOID)TbtPciHpStopped(&hp, bdfOf(x), gen);
    run(m.Now + 4000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_EJECTED, "eject: ejected");
    m.N[port].CardIn = 0;
    run(m.Now + 2000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_EMPTY, "eject: taken out");
    m.N[port].CardIn = 1;
    m.N[port].CardAt = m.Now;
    run(m.Now + 6000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "eject: put back, powered");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "eject: placed again");
}

/* Command Completed never set: the next command waits its second. */
static VOID testCommandWait(VOID)
{
    ULONG port;
    ULONG x;
    ULONG c;

    mreset();
    port = mport(1, 1);
    m.N[port].NoCC = 1;
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "cc: init");
    run(5000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "cc: placed");
    c = m.CmdWrites;
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 300);
    m.N[port].SlotSta |= 0x1UL;
    kick();
    CHECK_EQ(m.CmdWrites, c + 1, "cc: no command while one runs");
    run(m.Now + 3000);
    CHECK(m.CmdWrites >= c + 2, "cc: blink, then on again");
    CHECK(m.CmdAt[c + 1] >= m.CmdAt[c] + TBT_PCIHP_CMD_MS,
          "cc: the next command 1 s after one not completed");
}

/* A function answering Configuration Request Retry Status for a while:
   placed at a later try; one that never answers refused after six. */
static VOID testRetry(VOID)
{
    ULONG port;
    ULONG x;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    m.N[x].CrsUntil = 1400;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "retry: init");
    run(6000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "retry: placed at a later try");
    CHECK(hp.Port[0].Tries == 0, "retry: the tries ended");

    mreset();
    port = mport(0, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    m.N[x].CrsUntil = NEVER;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "retry: init 2");
    run(20000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "retry: never ready, not placed");
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_TRIES,
          "retry: refused after the tries");
    CHECK_EQ(hp.Port[0].Attempts, TBT_PCIHP_TRIES, "retry: six attempts");
    CHECK_EQ(m.N[x].Writes, 0, "retry: nothing written to it");
    run(m.Now + 20000);
    CHECK_EQ(count(TBT_PCIHP_EV_REFUSED), 1, "retry: refused once");
    m.N[x].CrsUntil = 0;
    kick();
    run(m.Now + 6000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "retry: a kick tries again");
}

/* A PCI bridge (no PCI Express capability) that answers before the
   controller behind it: undone at the first tries, then placed once. */
static VOID testLateBehindBridge(VOID)
{
    ULONG port;
    ULONG br;
    ULONG x;

    mreset();
    port = mport(0, 1);
    br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Pf = 0x0000FFF0UL;
    x = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[x].AppearAt = 1300;
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "late: init");
    run(8000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "late: placed once");
    CHECK(placedIn(x, WIN_LO, WIN_HI), "late: in the slot's window");
    CHECK(((m.N[br].Buses >> 8) & 0xFFUL) == 2, "late: the bridge numbered");
}

/* A Downstream Port that does not report Link Active: 1.1 s from the
   first attempt that reached it. */
static VOID testNoReportBelow(VOID)
{
    ULONG port;
    ULONG up;
    ULONG d1;
    ULONG x;

    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 0, 0);
    x = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "noreport: init");
    run(9000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "noreport: placed");
    CHECK(m.N[d1].FirstBelow >= m.N[d1].FirstAccess + TBT_PCIHP_NOLINK_MS,
          "noreport: nothing below before 1.1 s after it was reached");
}

/* A Downstream Port whose link drops while it settles: refused, nothing
   below it touched. */
static VOID testLinkDrop(VOID)
{
    ULONG port;
    ULONG up;
    ULONG d1;
    ULONG x;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 1, 0);
    x = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    m.N[d1].LaAt = 0;
    /* The first attempt, at 1100 (the slot's link read at the look of
       1000), starts its guard; dropped before the next. */
    m.N[d1].LaDropAt = 1150;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "drop: init");
    run(20000);
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_LINK, "drop: refused");
    CHECK_EQ(m.N[d1].FirstBelow, NEVER, "drop: nothing below it");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "drop: nothing placed");
    CHECK(hp.Port[0].Attempts < 20, "drop: the attempts bounded");
    CHECK_EQ(m.N[up].Buses & 0x00FFFF00UL, 0,
             "drop: the numbering rolled back");
}

/* An endpoint that is not this handle's below a new chain. */
static VOID testForeign(VOID)
{
    ULONG port;
    ULONG br;
    ULONG x;
    ULONG pass;
    const TBT_PCIHP_EVENT *e;

    for (pass = 0; pass < 3; pass++) {
        mreset();
        port = mport(0, 1);
        br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
        m.N[br].Pf = 0x0000FFF0UL;
        x = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
        mbar(x, 0, 0x10000UL, 0);
        m.N[x].Cmd = pass == 0 ? 0x1UL : pass == 1 ? 0x4UL : 0x2UL;
        m.N[port].CardIn = 1;
        CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "foreign: init");
        run(8000);
        CHECK_EQ(m.N[x].Writes, 0, "foreign: not one write to it");
        CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "foreign: nothing told");
        e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
        CHECK(e != NULL, "foreign: the port refused");
        if (e != NULL && pass < 2) {
            CHECK_EQ(e->Why, TBT_PCIHP_WHY_FOREIGN,
                     "foreign: I/O Space or Bus Master: the go callback");
            CHECK_EQ(e->Outcome, XHCI_TBT_BRNUM_STALE, "foreign: STALE");
            CHECK_EQ(m.N[br].Buses & 0x00FFFF00UL, 0,
                     "foreign: the numbering rolled back");
        }
        if (e != NULL && pass == 2) {
            CHECK_EQ(e->WinOutcome, XHCI_TBT_BRWIN_ACTIVE,
                     "foreign: Memory Space: tbt_brnum.c's ACTIVE");
            CHECK(((m.N[br].Buses >> 8) & 0xFFUL) != 0,
                  "foreign: the bus numbers kept");
        }
    }
}

/* A chain numbered before (tbt_brnum.c's NUMBERED): a firmware-placed
   function with a BAR above 1 MiB (D1) and a new function beside it. */
static VOID testKept(VOID)
{
    ULONG port;
    ULONG br;
    ULONG a;
    ULONG b;
    ULONG c;

    mreset();
    port = mport(0, 1);
    br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Buses = 0x00080201UL;
    m.N[br].Mem = 0xA0F0A000UL;     /* A0000000-A0FFFFFF */
    m.N[br].Pf = 0x0000FFF0UL;
    a = madd(br, 0, 0, 0x11112222UL, CLS_NVME, 0);
    mbar(a, 0, 0x400000UL, 0);      /* 4 MiB */
    m.N[a].Bar[0] = 0xA0000000UL;
    b = madd(br, 1, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(b, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "kept: init");
    run(6000);
    CHECK_EQ(m.N[br].Buses, 0x00080201UL, "kept: bus numbers left");
    CHECK_EQ(m.N[br].Mem, 0xA0F0A000UL, "kept: the window left");
    CHECK_EQ(m.N[a].Bar[0], 0xA0000000UL, "kept: the placed BAR left");
    CHECK(placedIn(b, 0xA0000000UL, 0xA0FFFFFFUL), "kept: the new placed");
    CHECK(apart(a, b), "kept: apart from a BAR above 1 MiB (D1)");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2,
             "kept: both told, the one placed before too");

    /* A kept window of 1 MiB, half of it held: a new function of 1 MiB
       does not fit and is left unplaced, never written; one of 4 KiB
       beside it placed. */
    mreset();
    port = mport(0, 1);
    br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Buses = 0x00080201UL;
    m.N[br].Mem = 0xA000A000UL;     /* A0000000-A00FFFFF */
    m.N[br].Pf = 0x0000FFF0UL;
    a = madd(br, 0, 0, 0x11112222UL, CLS_NVME, 0);
    mbar(a, 0, 0x80000UL, 0);
    m.N[a].Bar[0] = 0xA0000000UL;
    b = madd(br, 1, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(b, 0, 0x100000UL, 0);
    c = madd(br, 2, 0, 0x24CD8086UL, CLS_EHCI, 0);
    mbar(c, 0, 0x1000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "kept: init 2");
    run(6000);
    CHECK_EQ(m.N[b].Bar[0], 0, "kept: the one that does not fit not written");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(b)) == NULL,
          "kept: the one that does not fit not told");
    CHECK(placedIn(c, 0xA0080000UL, 0xA00FFFFFUL),
          "kept: the small one placed in what is free");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(c)) != NULL, "kept: and told");
}

/* Kept chains that do not hold together: refused, nothing written. */
static VOID testKeptBad(VOID)
{
    ULONG port;
    ULONG b1;
    ULONG b2;
    ULONG pass;
    const TBT_PCIHP_EVENT *e;

    for (pass = 0; pass < 4; pass++) {
        mreset();
        port = mport(0, 1);
        b1 = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
        b2 = madd(port, 1, 0, 0x12341b21UL, CLS_BRIDGE, 1);
        m.N[b1].Buses = 0x00030201UL;
        m.N[b2].Buses = 0x00050401UL;
        m.N[b1].Mem = 0xA0F0A000UL;
        m.N[b2].Mem = 0xA1F0A100UL;
        m.N[b1].Pf = 0x0000FFF0UL;
        m.N[b2].Pf = 0x0000FFF0UL;
        if (pass == 0) {
            m.N[b2].Mem = 0xA1F0A080UL;     /* overlaps its sibling's */
        } else if (pass == 1) {
            m.N[b2].Mem = 0xB1F0B100UL;     /* outside the port's */
        } else if (pass == 2) {
            m.N[b2].Buses = 0x00050301UL;   /* buses overlap */
        } else {
            m.N[b2].Pf = 0xA1F0A0F1UL;      /* prefetchable over memory */
            m.N[b2].Mem = 0x0000FFF0UL;
        }
        (VOID)madd(b1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
        mbar(m.Count - 1, 0, 0x10000UL, 0);
        m.N[port].CardIn = 1;
        CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "keptbad: init");
        run(6000);
        e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
        CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_CHAIN,
              "keptbad: refused before anything is sized");
        CHECK_EQ(m.Writes, 0, "keptbad: nothing written");
    }
}

/* A BAR that does not fit the slot's window: nothing placed, every BAR as
   it was. */
static VOID testNoFit(VOID)
{
    ULONG port;
    ULONG x;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    m.N[port].Mem = 0xA000A000UL;   /* 1 MiB */
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x200000UL, 0);
    m.N[x].Bar[0] = 0;
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "nofit: init");
    run(6000);
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_PLACE, "nofit: refused");
    CHECK_EQ(m.N[x].Bar[0], 0, "nofit: never written (D2)");
    CHECK_EQ(m.N[x].Cmd, 0, "nofit: Command as it was");
}

/* A function whose writes do not hold: written back, not told. */
static VOID testNoHold(VOID)
{
    ULONG port;
    ULONG x;
    ULONG y;

    mreset();
    port = mport(0, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    m.N[x].Header |= 0x800000UL;
    mbar(x, 0, 0x10000UL, 0);
    y = madd(port, 0, 1, 0x24CD8086UL, CLS_EHCI, 0);
    mbar(y, 0, 0x400UL, 0);
    m.N[y].NoHold = 1;
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "nohold: init");
    run(6000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "nohold: the other told");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(x)) != NULL, "nohold: the xHCI");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(y)) == NULL,
          "nohold: the one whose BAR does not hold not told");
    CHECK_EQ(m.N[y].Bar[0], 0, "nohold: its BAR as it was");
    CHECK_EQ(m.N[y].Cmd, 0, "nohold: its Command as it was");
    CHECK(placedIn(x, WIN_LO, WIN_HI), "nohold: the xHCI placed");
}

/* Removal by identity: a function swapped between two looks is gone and
   the new one placed. */
static VOID testSwap(VOID)
{
    ULONG port;
    ULONG x;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "swap: init");
    run(4000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "swap: placed");
    m.N[x].SwapId = 0x99991022UL;
    m.N[x].SwapAt = m.Now + 10;
    m.N[x].Bar[0] = 0;
    run(m.Now + 4000);
    e = find(TBT_PCIHP_EV_GONE, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Id == 0x15B51022UL, "swap: the old one gone");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "swap: the new one placed");
    if (nev != 0) {
        CHECK_EQ(evs[nev - 1].Id, 0x99991022UL, "swap: with its identity");
    }
}

/* A switch whose one Downstream Port's link comes up only at the last try,
   its controller absent a while after: the last try not completed, the
   tries counted afresh past the guard, the controller placed once. */
static VOID testLastTryBranch(VOID)
{
    ULONG port;
    ULONG up;
    ULONG d1;
    ULONG d2;
    ULONG x;

    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 1, 4000);
    x = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[x].AppearAt = 4400;
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "lasttry: init");
    run(20000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "lasttry: placed once");
    CHECK_EQ(count(TBT_PCIHP_EV_REFUSED), 0, "lasttry: not refused");
    CHECK(m.N[d1].FirstBelow >= 4000 + TBT_PCIHP_LINK_MS,
          "lasttry: nothing below before its guard ended");
    CHECK(hp.Port[0].Attempts > TBT_PCIHP_TRIES,
          "lasttry: more attempts than six tries");

    /* The branch's guard passed at the third try, its controller answering
       Configuration Request Retry Status two seconds more: six tries of its
       own. */
    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 1, 2500);
    d2 = mswport(up, 2, 6, 1, NEVER);
    x = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[x].CrsUntil = 4700;
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "midtry: init");
    run(20000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "midtry: placed");
    CHECK_EQ(count(TBT_PCIHP_EV_REFUSED), 0, "midtry: not refused");
    CHECK(((m.N[d2].Buses >> 8) & 0xFFUL) != 0,
          "midtry: the empty port numbered");
}

/* A chain kept from before whose bridge forwards with BARs of its own that
   read 0: nothing new on its bus; what is behind it placed. */
static VOID testKeptForwarding(VOID)
{
    ULONG port;
    ULONG br;
    ULONG a;
    ULONG b;

    mreset();
    port = mport(0, 1);
    br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Header |= 0x800000UL;
    m.N[br].Buses = 0x00080201UL;
    m.N[br].Mem = 0xA0F0A000UL;
    m.N[br].Pf = 0x0000FFF0UL;
    m.N[br].Cmd = 0x6UL;
    mbar(br, 0, 0x1000UL, 0);
    a = madd(port, 0, 1, 0x24CD8086UL, CLS_EHCI, 0);
    mbar(a, 0, 0x400UL, 0);
    b = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(b, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "keptfwd: init");
    run(6000);
    CHECK_EQ(m.N[a].Bar[0], 0, "keptfwd: nothing placed beside it");
    CHECK_EQ(m.N[a].Writes, 0, "keptfwd: nothing written beside it");
    CHECK_EQ(m.N[br].Writes, 0, "keptfwd: the bridge never paused");
    CHECK(placedIn(b, 0xA0000000UL, 0xA0FFFFFFUL),
          "keptfwd: behind it placed");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "keptfwd: one told");
}

/* A bridge numbered by this pass with a BAR of its own: paused, placed,
   its forwarding put back after; and when its BAR does not hold, left off
   and the pass refused. */
static VOID testBridgeBar(VOID)
{
    ULONG port;
    ULONG br;
    ULONG x;
    ULONG pass;
    const TBT_PCIHP_EVENT *e;

    for (pass = 0; pass < 2; pass++) {
        mreset();
        port = mport(0, 1);
        br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
        m.N[br].Pf = 0x0000FFF0UL;
        mbar(br, 0, 0x4000UL, 0);
        m.N[br].NoHold = pass;
        x = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
        mbar(x, 0, 0x10000UL, 0);
        m.N[port].CardIn = 1;
        CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "bridgebar: init");
        run(6000);
        if (pass == 0) {
            CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "bridgebar: placed");
            CHECK(placedIn(br, WIN_LO, WIN_HI), "bridgebar: its own BAR");
            CHECK(apart(br, br), "bridgebar: apart");
            CHECK_EQ(m.SizedDecoding, 0,
                     "bridgebar: no BAR sized while it decodes");
            CHECK_EQ(m.N[br].Cmd & 0x6UL, 0x6UL,
                     "bridgebar: its forwarding put back");
            CHECK((m.N[br].Bar[0] < ((m.N[br].Mem & 0xFFF0UL) << 16)) ||
                  (m.N[br].Bar[0] > ((((m.N[br].Mem >> 16) & 0xFFF0UL)
                                      << 16) | 0xFFFFFUL)),
                  "bridgebar: its BAR outside its own window");
        } else {
            e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
            CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_PLACE,
                  "bridgebar: refused");
            CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "bridgebar: none told");
            CHECK_EQ(m.N[br].Cmd & 0x6UL, 0, "bridgebar: left off");
            CHECK_EQ(m.N[x].Bar[0], 0, "bridgebar: the endpoint not written");
        }
    }
}

/* An endpoint on the slot's bus that decodes inside the window: the bus
   left alone, nothing written to it or beside it. */
static VOID testDecodes(VOID)
{
    ULONG port;
    ULONG a;
    ULONG b;

    mreset();
    port = mport(0, 1);
    a = madd(port, 0, 0, 0x24CD8086UL, CLS_EHCI, 0);
    m.N[a].Header |= 0x800000UL;
    mbar(a, 0, 0x400UL, 0);
    m.N[a].Bar[0] = 0xA0000000UL;
    m.N[a].Cmd = 0x2UL;
    b = madd(port, 0, 1, 0x15B51022UL, CLS_XHCI, 0);
    mbar(b, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "decodes: init");
    run(6000);
    CHECK_EQ(m.N[a].Writes, 0, "decodes: not written");
    CHECK_EQ(m.N[b].Writes, 0, "decodes: nothing beside it written");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "decodes: nothing told");
    CHECK(find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF) != NULL,
          "decodes: the port refused");
}

/* The review's cases. A dock of three Downstream Ports, an endpoint with Bus
   Master set behind the third: the accessors still track it after the
   probes of absent functions on every bus. */
static VOID testTracking(VOID)
{
    ULONG port;
    ULONG up;
    ULONG d[3];
    ULONG x[3];
    ULONG k;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    for (k = 0; k < 3; k++) {
        d[k] = mswport(up, k + 1, 6, 1, 0);
        x[k] = madd(d[k], 0, 0, 0x15B51022UL + k, CLS_XHCI, 0);
        mbar(x[k], 0, 0x10000UL, 0);
    }
    m.N[x[2]].Cmd = 0x4UL;
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "track: init");
    run(20000);
    CHECK_EQ(m.N[x[2]].Writes, 0, "track: the third endpoint never written");
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_FOREIGN,
          "track: refused for the endpoint not its");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "track: nothing told");
}

/* A Downstream Port whose Link Capabilities cannot be read: no access below
   it, the arrival refused. */
static VOID testGuardUnread(VOID)
{
    ULONG port;
    ULONG up;
    ULONG d1;
    ULONG x;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 1, 0);
    m.N[d1].FailReadOff = CAP + 0x0CUL;
    x = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "unread: init");
    run(20000);
    CHECK_EQ(m.N[d1].FirstBelow, NEVER, "unread: nothing below it");
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_ACCESS, "unread: refused");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "unread: nothing told");
}

/* A new bridge whose own BAR's sizing cannot put its value back: left with
   Memory Space and Bus Master off, the pass refused. */
static VOID testBridgeStuck(VOID)
{
    ULONG port;
    ULONG br;
    ULONG x;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Pf = 0x0000FFF0UL;
    mbar(br, 0, 0x4000UL, 0);
    m.N[br].StuckFrom = 2;          /* tbt_brnum.c's sizing first, then ours */
    x = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "stuck: init");
    run(6000);
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_PLACE, "stuck: refused");
    CHECK_EQ(m.N[br].Cmd & 0x6UL, 0, "stuck: the bridge left off");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "stuck: nothing told");

    /* The sizing's write back fails once, the undo's holds: its own
       transaction failed all the same, so it is left off. */
    mreset();
    port = mport(0, 1);
    br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Pf = 0x0000FFF0UL;
    mbar(br, 0, 0x4000UL, 0);
    m.N[br].FailBackAt = 2;
    x = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "stuck: init 2");
    run(6000);
    CHECK(m.N[br].FailedBack, "stuck: the write back failed once");
    CHECK_EQ(m.N[br].Bar[0], 0, "stuck: the undo put it back");
    CHECK_EQ(m.N[br].Cmd & 0x6UL, 0, "stuck: left off all the same");

    /* Its pause fails (tbt_brnum.c's write of its forwarding the first
       Command write, the pause the second), the undo's holds: left off. */
    mreset();
    port = mport(0, 1);
    br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Pf = 0x0000FFF0UL;
    mbar(br, 0, 0x4000UL, 0);
    m.N[br].FailCmdAt = 2;
    x = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "stuck: init 3");
    run(6000);
    CHECK(m.N[br].CmdWritesTo > 2, "stuck: the undo written after the pause");
    CHECK_EQ(m.N[br].Cmd & 0x6UL, 0, "stuck: a failed pause left off");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "stuck: nothing told, again");
}

/* A function replaced between a BAR's sizing and its write back: nothing
   written to the new one. */
static VOID testSwapInSizing(VOID)
{
    ULONG port;
    ULONG x;

    mreset();
    port = mport(0, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[x].SwapId = 0x99991022UL;
    m.N[x].SwapOnOnes = 1;
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "swapsize: init");
    run(6000);
    CHECK(m.N[x].Swapped, "swapsize: replaced in the sizing");
    CHECK_EQ(m.N[x].AfterSwap, 0, "swapsize: nothing written to the new one");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "swapsize: nothing told");
}

/* A look again of a placed dock. A function that came since behind a
   Downstream Port whose window has room: placed and told once, the one told
   before neither written nor told again, the watched port's guard first.
   A Downstream Port whose link came up since, its controller answering
   Configuration Request Retry Status a while: its guard kept, the tries
   not run out, and, its window closed on a chain kept as it is, its
   controller not placed and nothing written to it (no window is written on
   a kept chain). Then functions on the slot's own bus looked at again:
   nothing written. */
static VOID testLookAgain(VOID)
{
    ULONG port;
    ULONG up;
    ULONG d1;
    ULONG d2;
    ULONG x1;
    ULONG x1b;
    ULONG x2;
    ULONG w;
    ULONG at;
    ULONG nv;

    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 1, 0);
    d2 = mswport(up, 2, 6, 1, NEVER);
    x1 = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    m.N[x1].Header |= 0x800000UL;
    mbar(x1, 0, 0x10000UL, 0);
    x1b = madd(d1, 0, 1, 0x24CD8086UL, CLS_EHCI, 0);
    mbar(x1b, 0, 0x400UL, 0);
    m.N[x1b].AppearAt = NEVER;
    x2 = madd(d2, 0, 0, 0x24CD8086UL, CLS_EHCI, 0);
    mbar(x2, 0, 0x400UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "again: init");
    run(10000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "again: the first placed");
    w = m.N[x1].Writes;
    m.N[x1b].AppearAt = m.Now;
    at = m.Now;
    kick();
    run(m.Now + 6000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "again: the new one placed once");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(x1b)) != NULL, "again: the EHCI");
    CHECK(apart(x1, x1b), "again: apart from the one told before");
    CHECK_EQ(m.N[x1].Writes, w, "again: the one told before not written");
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "again: placed");
    CHECK(m.N[x1b].FirstAccess >= at + TBT_PCIHP_LINK_MS,
          "again: the watched port's guard first");

    m.N[d2].LaAt = m.Now + 50;
    m.N[x2].CrsUntil = m.Now + 1700;
    at = m.Now;
    m.Now += 100;
    kick();
    run(m.Now + 10000);
    CHECK_EQ(count(TBT_PCIHP_EV_REFUSED), 0, "again: the tries not run out");
    CHECK(m.N[d2].FirstBelow >= at + 50 + TBT_PCIHP_LINK_MS,
          "again: nothing below the new port before its guard");
    CHECK_EQ(m.N[x2].Writes, 0, "again: behind a closed kept window, untouched");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "again: and not told");
    CHECK_EQ(m.N[x1].Writes, w, "again: the first still not written");

    mreset();
    port = mport(0, 1);
    nv = madd(port, 0, 0, 0xA8041234UL, CLS_NVME, 0);
    mbar(nv, 0, 0x4000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "again: init 2");
    run(4000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "again: the NVMe told");
    w = m.N[nv].Writes;
    kick();
    run(m.Now + 6000);
    CHECK_EQ(m.N[nv].Writes, w, "again: on its own bus, not written again");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "again: not told again");
}

/* Slot Control writes that fail: no state entered until a command holds. */
static VOID testCommandFails(VOID)
{
    ULONG port;
    ULONG x;

    mreset();
    port = mport(1, 0);
    m.N[port].FailCtl = 2;
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "ctlfail: init");
    run(500);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_EMPTY,
             "ctlfail: not powering while the command fails");
    run(m.Now + 8000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "ctlfail: powered at last");
    CHECK(m.N[port].FirstBelow >= m.N[port].PowerAt + TBT_PCIHP_NOLINK_MS,
          "ctlfail: the guard from the command that held");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "ctlfail: placed");

    /* Writes that answer done and do not hold: the same. */
    mreset();
    port = mport(1, 0);
    m.N[port].IgnoreCtl = 2;
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "ctlfail: init 2");
    run(500);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_EMPTY,
             "ctlfail: not powering while the command does not hold");
    run(m.Now + 8000);
    CHECK(m.N[port].FirstBelow >= m.N[port].PowerAt + TBT_PCIHP_NOLINK_MS,
          "ctlfail: the guard from the command that held, again");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "ctlfail: placed, again");
}

/* A host that does not read the events: no look until it does, nothing
   lost, a kick kept. */
static VOID testNoDrain(VOID)
{
    ULONG port;
    ULONG x;
    ULONG next;
    ULONG k;
    TBT_PCIHP_EVENT e;
    ULONG placed;
    ULONG gone;

    mreset();
    port = mport(0, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "nodrain: init");
    for (k = 0; k < 40; k++) {
        TbtPciHpWork(&hp, m.Now, 0, &next);
        m.Now += 100;
    }
    CHECK_EQ(hp.EventCount, 1, "nodrain: the placed event waits");
    m.N[port].CardIn = 0;
    for (k = 0; k < 40; k++) {
        TbtPciHpWork(&hp, m.Now, k == 0 ? 1UL : 0UL, &next);
        CHECK(next == m.Now || k != 0, "nodrain: called again at once");
        m.Now += 100;
    }
    CHECK_EQ(hp.EventCount, 1, "nodrain: no look while it waits");
    CHECK_EQ(hp.KickPending, 1, "nodrain: the kick kept");
    placed = 0;
    gone = 0;
    for (k = 0; k < 4; k++) {
        while (TbtPciHpEvent(&hp, &e)) {
            placed += e.Kind == TBT_PCIHP_EV_PLACED ? 1UL : 0UL;
            gone += e.Kind == TBT_PCIHP_EV_GONE ? 1UL : 0UL;
        }
        TbtPciHpWork(&hp, m.Now, 0, &next);
        m.Now += 1000;
    }
    CHECK_EQ(placed, 1, "nodrain: placed, read");
    CHECK_EQ(gone, 1, "nodrain: gone after it");
    CHECK_EQ(hp.EventsLost, 0, "nodrain: none lost");
}

/* The second review's cases. A function replaced inside tbt_brnum.c's own
   sizing, behind a bridge it numbers: nothing written to the new one. */
static VOID testSwapInNumbering(VOID)
{
    ULONG port;
    ULONG br;
    ULONG x;

    mreset();
    port = mport(0, 1);
    br = madd(port, 0, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Pf = 0x0000FFF0UL;
    x = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[x].SwapId = 0x99991022UL;
    m.N[x].SwapOnOnes = 1;
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "swapnum: init");
    run(6000);
    CHECK(m.N[x].Swapped, "swapnum: replaced in tbt_brnum.c's sizing");
    CHECK_EQ(m.N[x].AfterSwap, 0, "swapnum: nothing written to the new one");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "swapnum: nothing told");
}

/* A look again that meets a bridge not numbered beside a function told:
   refused, nothing written to either, what was told kept. A look again of a
   dock whose windows are all closed: nothing written to its bridges. */
static VOID testLookAgainReadOnly(VOID)
{
    ULONG port;
    ULONG nv;
    ULONG br;
    ULONG y;
    ULONG up;
    ULONG d1;
    ULONG x;
    ULONG w;
    ULONG wn;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    nv = madd(port, 0, 0, 0xA8041234UL, CLS_NVME, 0);
    mbar(nv, 0, 0x4000UL, 0);
    br = madd(port, 1, 0, 0x12341b21UL, CLS_BRIDGE, 1);
    m.N[br].Pf = 0x0000FFF0UL;
    m.N[br].AppearAt = NEVER;
    y = madd(br, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(y, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "readonly: init");
    run(4000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "readonly: the NVMe told");
    wn = m.N[nv].Writes;
    m.N[br].AppearAt = m.Now;
    kick();
    run(m.Now + 6000);
    CHECK_EQ(m.N[nv].Writes, wn, "readonly: the NVMe not written");
    CHECK_EQ(m.N[br].Writes, 0, "readonly: the bridge not numbered");
    CHECK_EQ(m.N[y].Writes, 0, "readonly: nothing behind it");
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_CHAIN,
          "readonly: the look again refused");
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "readonly: still placed");
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 0, "readonly: nothing taken away");

    mreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 1, 0);
    x = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "readonly: init 2");
    run(6000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "readonly: the dock placed");
    m.N[up].Mem = 0x0000FFF0UL;     /* every window closed since */
    m.N[d1].Mem = 0x0000FFF0UL;
    w = m.N[up].Writes + m.N[d1].Writes;
    wn = m.N[x].Writes;
    kick();
    run(m.Now + 6000);
    CHECK_EQ(m.N[up].Writes + m.N[d1].Writes, w,
             "readonly: no window written on a look again");
    CHECK_EQ(m.N[x].Writes, wn, "readonly: the one told not written");
}

/* More functions than can be told: refused before anything is written. */
static VOID testNoRoom(VOID)
{
    ULONG port;
    ULONG k;
    ULONG f;
    ULONG writes;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(0, 1);
    for (k = 0; k < 32; k++) {
        f = madd(port, k, 0, 0x10001000UL + k, CLS_NVME, 0);
        mbar(f, 0, 0x1000UL, 0);
        if (k == 0) {
            m.N[f].Header |= 0x800000UL;
        }
    }
    f = madd(port, 0, 1, 0x20001000UL, CLS_NVME, 0);
    mbar(f, 0, 0x1000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "noroom: init");
    run(6000);
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_ROOM, "noroom: refused");
    writes = 0;
    for (k = 1; k < m.Count; k++) {
        writes += m.N[k].Writes;
    }
    CHECK_EQ(writes, 0, "noroom: nothing written");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 0, "noroom: nothing told");
}

/* The work never asks to be called back later than its next deadline and
   never at once with nothing due. */
static VOID testDeadlines(VOID)
{
    ULONG next;

    mreset();
    mport(0, 1);
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "deadline: init");
    TbtPciHpWork(&hp, 100, 0, &next);
    CHECK_EQ(next, 100 + TBT_PCIHP_PERIOD_MS, "deadline: the period");
    TbtPciHpWork(&hp, 600, 0, &next);
    CHECK_EQ(next, 100 + TBT_PCIHP_PERIOD_MS, "deadline: not looked early");
    CHECK_EQ(TbtPciHpPortIndex(&hp, PORT_BDF), 0, "deadline: the index");
    CHECK_EQ(TbtPciHpPortIndex(&hp, 0x55UL), TBT_PCIHP_MAX_PORTS,
             "deadline: no index");
}

/* ---- a refused stop (record 0124) ------------------------------------- */

/* A slot with one xHCI placed, its generation returned. */
static ULONG refusePlaced(ULONG *port, ULONG *x, ULONG card)
{
    const TBT_PCIHP_EVENT *e;

    mreset();
    *port = mport(1, 1);
    *x = madd(*port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(*x, 0, 0x10000UL, 0);
    if (card) {
        m.N[*x].Header |= 0x800000UL;
    }
    m.N[*port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "refuse: init");
    run(4000);
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(*x));
    CHECK(e != NULL, "refuse: placed");
    return e != NULL ? e->Generation : 0;
}

/* A press, and the window let run out. */
static VOID pressAndWait(ULONG port)
{
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + TBT_PCIHP_WINDOW_MS + 2000);
}

static VOID testRefuseOne(VOID)
{
    ULONG port;
    ULONG x;
    ULONG gen;
    ULONG old;
    ULONG c;
    const TBT_PCIHP_EVENT *e;

    gen = refusePlaced(&port, &x, 0);
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen,
                                 TBT_PCIHP_STOP_UNWRITTEN), 0,
             "refuse: before any stop asked");
    pressAndWait(port);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "refuse: the stop asked");
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen, 0), 0,
             "refuse: reason 0");
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen, 4), 0,
             "refuse: reason 4");
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen + 9,
                                 TBT_PCIHP_STOP_UNWRITTEN), 0,
             "refuse: another generation");
    /* A press while the answer is owed is no new request. */
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 2000);
    c = m.CmdWrites;
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen,
                                 TBT_PCIHP_STOP_UNWRITTEN), 1,
             "refuse: taken");
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen,
                                 TBT_PCIHP_STOP_IN_USE), 0,
             "refuse: a second refusal");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 0,
             "refuse: stopped after refused");
    run(m.Now + 3000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "refuse: placed again");
    CHECK_EQ(m.CmdWrites, c + 1, "refuse: one command");
    CHECK_EQ(m.N[port].SlotCtl & 0x0700UL, 0x0100UL,
             "refuse: powered, the indicator on");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 1, "refuse: kept told");
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 0, "refuse: nothing gone");
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "refuse: the press was dropped");
    e = find(TBT_PCIHP_EV_KEPT, bdfOf(x));
    CHECK(e != NULL && e->Generation != gen && e->Generation != 0 &&
          e->Why == TBT_PCIHP_STOP_UNWRITTEN && e->Start == 1,
          "refuse: the event's new generation and reason");
    old = gen;
    gen = e != NULL ? e->Generation : 0;
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), old), 0, "refuse: late");
    run(m.Now + 20000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "refuse: stays powered");
    /* A later press is a new request: cancelled by a second one, then
       asked again and answered stopped. */
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOP_WINDOW, "refuse: window");
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "refuse: cancelled");
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "refuse: nothing asked");
    pressAndWait(port);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 2, "refuse: asked again");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), old), 0,
             "refuse: the withdrawn request's answer is not this one's");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 1, "refuse: stopped now");
    run(m.Now + 3000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL, "refuse: powered off");
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "refuse: gone then");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 1, "refuse: no second kept");
}

/* Two functions, the xHCI and a claimed NVMe: nothing decided until both
   have answered, the refusal wins over the stop, both told kept. */
static VOID testRefuseTwo(VOID)
{
    ULONG port;
    ULONG x;
    ULONG n;
    ULONG gx;
    ULONG gn;
    ULONG round;
    ULONG k;
    const TBT_PCIHP_EVENT *e;

    for (round = 0; round < 3; round++) {
        mreset();
        port = mport(1, 1);
        x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
        m.N[x].Header |= 0x800000UL;
        mbar(x, 0, 0x10000UL, 0);
        n = madd(port, 0, 1, 0xA808144DUL, CLS_NVME, 0);
        mbar(n, 0, 0x4000UL, 0x4UL);
        m.N[port].CardIn = 1;
        CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "two: init");
        run(4000);
        e = find(TBT_PCIHP_EV_PLACED, bdfOf(x));
        gx = e != NULL ? e->Generation : 0;
        e = find(TBT_PCIHP_EV_PLACED, bdfOf(n));
        gn = e != NULL ? e->Generation : 0;
        CHECK_EQ(TbtPciHpClaim(&hp, bdfOf(n), gn), 1, "two: claimed");
        pressAndWait(port);
        CHECK_EQ(count(TBT_PCIHP_EV_STOP), 2, "two: both asked");
        if (round == 0) {
            /* the xHCI stopped first, then the NVMe refused */
            CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gx), 1, "two: x done");
            run(m.Now + 3000);
            CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOPPING, "two: waits");
            CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(n), gn,
                                         TBT_PCIHP_STOP_IN_USE), 1,
                     "two: n refused");
        } else if (round == 1) {
            /* refused first: not decided before the other answers */
            CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gx,
                                         TBT_PCIHP_STOP_IN_USE), 1,
                     "two: x refused");
            run(m.Now + 3000);
            CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOPPING, "two: waits");
            CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "two: nothing told yet");
            CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(n), gn), 1, "two: n done");
        } else {
            /* both refused: the smaller reason told */
            CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gx,
                                         TBT_PCIHP_STOP_OTHER), 1,
                     "two: x refused");
            CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(n), gn,
                                         TBT_PCIHP_STOP_IN_USE), 1,
                     "two: n refused");
        }
        run(m.Now + 3000);
        CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "two: kept on");
        CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "two: powered");
        CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 2, "two: both told kept");
        for (k = 0; k < nev; k++) {
            if (evs[k].Kind == TBT_PCIHP_EV_KEPT) {
                CHECK_EQ(evs[k].Why, TBT_PCIHP_STOP_IN_USE, "two: reason");
            }
        }
        CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "two: no PLACED again");
        e = find(TBT_PCIHP_EV_KEPT, bdfOf(n));
        gn = e != NULL ? e->Generation : 0;
        nev = 0;
        pressAndWait(port);
        e = find(TBT_PCIHP_EV_STOP, bdfOf(n));
        CHECK(e != NULL && e->Generation == gn,
              "two: the claimed one asked again, by its new generation");
        e = find(TBT_PCIHP_EV_STOP, bdfOf(x));
        gx = e != NULL ? e->Generation : 0;
        CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gx), 1, "two: x stopped");
        CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(n), gn), 1, "two: n stopped");
        run(m.Now + 3000);
        CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL,
                 "two: the next request powers off");
    }
}

/* The card taken out while the answers are owed, one refused already. */
static VOID testRefuseRemoved(VOID)
{
    ULONG port;
    ULONG x;
    ULONG n;
    ULONG gx;
    ULONG gn;
    const TBT_PCIHP_EVENT *e;

    mreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    m.N[x].Header |= 0x800000UL;
    mbar(x, 0, 0x10000UL, 0);
    n = madd(port, 0, 1, 0x15B61022UL, CLS_XHCI, 0);
    mbar(n, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "removed: init");
    run(4000);
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(x));
    gx = e != NULL ? e->Generation : 0;
    pressAndWait(port);
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gx,
                                 TBT_PCIHP_STOP_UNWRITTEN), 1,
             "removed: refused");
    m.N[port].CardIn = 0;
    m.N[port].SlotSta |= 0x8UL;
    run(m.Now + 3000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_EMPTY, "removed: empty");
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 2, "removed: gone");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "removed: nothing kept");

    /* The answer after the card left. */
    gx = refusePlaced(&port, &x, 0);
    pressAndWait(port);
    m.N[port].CardIn = 0;
    run(m.Now + 3000);
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gx,
                                 TBT_PCIHP_STOP_UNWRITTEN), 0,
             "removed: a late refusal");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "removed: still none");
    e = find(TBT_PCIHP_EV_GONE, XHCI_TBT_NO_BDF);
    gn = e != NULL ? e->Generation : 0;
    CHECK_EQ(gn, gx, "removed: gone with its generation");
}

/* A function behind a port that stays leaves while the answers are owed:
   told gone, owed no answer, no KEPT for it, and its refusal stands. */
static VOID testRefuseLeft(VOID)
{
    ULONG port;
    ULONG x;
    ULONG n;
    ULONG gx;
    ULONG gn;
    ULONG round;
    ULONG xb;
    ULONG nb;
    const TBT_PCIHP_EVENT *e;

    for (round = 0; round < 3; round++) {
        mreset();
        port = mport(1, 1);
        x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
        m.N[x].Header |= 0x800000UL;
        mbar(x, 0, 0x10000UL, 0);
        n = madd(port, 0, 1, 0x15B61022UL, CLS_XHCI, 0);
        mbar(n, 0, 0x10000UL, 0);
        m.N[port].CardIn = 1;
        CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "left: init");
        run(4000);
        xb = bdfOf(x);
        nb = bdfOf(n);
        e = find(TBT_PCIHP_EV_PLACED, xb);
        gx = e != NULL ? e->Generation : 0;
        e = find(TBT_PCIHP_EV_PLACED, nb);
        gn = e != NULL ? e->Generation : 0;
        pressAndWait(port);
        CHECK_EQ(count(TBT_PCIHP_EV_STOP), 2, "left: both asked");
        if (round == 0) {
            /* refused, then the refuser leaves; the other stopped */
            CHECK_EQ(TbtPciHpStopRefused(&hp, nb, gn,
                                         TBT_PCIHP_STOP_UNWRITTEN), 1,
                     "left: refused");
            m.N[n].GoneAt = m.Now;
            CHECK_EQ(TbtPciHpStopped(&hp, xb, gx), 1, "left: stopped");
        } else if (round == 1) {
            /* one leaves unanswered: not waited for; the other refused */
            m.N[n].GoneAt = m.Now;
            CHECK_EQ(TbtPciHpStopRefused(&hp, xb, gx,
                                         TBT_PCIHP_STOP_IN_USE), 1,
                     "left: refused");
        } else {
            /* one unreachable unanswered, the other stopped: kept on */
            m.N[n].GoneAt = m.Now;
            CHECK_EQ(TbtPciHpStopped(&hp, xb, gx), 1, "left: stopped");
        }
        run(m.Now + 3000);
        CHECK_EQ(TbtPciHpStopped(&hp, nb, gn), 0, "left: its answer refused");
        CHECK(find(TBT_PCIHP_EV_GONE, nb) != NULL, "left: told gone");
        CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 1UL,
                 "left: kept told for what stays alone");
        CHECK(find(TBT_PCIHP_EV_KEPT, nb) == NULL, "left: not the gone one");
        CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0UL, "left: powered");
        e = find(TBT_PCIHP_EV_KEPT, xb);
        CHECK(e != NULL && e->Why == (round == 0 ? TBT_PCIHP_STOP_UNWRITTEN
                                      : round == 1 ? TBT_PCIHP_STOP_IN_USE
                                      : TBT_PCIHP_STOP_OTHER),
              "left: the reason");
    }
}

/* A kick on the look that ends the window, and one on a look whose read
   fails, are kept for the port kept on. */
static VOID testRefuseNotReady(VOID)
{
    ULONG port;
    ULONG x;
    ULONG gen;
    ULONG old;
    ULONG xb;

    /* A function answering Configuration Request Retry Status while its
       stop is owed could not be read: the request is refused. */
    gen = refusePlaced(&port, &x, 0);
    pressAndWait(port);
    m.N[x].CrsUntil = m.Now + 5000;
    run(m.Now + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 0, "crs: not gone");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 1, "crs: its answer");
    run(m.Now + 6000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0700UL, 0x0100UL, "crs: on, not blinking");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 1, "crs: kept");

    /* A host of an earlier minor: as before, the port waits for the answer
       of a function that left, and nothing new is told. */
    gen = refusePlaced(&port, &x, 1);
    old = gen;
    hp.OldHost = 1;
    xb = bdfOf(x);
    pressAndWait(port);
    m.N[x].GoneAt = m.Now;
    run(m.Now + 5000);
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 0, "old host: nothing told");
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOPPING, "old host: waits");
    CHECK_EQ(TbtPciHpStopRefused(&hp, xb, old, TBT_PCIHP_STOP_OTHER), 0,
             "old host: no refusal");
    CHECK_EQ(TbtPciHpStopped(&hp, xb, old), 1, "old host: answered");
    run(m.Now + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "old host: no kept");
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL, "old host: off");
}

/* A slot with an NVMe drive alone: asked and refused where the host claims
   it, powered off unasked where it does not. */
static VOID testRefuseNvme(VOID)
{
    ULONG port;
    ULONG n;
    ULONG gen;
    ULONG claim;
    const TBT_PCIHP_EVENT *e;

    for (claim = 0; claim < 2; claim++) {
        mreset();
        port = mport(1, 1);
        n = madd(port, 0, 0, 0xA808144DUL, CLS_NVME, 0);
        mbar(n, 0, 0x4000UL, 0x4UL);
        m.N[port].CardIn = 1;
        CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "nvme: init");
        run(4000);
        e = find(TBT_PCIHP_EV_PLACED, bdfOf(n));
        gen = e != NULL ? e->Generation : 0;
        if (claim) {
            CHECK_EQ(TbtPciHpClaim(&hp, bdfOf(n), gen), 1, "nvme: claimed");
        }
        pressAndWait(port);
        CHECK_EQ(count(TBT_PCIHP_EV_STOP), claim, "nvme: asked if claimed");
        if (claim) {
            CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(n), gen,
                                         TBT_PCIHP_STOP_UNWRITTEN), 1,
                     "nvme: refused");
            run(m.Now + 3000);
            CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 1, "nvme: kept");
        }
        CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, claim ? 0UL : 0x0400UL,
                 "nvme: power");
    }
}

/* A card changed as the deciding command reads Slot Status: nothing written.
   As it reads back: written, and nothing ended by it, no KEPT. A change whose clear fails holds no
   later request up. */
static VOID testRefuseCommandRead(VOID)
{
    ULONG port;
    ULONG x;
    ULONG gen;
    ULONG nth;
    ULONG refuse;
    ULONG next;

    for (refuse = 0; refuse < 2; refuse++) {
        for (nth = 2; nth < 4; nth++) {
            gen = refusePlaced(&port, &x, 0);
            pressAndWait(port);
            if (refuse) {
                CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen,
                                             TBT_PCIHP_STOP_OTHER), 1,
                         "read: refused");
            } else {
                CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 1,
                         "read: stopped");
            }
            /* the deciding look: its own read, the command's, the check's */
            m.ChangePort = port;
            m.ChangeSlot = nth;
            m.Now = hp.Port[0].Due;
            TbtPciHpWork(&hp, m.Now, 0, &next);
            drain();
            CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "read: no kept");
            CHECK_EQ(count(TBT_PCIHP_EV_GONE), 0, "read: not yet gone");
            if (!refuse && nth == 2) {
                CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "read: not written");
            }
            run(m.Now + 2000);
            CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "read: still no kept");
            CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "read: the card gone");
        }
    }

    gen = refusePlaced(&port, &x, 0);
    m.N[port].FailSta = 1000;
    m.N[port].SlotSta |= 0x8UL;
    run(m.Now + 3000);
    pressAndWait(port);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "read: asked beside an old latch");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 1, "read: its answer");
    run(m.Now + 4000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL,
             "read: an old latch holds nothing up");
}

/* Another device in the place of a function that answered as stopped, and a
   slot with no power indicator whose card changes during the decision. */
static VOID testRefuseReplaced(void)
{
    ULONG port;
    ULONG x;
    ULONG gen;
    ULONG xb;

    gen = refusePlaced(&port, &x, 0);
    xb = bdfOf(x);
    pressAndWait(port);
    m.N[x].SwapId = 0x99991022UL;
    m.N[x].SwapAt = m.Now;
    CHECK_EQ(TbtPciHpStopped(&hp, xb, gen), 1, "replaced: stopped");
    run(m.Now + 5000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "replaced: not powered off");

    mreset();
    port = mport(1, 1);
    m.N[port].SlotCap &= ~0x10UL;           /* no power indicator */
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(start(one, 1), TBT_PCIHP_OK, "noind: init");
    run(4000);
    {
        const TBT_PCIHP_EVENT *e = find(TBT_PCIHP_EV_PLACED, bdfOf(x));

        gen = e != NULL ? e->Generation : 0;
    }
    pressAndWait(port);
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen, TBT_PCIHP_STOP_OTHER),
             1, "noind: refused");
    m.ChangePort = port;
    m.ChangeAt = bdfOf(x);
    run(m.Now + 4000);
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "noind: no kept for a changed card");
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "noind: gone");
}

/* Gone first and another later at its place, after it answered as stopped;
   and a card changed as the second press's command reads Slot Status. */
static VOID testRefuseLater2(VOID)
{
    ULONG port;
    ULONG x;
    ULONG y;
    ULONG gen;
    ULONG xb;
    ULONG nth;
    ULONG next;
    const TBT_PCIHP_EVENT *e;

    gen = refusePlaced(&port, &x, 1);
    y = madd(port, 0, 1, 0x15B61022UL, CLS_XHCI, 0);
    mbar(y, 0, 0x10000UL, 0);
    m.N[y].AppearAt = m.Now;
    kick();
    run(m.Now + 3000);
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(y));
    xb = bdfOf(x);
    pressAndWait(port);
    CHECK_EQ(TbtPciHpStopped(&hp, xb, gen), 1, "later2: x stopped");
    m.N[x].GoneAt = m.Now;
    run(m.Now + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "later2: x gone");
    e = find(TBT_PCIHP_EV_STOP, bdfOf(y));
    CHECK(e != NULL, "later2: y asked");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(y), e != NULL ? e->Generation : 0), 1,
             "later2: y stopped");
    run(m.Now + 3000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "later2: not powered off");

    for (nth = 2; nth < 4; nth++) {
        refusePlaced(&port, &x, 0);
        m.N[port].SlotSta |= 0x1UL;
        run(m.Now + 1000);
        m.N[port].SlotSta |= 0x1UL;         /* the second press */
        m.ChangePort = port;
        m.ChangeSlot = nth;
        m.Now = hp.Port[0].Due;
        TbtPciHpWork(&hp, m.Now, 0, &next);
        drain();
        run(m.Now + 3000);
        CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "later2: the card gone");
    }
}

/* A power off that took effect and was not read back, a latch read clear and
   set again, and a card changed as the window ends. */
static VOID testRefuseLast(VOID)
{
    ULONG port;
    ULONG x;
    ULONG gen;
    ULONG next;

    gen = refusePlaced(&port, &x, 0);
    pressAndWait(port);
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 1, "last: stopped");
    m.FailReadAfterCtl = 1;
    m.Now = hp.Port[0].Due;
    TbtPciHpWork(&hp, m.Now, 0, &next);
    drain();
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL, "last: written");
    run(m.Now + 5000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_EJECTED, "last: ejected");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "last: nothing kept");

    refusePlaced(&port, &x, 0);
    pressAndWait(port);
    /* an old latch whose clear takes effect and is reported failed */
    hp.Port[0].Unacked = 0x8UL;
    m.N[port].SlotSta |= 0x8UL;
    m.N[port].StaLies = 1;
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), hp.Told[0].Generation,
                                 TBT_PCIHP_STOP_OTHER), 1, "last: refused");
    m.ChangePort = port;
    m.ChangeSlot = 3;                       /* set again by the read back */
    m.Now = hp.Port[0].Due;
    TbtPciHpWork(&hp, m.Now, 0, &next);
    drain();
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "last: a latch set again seen");

    refusePlaced(&port, &x, 0);
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    m.ChangePort = port;
    m.ChangeAt = bdfOf(x);                  /* as the window's last look reads */
    m.Now = hp.Port[0].Deadline;
    TbtPciHpWork(&hp, m.Now, 0, &next);
    drain();
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 0, "last: no stop for a changed card");
    run(m.Now + 2000);
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "last: gone");
}

/* A card changed as the power goes; the window's last read failing. */
static VOID testRefuseFailed(VOID)
{
    ULONG port;
    ULONG x;
    ULONG gen;
    ULONG next;

    gen = refusePlaced(&port, &x, 0);
    pressAndWait(port);
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 1, "failed: stopped");
    m.ChangePort = port;
    m.ChangeSlot = 3;
    m.Now = hp.Port[0].Due;
    TbtPciHpWork(&hp, m.Now, 0, &next);
    drain();
    run(m.Now + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "failed: the changed card gone");
    CHECK(hp.Port[0].State != TBT_PCIHP_S_EJECTED, "failed: and arrives");

    refusePlaced(&port, &x, 0);
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    m.FailSlot = 2;                         /* the window's last read */
    m.Now = hp.Port[0].Deadline;
    TbtPciHpWork(&hp, m.Now, 0, &next);
    drain();
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 0, "failed: no stop on a failed read");
    run(m.Now + 2000);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "failed: asked at the next");
}

/* A function left or not read during a request: the button takes no power
   off that card again, until it is out. */
static VOID testRefuseUnsteady(VOID)
{
    ULONG port;
    ULONG x;
    ULONG y;
    ULONG gen;
    ULONG xb;
    ULONG n;
    ULONG how;
    ULONG x_writes;

    /* how: 0 gone at the press, 1 not ready at the press, 2 not ready in the
       window, 3 gone in the window, 4 gone after its answer */
    for (how = 0; how < 5; how++) {
        gen = refusePlaced(&port, &x, 1);
        xb = bdfOf(x);
        y = madd(port, 0, 1, 0x15B61022UL, CLS_XHCI, 0);
        mbar(y, 0, 0x10000UL, 0);
        m.N[y].AppearAt = m.Now;
        kick();
        run(m.Now + 3000);
        if (how >= 2) {
            m.N[port].SlotSta |= 0x1UL;
            run(m.Now + 1000);
        }
        if (how == 4) {
            run(m.Now + TBT_PCIHP_WINDOW_MS + 1000);
            CHECK_EQ(TbtPciHpStopped(&hp, xb, gen), 1, "lost: stopped");
        }
        if (how == 1 || how == 2) {
            m.N[x].CrsUntil = m.Now + 1500;
        } else {
            m.N[x].GoneAt = m.Now;
        }
        if (how < 2) {
            m.N[port].SlotSta |= 0x1UL;
        }
        run(m.Now + 1500);
        m.N[x].GoneAt = NEVER;              /* back, or ready again */
        if (how == 4) {
            const TBT_PCIHP_EVENT *e = find(TBT_PCIHP_EV_STOP, bdfOf(y));

            /* the other's answer still owed: waited for, then kept on */
            CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(y),
                                     e != NULL ? e->Generation : 0), 1,
                     "lost: the other stopped");
            run(m.Now + 2000);
        }
        CHECK_EQ(m.N[port].SlotCtl & 0x0700UL, 0x0100UL,
                 "lost: the indicator on, not blinking");
        CHECK(how == 4 || count(TBT_PCIHP_EV_STOP) == 0, "lost: nothing asked");
        /* every later press: refused at once, however steady the slot */
        run(m.Now + 8000);
        nev = 0;
        x_writes = m.CmdWrites;
        for (n = 0; n < 2; n++) {
            m.N[port].SlotSta |= 0x1UL;
            run(m.Now + TBT_PCIHP_WINDOW_MS + 3000);
        }
        CHECK_EQ(count(TBT_PCIHP_EV_STOP), 0, "lost: never asked again");
        CHECK_EQ(m.N[port].SlotCtl & 0x0700UL, 0x0100UL, "lost: and on");
        CHECK_EQ(m.CmdWrites, x_writes, "lost: never blinking again");
        /* the card out and in again: a card like any other */
        m.N[port].CardIn = 0;
        run(m.Now + 3000);
        m.N[port].CardIn = 1;
        m.N[port].CardAt = m.Now;
        run(m.Now + 6000);
        nev = 0;
        pressAndWait(port);
        CHECK(count(TBT_PCIHP_EV_STOP) != 0, "lost: a new card asked");
    }

    /* another found in a function's place by an idle look, and the button
       pressed while the look for it is owed: found first, then asked */
    refusePlaced(&port, &x, 0);
    nev = 0;
    m.N[x].SwapId = 0x99991022UL;
    m.N[x].SwapAt = m.Now;
    for (n = 0; n < 1000 && count(TBT_PCIHP_EV_GONE) == 0; n++) {
        run(m.Now + 10);
    }
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + TBT_PCIHP_WINDOW_MS + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "owed: the new one found");
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "owed: and asked");
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "owed: powered meanwhile");

    /* answered as stopped and not ready at the decision: no power off */
    gen = refusePlaced(&port, &x, 0);
    pressAndWait(port);
    m.N[x].CrsUntil = m.Now + 100000;
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(x), gen), 1, "lost: stopped");
    run(m.Now + 3000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0700UL, 0x0100UL, "lost: kept on");

    /* a card changed with the press */
    refusePlaced(&port, &x, 0);
    m.N[port].SlotSta |= 0x9UL;
    run(m.Now + TBT_PCIHP_WINDOW_MS + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 0, "lost: changed at the press");
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "lost: and left on");

    /* the card changed between two looks, in the window and owed */
    for (gen = 0; gen < 2; gen++) {
        refusePlaced(&port, &x, 0);
        m.N[port].SlotSta |= 0x1UL;
        run(m.Now + (gen == 0 ? 1000 : TBT_PCIHP_WINDOW_MS + 2000));
        m.N[port].SlotSta |= 0x8UL;
        run(m.Now + 1000);
        CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "lost: changed, gone");
        CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "lost: changed, no kept");
        CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0, "lost: changed, on");
    }
}
static VOID testRefuseKicks(VOID)
{
    ULONG port;
    ULONG x;
    ULONG gen;
    ULONG n;
    ULONG round;
    ULONG next;

    for (round = 0; round < 2; round++) {
        gen = refusePlaced(&port, &x, 1);
        n = madd(port, 0, 1, 0xA808144DUL, CLS_NVME, 0);
        mbar(n, 0, 0x4000UL, 0x4UL);
        m.N[n].AppearAt = NEVER;
        m.N[port].SlotSta |= 0x1UL;
        run(m.Now + 1000);
        if (round == 0) {
            m.Now += TBT_PCIHP_WINDOW_MS;
            m.N[n].AppearAt = m.Now;
            kick();
        } else {
            run(m.Now + TBT_PCIHP_WINDOW_MS + 2000);
            m.N[n].AppearAt = m.Now;
            m.FailReadBdf = PORT_BDF;
            TbtPciHpWork(&hp, m.Now, 1, &next);
            m.FailReadBdf = XHCI_TBT_NO_BDF;
        }
        run(m.Now + 2000);
        CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOPPING, "kicks: stopping");
        CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen,
                                     TBT_PCIHP_STOP_OTHER), 1,
                 "kicks: refused");
        run(m.Now + 8000);
        CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(n)) != NULL,
              "kicks: looked at once kept");
    }
}

/* A long pause in the calls (a suspend), a kick while stopping, and the
   indicator's command not holding at first. */
static VOID testRefuseLater(VOID)
{
    ULONG port;
    ULONG x;
    ULONG gen;
    ULONG n;

    gen = refusePlaced(&port, &x, 1);
    n = madd(port, 0, 1, 0xA808144DUL, CLS_NVME, 0);
    mbar(n, 0, 0x4000UL, 0x4UL);
    m.N[n].AppearAt = NEVER;
    m.N[port].SlotSta |= 0x1UL;
    run(m.Now + 1000);
    m.Now += 3600000UL;                     /* asleep inside the window */
    run(m.Now + 2000);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 1, "later: asked after the pause");
    m.Now += 3600000UL;                     /* and while stopping */
    run(m.Now + 2000);
    m.N[n].AppearAt = m.Now;                /* a function arrives, kicked */
    kick();
    m.N[port].IgnoreCtl = 1;
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(x), gen, TBT_PCIHP_STOP_OTHER),
             1, "later: refused after it");
    run(m.Now + 1500);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_STOPPING,
             "later: the command did not hold");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 0, "later: not told yet");
    run(m.Now + 5000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "later: kept at last");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 1, "later: told once");
    CHECK_EQ(m.N[port].SlotCtl & 0x0700UL, 0x0100UL, "later: on");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(n)) != NULL,
          "later: the kick looked at once kept");
}

/* Two slots, each on its own: one refused, one stopped. */
static VOID testRefusePorts(VOID)
{
    ULONG ports[2];
    ULONG pa;
    ULONG pb;
    ULONG a;
    ULONG b;
    ULONG which;
    ULONG ga;
    ULONG gb;
    const TBT_PCIHP_EVENT *e;

    mreset();
    pa = mport(1, 1);
    pb = mport(1, 1);
    m.N[pb].Dev = 2;
    m.N[pb].Buses = 0x00100900UL;
    m.N[pb].Mem = 0xA7F0A400UL;
    a = madd(pa, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(a, 0, 0x10000UL, 0);
    b = madd(pb, 0, 0, 0x15B61022UL, CLS_XHCI, 0);
    mbar(b, 0, 0x10000UL, 0);
    m.N[pa].CardIn = 1;
    m.N[pb].CardIn = 1;
    ports[0] = PORT_BDF;
    ports[1] = XHCI_TBT_BDF(0, 2, 0);
    CHECK_EQ(TbtPciHpInit(&hp, &io, ports, 2, &which), TBT_PCIHP_OK,
             "ports: init");
    run(6000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "ports: both placed");
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(a));
    ga = e != NULL ? e->Generation : 0;
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(b));
    gb = e != NULL ? e->Generation : 0;
    m.N[pa].SlotSta |= 0x1UL;
    m.N[pb].SlotSta |= 0x1UL;
    run(m.Now + TBT_PCIHP_WINDOW_MS + 2000);
    CHECK_EQ(count(TBT_PCIHP_EV_STOP), 2, "ports: both asked");
    CHECK_EQ(TbtPciHpStopRefused(&hp, bdfOf(a), ga,
                                 TBT_PCIHP_STOP_UNWRITTEN), 1,
             "ports: a refused");
    run(m.Now + 3000);
    CHECK_EQ(hp.Port[0].State, TBT_PCIHP_S_PLACED, "ports: a kept");
    CHECK_EQ(hp.Port[1].State, TBT_PCIHP_S_STOPPING, "ports: b still asked");
    CHECK_EQ(TbtPciHpStopped(&hp, bdfOf(b), gb), 1, "ports: b stopped");
    run(m.Now + 3000);
    CHECK_EQ(m.N[pa].SlotCtl & 0x0400UL, 0, "ports: a powered");
    CHECK_EQ(m.N[pb].SlotCtl & 0x0400UL, 0x0400UL, "ports: b off");
    CHECK_EQ(count(TBT_PCIHP_EV_KEPT), 1, "ports: one kept");
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 1, "ports: one gone");
}

int main(void)
{
    testInit();
    testDock();
    testNone();
    testPowerOn();
    testButton();
    testButtonClaim();
    testButtonClearFails();
    testEjectReinsert();
    testCommandWait();
    testRetry();
    testLateBehindBridge();
    testNoReportBelow();
    testLinkDrop();
    testForeign();
    testKept();
    testKeptBad();
    testNoFit();
    testNoHold();
    testSwap();
    testDeadlines();
    testLastTryBranch();
    testKeptForwarding();
    testBridgeBar();
    testDecodes();
    testTracking();
    testGuardUnread();
    testBridgeStuck();
    testSwapInSizing();
    testLookAgain();
    testCommandFails();
    testNoDrain();
    testSwapInNumbering();
    testLookAgainReadOnly();
    testNoRoom();
    testRefuseOne();
    testRefuseTwo();
    testRefuseRemoved();
    testRefuseLater();
    testRefuseLeft();
    testRefuseKicks();
    testRefuseNotReady();
    testRefuseUnsteady();
    testRefuseNvme();
    testRefuseCommandRead();
    testRefuseReplaced();
    testRefuseLater2();
    testRefuseLast();
    testRefuseFailed();
    testRefusePorts();
    printf("test_pcihp: %d checks, %d failures\n", checks, failures);
    return failures != 0 ? 1 : 0;
}
#endif /* !TEST_PCIHP_MODEL_ONLY: test_pcihp_ct.c takes the model alone */
