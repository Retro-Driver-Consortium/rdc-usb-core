/*
 * tbt_pcihp.c - PCI Express hot plug done by the driver (tbt_pcihp.h;
 * design record 0059).
 *
 * Context: the caller's, one entry at a time; the accessors may wait. No
 * lock, no host service; host-tested by tests\host\test_pcihp.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "tbt_pcihp.h"

/* Command (04h). */
#define HP_CMD_IO       0x0001UL
#define HP_CMD_MEM      0x0002UL
#define HP_CMD_BM       0x0004UL
#define HP_CMD_INTX_OFF 0x0400UL
#define HP_CMD_DECODE   (HP_CMD_IO | HP_CMD_MEM | HP_CMD_BM)

#define HP_CFG_CLASS    0x08UL      /* revision 7:0, class code 31:8 */

/* Slot Capabilities, Slot Control (cap + 18h, 15:0) and Slot Status (cap +
   1Ah, the dword's 31:16): the PCI Express Base Specification, sections
   7.5.3.9 to 7.5.3.11. */
#define HP_SLOTCAP_ABP  0x00000001UL    /* Attention Button Present        */
#define HP_SLOTCAP_PCP  0x00000002UL    /* Power Controller Present        */
#define HP_SLOTCAP_PIP  0x00000010UL    /* Power Indicator Present         */
#define HP_SLOTCAP_NCCS 0x00040000UL    /* No Command Completed Support    */
#define HP_SLOTCTL      0x18UL
#define HP_SLOTSTA      0x1AUL
#define HP_CTL_PIC      0x0300UL        /* Power Indicator Control         */
#define HP_CTL_PIC_ON   0x0100UL
#define HP_CTL_PIC_BLINK 0x0200UL
#define HP_CTL_PIC_OFF  0x0300UL
#define HP_CTL_PCC      0x0400UL        /* Power Controller Control: 1 off */
#define HP_STA_ABP      0x0001UL        /* Attention Button Pressed        */
#define HP_STA_PFD      0x0002UL
#define HP_STA_MRLSC    0x0004UL
#define HP_STA_PDC      0x0008UL
#define HP_STA_CC       0x0010UL        /* Command Completed               */
#define HP_STA_PDS      0x0040UL        /* Presence Detect State           */
#define HP_STA_DLLSC    0x0100UL
#define HP_STA_EVENTS   (HP_STA_ABP | HP_STA_PFD | HP_STA_MRLSC | HP_STA_PDC | \
                         HP_STA_CC | HP_STA_DLLSC)

#define HP_GRAIN        0x00100000UL    /* a bridge window's granularity   */
#define HP_MAX_BAR      0x40000000UL    /* tbt_brnum.c's largest BAR       */
#define HP_NODE_PORT    0xFFFFFFFFUL    /* a node's parent: the port       */
#define HP_ALL_ONES     0xFFFFFFFFUL

/* What the guard of a port below says to one access (record 0059,
   section 5.1, rule 1). */
#define HP_G_PASS       0UL
#define HP_G_PENDING    1UL     /* its guard not yet ended                  */
#define HP_G_DOWN       2UL     /* its link down at two attempts: empty     */
#define HP_G_DROP       3UL     /* its link dropped after the guard began   */

/* An attempt's end. */
#define HP_A_PLACED     0UL
#define HP_A_PENDING    1UL     /* not counted: made again at PendingMs     */
#define HP_A_RETRY      2UL     /* counted: tried again, the tries allowing */
#define HP_A_REFUSED    3UL

/* A placement's mode. */
#define HP_M_NEW        0UL     /* a chain tbt_brnum.c numbered or reopened,
                                   or functions on the port's own bus       */
#define HP_M_KEPT       1UL     /* a chain numbered before, left as it is   */

#define HP_DUE(now, t)  ((LONG)((now) - (t)) >= 0)

static VOID hpLog(PTBT_PCIHP hp, const char *label, ULONG value)
{
    if (hp->Io.Log != NULL) {
        hp->Io.Log(hp->Io.Context, label, value);
    }
}

static ULONG hpRaw(PTBT_PCIHP hp, ULONG bdf, ULONG off, PULONG v)
{
    return hp->Io.Read(hp->Io.Context, bdf, off, v);
}

static ULONG hpRawWrite(PTBT_PCIHP hp, ULONG bdf, ULONG off, ULONG width,
                        ULONG v)
{
    return hp->Io.Write(hp->Io.Context, bdf, off, width, v);
}

static ULONG hpEarlier(ULONG now, ULONG a, ULONG b)
{
    return ((LONG)(a - now) < (LONG)(b - now)) ? a : b;
}

/* ---- events ----------------------------------------------------------- */

static VOID hpPush(PTBT_PCIHP hp, const TBT_PCIHP_EVENT *ev)
{
    ULONG at;

    if (hp->EventCount >= TBT_PCIHP_MAX_EVENTS) {
        hp->EventsLost++;
        hpLog(hp, "pcihp: event lost", ev->Kind);
        return;
    }
    at = (hp->EventHead + hp->EventCount) % TBT_PCIHP_MAX_EVENTS;
    hp->Event[at] = *ev;
    hp->EventCount++;
}

/* A function's generation, told or renewed: never 0. */
static ULONG hpNextGeneration(PTBT_PCIHP hp)
{
    hp->Generation++;
    if (hp->Generation == 0) {
        hp->Generation = 1;
    }
    return hp->Generation;
}

static VOID hpEvZero(TBT_PCIHP_EVENT *ev)
{
    ev->Kind = 0;
    ev->Port = XHCI_TBT_NO_BDF;
    ev->Bdf = XHCI_TBT_NO_BDF;
    ev->Id = 0;
    ev->Class = 0;
    ev->Generation = 0;
    ev->Start = 0;
    ev->Why = 0;
    ev->Outcome = 0;
    ev->WinOutcome = 0;
}

static VOID hpTellTold(PTBT_PCIHP hp, ULONG kind, const TBT_PCIHP_TOLD *t)
{
    TBT_PCIHP_EVENT ev;

    hpEvZero(&ev);
    ev.Kind = kind;
    ev.Port = hp->Port[t->Port].Bdf;
    ev.Bdf = t->Bdf;
    ev.Id = t->Id;
    ev.Class = t->Class;
    ev.Generation = t->Generation;
    ev.Start = t->Start;
    hpPush(hp, &ev);
}

/* Every function told below port i gone: told to the host, forgotten. */
static VOID hpGoneAll(PTBT_PCIHP hp, ULONG i)
{
    ULONG k;

    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        if (hp->Told[k].Used && hp->Told[k].Port == i) {
            hpTellTold(hp, TBT_PCIHP_EV_GONE, &hp->Told[k]);
            hp->Told[k].Used = 0;
        }
    }
}

static ULONG hpToldCount(PTBT_PCIHP hp, ULONG i)
{
    ULONG k;
    ULONG n;

    n = 0;
    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        if (hp->Told[k].Used && hp->Told[k].Port == i) {
            n++;
        }
    }
    return n;
}

/* ---- the guarded accessors -------------------------------------------- */

static ULONG hpSeen(PTBT_PCIHP hp, ULONG bdf, ULONG add)
{
    ULONG k;

    for (k = 0; k < hp->SeenCount; k++) {
        if (hp->Seen[k] == bdf) {
            return k;
        }
    }
    if (!add || hp->SeenCount >= TBT_PCIHP_MAX_NODES) {
        return TBT_PCIHP_MAX_NODES;
    }
    k = hp->SeenCount++;
    hp->Seen[k] = bdf;
    hp->SeenLayout[k] = HP_ALL_ONES;
    hp->SeenBuses[k] = 0;
    hp->SeenId[k] = HP_ALL_ONES;
    return k;
}

static VOID hpPend(PTBT_PCIHP hp, ULONG deadline)
{
    if (!hp->Pending) {
        hp->Pending = 1;
        hp->PendingMs = deadline;
    } else {
        hp->PendingMs = hpEarlier(hp->Now, hp->PendingMs, deadline);
    }
}

/*
 * The guard of the port below at `bdf`, read once in each attempt: what an
 * access to its secondary bus may do (record 0059, section 5.1, rule 1).
 */
static ULONG hpGuard(PTBT_PCIHP hp, PTBT_PCIHP_PORT p, ULONG bdf)
{
    PTBT_PCIHP_GUARD g;
    ULONG k;
    ULONG id;
    ULONG off;
    ULONG v;
    ULONG lc;
    ULONG cap;
    ULONG verdict;

    g = NULL;
    for (k = 0; k < p->Guards; k++) {
        if (p->Guard[k].Bdf == bdf) {
            g = &p->Guard[k];
            break;
        }
    }
    if (g == NULL) {
        if (p->Guards >= TBT_PCIHP_MAX_GUARDS) {
            hp->Failed = 1;
            return HP_G_PENDING;
        }
        /* Classified once, by one walk; any read that fails, or a walk
           that cannot tell, refuses the access and the arrival (a port
           taken for none would never be guarded). */
        g = &p->Guard[p->Guards];
        cap = XHCI_TBT_CAP_FAILED;
        if (!hpRaw(hp, bdf, XHCI_TBT_CFG_ID, &id) || id == HP_ALL_ONES ||
            (cap = XhciTbtFindCapStatus(&hp->Raw, bdf, XHCI_TBT_CAP_PCIE,
                                        &off)) == XHCI_TBT_CAP_FAILED ||
            cap == XHCI_TBT_CAP_GONE ||
            (cap == XHCI_TBT_CAP_FOUND &&
             (!hpRaw(hp, bdf, off + XHCI_TBT_PCIE_CAPS, &v) ||
              !hpRaw(hp, bdf, off + XHCI_TBT_PCIE_LINKCAP, &lc) ||
              v == HP_ALL_ONES || lc == HP_ALL_ONES))) {
            hp->Failed = 1;
            return HP_G_PENDING;
        }
        g->Bdf = bdf;
        g->Id = id;
        g->IsPort = 0;
        g->Cap = 0;
        g->Report = 0;
        g->Started = 0;
        g->Deadline = 0;
        g->Passed = 0;
        g->ClearAt = 0;
        g->Seen = 0;
        g->Verdict = HP_G_PASS;
        if (cap == XHCI_TBT_CAP_FOUND &&
            XhciTbtPcieDownstream((v >> 16) & 0xFFFFUL)) {
            g->IsPort = 1;
            g->Cap = off;
            g->Report = (lc & XHCI_TBT_LINKCAP_DLLLARC) ? 1UL : 0UL;
        }
        p->Guards++;
    }
    if (!g->IsPort) {
        return HP_G_PASS;
    }
    if (g->Seen == p->Attempts) {
        verdict = g->Verdict;
        if (verdict == HP_G_PENDING) {
            hpPend(hp, g->Started ? g->Deadline : hp->Now + TBT_PCIHP_TRY_MS);
        }
        return verdict;
    }
    verdict = HP_G_PASS;
    if (g->Report) {
        if (!hpRaw(hp, bdf, g->Cap + XHCI_TBT_PCIE_LINKSTA, &v) ||
            v == HP_ALL_ONES) {
            hp->Failed = 1;
            return HP_G_PENDING;
        }
        if (((v >> 16) & XHCI_TBT_LINKSTA_DLLLA) != 0) {
            if (!g->Started) {
                g->Started = 1;
                g->Deadline = hp->Now + TBT_PCIHP_LINK_MS;
            }
        } else if (g->Started) {
            /* A link that drops while it settles, or after: no access
               below it, and the arrival refused, so that a guard never
               starts again and the attempts stay bounded. */
            verdict = HP_G_DROP;
            hp->Dropped = 1;
        } else if (g->ClearAt != 0 && g->ClearAt < p->Attempts) {
            verdict = HP_G_DOWN;
        } else {
            if (g->ClearAt == 0) {
                g->ClearAt = p->Attempts;
            }
            verdict = HP_G_PENDING;
            hpPend(hp, hp->Now + TBT_PCIHP_TRY_MS);
        }
    } else if (!g->Started) {
        g->Started = 1;
        g->Deadline = hp->Now + TBT_PCIHP_NOLINK_MS;
    }
    if (verdict == HP_G_PASS) {
        if (!HP_DUE(hp->Now, g->Deadline)) {
            verdict = HP_G_PENDING;
            hpPend(hp, g->Deadline);
        } else if (!g->Passed) {
            g->Passed = 1;
            hp->NewPass = 1;
            if (hp->AtLast) {
                /* The last try met a branch for the first time: it is not
                   completed, and the tries are counted afresh, so that the
                   branch has its own. */
                verdict = HP_G_PENDING;
                hpPend(hp, hp->Now);
            }
        }
    }
    g->Seen = p->Attempts;
    g->Verdict = verdict;
    return verdict;
}

/* What an access to `bdf` may do inside the running attempt. */
static ULONG hpRoute(PTBT_PCIHP hp, ULONG bdf)
{
    PTBT_PCIHP_PORT p;
    ULONG bus;
    ULONG k;
    ULONG b;

    if (hp->AtPort >= TBT_PCIHP_MAX_PORTS) {
        return HP_G_PASS;
    }
    p = &hp->Port[hp->AtPort];
    bus = XHCI_TBT_BDF_BUS(bdf);
    if (bdf == p->Bdf || bus <= hp->AtSec || bus > hp->AtSub) {
        /* The port itself, its own guard ended before any attempt, and
           its secondary bus; nothing else is below it. */
        return HP_G_PASS;
    }
    b = TBT_PCIHP_MAX_NODES;
    for (k = 0; k < hp->SeenCount; k++) {
        if (hp->SeenLayout[k] == XHCI_TBT_HDR_BRIDGE &&
            ((hp->SeenBuses[k] >> 8) & 0xFFUL) == bus) {
            b = k;
        }
    }
    if (b == TBT_PCIHP_MAX_NODES) {
        return HP_G_PASS;
    }
    return hpGuard(hp, p, hp->Seen[b]);
}

static ULONG hpRead(PVOID context, ULONG bdf, ULONG offset, PULONG value)
{
    PTBT_PCIHP hp;
    ULONG k;

    hp = (PTBT_PCIHP)context;
    if (hpRoute(hp, bdf) != HP_G_PASS) {
        /* Answered as no function, not issued. */
        *value = HP_ALL_ONES;
        return 1;
    }
    if (!hpRaw(hp, bdf, offset, value)) {
        return 0;
    }
    k = hpSeen(hp, bdf, offset == XHCI_TBT_CFG_ID &&
                            (*value & 0xFFFFUL) != 0xFFFFUL &&
                            (*value & 0xFFFFUL) != 0);
    if (k >= TBT_PCIHP_MAX_NODES) {
        if (offset == XHCI_TBT_CFG_ID && (*value & 0xFFFFUL) != 0xFFFFUL &&
            (*value & 0xFFFFUL) != 0) {
            /* A function that cannot be tracked: neither rule could hold
               for it, so nothing more goes on. */
            hp->Failed = 1;
        }
        return 1;
    }
    if (offset == XHCI_TBT_CFG_ID && hp->SeenId[k] == HP_ALL_ONES &&
        (*value & 0xFFFFUL) != 0x0001UL) {
        hp->SeenId[k] = *value;
    }
    if (offset == XHCI_TBT_CFG_HEADER && *value != HP_ALL_ONES) {
        hp->SeenLayout[k] = XHCI_TBT_HDR_LAYOUT((*value >> 16) & 0xFFUL);
    } else if (offset == XHCI_TBT_CFG_BUSES &&
               hp->SeenLayout[k] == XHCI_TBT_HDR_BRIDGE) {
        hp->SeenBuses[k] = *value;
    } else if (offset == XHCI_TBT_CFG_COMMAND && hp->InBrnum &&
               hp->SeenLayout[k] == 0 && *value != HP_ALL_ONES &&
               (*value & (HP_CMD_IO | HP_CMD_BM)) != 0 && !hp->Foreign) {
        /* An endpoint that is not this handle's: the go callback refuses
           tbt_brnum.c's next write (rule 2). Memory Space is its own. */
        hp->Foreign = 1;
        hp->ForeignBdf = bdf;
    }
    return 1;
}

static ULONG hpWrite(PVOID context, ULONG bdf, ULONG offset, ULONG width,
                     ULONG value)
{
    PTBT_PCIHP hp;
    ULONG k;
    ULONG t;
    ULONG id;
    ULONG rc;

    hp = (PTBT_PCIHP)context;
    if (hpRoute(hp, bdf) != HP_G_PASS) {
        return 0;
    }
    /* Before every write, tbt_brnum.c's own included (its sizing's write
       back among them): the function is the one first read in this
       attempt, and not one told to the host (record 0059, sections 5.3
       and 6.1). */
    k = hpSeen(hp, bdf, 0);
    if (k >= TBT_PCIHP_MAX_NODES || hp->SeenId[k] == HP_ALL_ONES ||
        !hpRaw(hp, bdf, XHCI_TBT_CFG_ID, &id) || id != hp->SeenId[k]) {
        hpLog(hp, "pcihp: write refused, identity", bdf);
        return 0;
    }
    for (t = 0; t < TBT_PCIHP_MAX_TOLD; t++) {
        if (hp->Told[t].Used && hp->Told[t].Port == hp->AtPort &&
            hp->Told[t].Bdf == bdf && hp->Told[t].Id == id) {
            hpLog(hp, "pcihp: write refused, told", bdf);
            return 0;
        }
    }
    rc = hpRawWrite(hp, bdf, offset, width, value);
    if (k < TBT_PCIHP_MAX_NODES && offset == XHCI_TBT_CFG_BUSES &&
        width == 4 && hp->SeenLayout[k] == XHCI_TBT_HDR_BRIDGE) {
        /* Taken as written even where the write failed: it may have. */
        hp->SeenBuses[k] = value;
    }
    return rc;
}

static ULONG hpGo(PVOID context)
{
    PTBT_PCIHP hp;

    hp = (PTBT_PCIHP)context;
    return (hp->Pending || hp->Dropped || hp->Foreign || hp->Failed) ? 0UL
                                                                     : 1UL;
}

/* ---- the walk of a chain ---------------------------------------------- */

/* The entry of node n if it is already told for port i (a look again of a
   placed port), else TBT_PCIHP_MAX_TOLD. */
static ULONG hpTold(PTBT_PCIHP hp, ULONG i, const TBT_PCIHP_NODE *n)
{
    ULONG k;

    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        if (hp->Told[k].Used && hp->Told[k].Port == i &&
            hp->Told[k].Bdf == n->Bdf && hp->Told[k].Id == n->Id) {
            return k;
        }
    }
    return TBT_PCIHP_MAX_TOLD;
}

static ULONG hpCfg(PTBT_PCIHP hp, ULONG bdf, ULONG off, PULONG v)
{
    if (!hpRead(hp, bdf, off, v)) {
        hp->Failed = 1;
        return 0;
    }
    return 1;
}

/* The BARs of node n read (an endpoint's six, a bridge's two). */
static ULONG hpReadBars(PTBT_PCIHP hp, TBT_PCIHP_NODE *n)
{
    ULONG k;
    ULONG last;

    last = n->Layout == XHCI_TBT_HDR_BRIDGE ? 2UL : 6UL;
    for (k = 0; k < 6; k++) {
        n->Bar[k] = 0;
        n->Size[k] = 0;
        n->Place[k] = 0;
        n->Held[k] = 0;
        if (k < last && !hpCfg(hp, n->Bdf, 0x10UL + 4UL * k, &n->Bar[k])) {
            return 0;
        }
    }
    return 1;
}

/*
 * Every function below the port read into Node[], depth first, nothing
 * written, `parent` the node of the bus's bridge (HP_NODE_PORT for the
 * port's secondary bus). The chain's bus ranges are checked as they are
 * met (record 0059, section 5.3): each bridge's primary its parent's
 * secondary, its range inside its parent's, siblings apart, no bus met
 * twice, the bounds of tbt_brnum.c. 0, or a refusal (TBT_PCIHP_WHY_*), or
 * TBT_PCIHP_WHY_TRIES for a function not ready.
 */
static ULONG hpWalk(PTBT_PCIHP hp, ULONG bus, ULONG low, ULONG high,
                    ULONG parent, ULONG depth, PULONG bridges)
{
    ULONG dev;
    ULONG fn;
    ULONG bdf;
    ULONG id;
    ULONG hdr;
    ULONG multi;
    ULONG first;
    ULONG k;
    ULONG j;
    ULONG sec;
    ULONG sub;
    ULONG rc;
    ULONG t;
    TBT_PCIHP_NODE *n;

    for (dev = 0; dev < 32UL; dev++) {
        first = 0;
        for (fn = 0; fn < 8UL; fn++) {
            bdf = XHCI_TBT_BDF(bus, dev, fn);
            if (!hpCfg(hp, bdf, XHCI_TBT_CFG_ID, &id)) {
                return TBT_PCIHP_WHY_ACCESS;
            }
            if ((id & 0xFFFFUL) == 0x0001UL) {
                return TBT_PCIHP_WHY_TRIES;
            }
            if ((id & 0xFFFFUL) == 0xFFFFUL || (id & 0xFFFFUL) == 0) {
                if (fn == 0) {
                    break;
                }
                continue;
            }
            if (hp->Nodes >= TBT_PCIHP_MAX_NODES) {
                return TBT_PCIHP_WHY_ROOM;
            }
            n = &hp->Node[hp->Nodes];
            n->Bdf = bdf;
            n->Id = id;
            n->Parent = parent;
            n->Fresh = 0;
            n->Skip = 0;
            n->Buses = 0;
            n->Mem = 0;
            n->Pf = 0;
            n->PfUp = 0;
            n->PfLimit = 0;
            n->Multi = 0;
            t = hpTold(hp, hp->AtPort, n);
            if (t < TBT_PCIHP_MAX_TOLD) {
                /* Told before: the host's, of which only the identity is
                   read (rdcutbt.h, the ownership). Its class and header's
                   Multi-Function bit are those read before it was told; it
                   is an endpoint (only endpoints are told), its BARs those
                   told, its Command never used. */
                n->Class = hp->Told[t].Class;
                n->Cmd = 0;
                n->Layout = 0;
                n->Multi = hp->Told[t].Multi;
                for (k = 0; k < 6; k++) {
                    n->Bar[k] = 0;
                    n->Size[k] = 0;
                    n->Place[k] = 0;
                    n->Held[k] = 0;
                }
                if (fn == 0) {
                    first = n->Multi;
                }
                hp->Nodes++;
                if (fn == 0 && !first) {
                    break;
                }
                continue;
            }
            if (!hpCfg(hp, bdf, XHCI_TBT_CFG_HEADER, &hdr) ||
                !hpCfg(hp, bdf, HP_CFG_CLASS, &n->Class) ||
                !hpCfg(hp, bdf, XHCI_TBT_CFG_COMMAND, &n->Cmd)) {
                return TBT_PCIHP_WHY_ACCESS;
            }
            if (hdr == HP_ALL_ONES || n->Cmd == HP_ALL_ONES) {
                return TBT_PCIHP_WHY_ACCESS;
            }
            n->Class = (n->Class >> 8) & 0x00FFFFFFUL;
            n->Cmd &= 0xFFFFUL;
            n->Layout = XHCI_TBT_HDR_LAYOUT((hdr >> 16) & 0xFFUL);
            multi = ((hdr >> 16) & XHCI_TBT_HDR_MF) != 0 ? 1UL : 0UL;
            n->Multi = multi;
            if (fn == 0) {
                first = multi;
            }
            if (n->Layout != 0 && n->Layout != XHCI_TBT_HDR_BRIDGE) {
                /* A CardBus bridge, or worse: nothing of this file's. */
                return TBT_PCIHP_WHY_CHAIN;
            }
            hp->Nodes++;
            if (!hpReadBars(hp, n)) {
                return TBT_PCIHP_WHY_ACCESS;
            }
            if (n->Layout == XHCI_TBT_HDR_BRIDGE) {
                (*bridges)++;
                if (depth >= XHCI_TBT_BRNUM_MAX_DEPTH ||
                    *bridges > XHCI_TBT_BRNUM_MAX_BRIDGES) {
                    return TBT_PCIHP_WHY_CHAIN;
                }
                if (!hpCfg(hp, bdf, XHCI_TBT_CFG_BUSES, &n->Buses) ||
                    !hpCfg(hp, bdf, XHCI_TBT_CFG_MEMWIN, &n->Mem) ||
                    !hpCfg(hp, bdf, XHCI_TBT_CFG_PFWIN, &n->Pf)) {
                    return TBT_PCIHP_WHY_ACCESS;
                }
                if (XHCI_TBT_PF_64BIT(n->Pf) &&
                    (!hpCfg(hp, bdf, XHCI_TBT_CFG_PFUPBASE, &n->PfUp) ||
                     !hpCfg(hp, bdf, XHCI_TBT_CFG_PFUPLIMIT, &n->PfLimit))) {
                    return TBT_PCIHP_WHY_ACCESS;
                }
                sec = (n->Buses >> 8) & 0xFFUL;
                sub = (n->Buses >> 16) & 0xFFUL;
                if ((n->Buses & 0xFFUL) != bus || sec <= bus || sec < low ||
                    sub < sec || sub > high) {
                    return TBT_PCIHP_WHY_CHAIN;
                }
                for (j = 0; j + 1 < hp->Nodes; j++) {
                    TBT_PCIHP_NODE *o = &hp->Node[j];

                    if (o->Layout == XHCI_TBT_HDR_BRIDGE &&
                        o->Parent == parent &&
                        sec <= ((o->Buses >> 16) & 0xFFUL) &&
                        sub >= ((o->Buses >> 8) & 0xFFUL)) {
                        /* Siblings overlapping, or a bus met twice. */
                        return TBT_PCIHP_WHY_CHAIN;
                    }
                }
                k = hp->Nodes - 1;
                rc = hpWalk(hp, sec, sec + 1UL, sub, k, depth + 1, bridges);
                if (rc != 0) {
                    return rc;
                }
            }
            if (fn == 0 && !first) {
                break;
            }
        }
    }
    return 0;
}

/* ---- intervals and windows -------------------------------------------- */

/* A memory window (20h) decoded: 1 when open, [*lo, *hi]. */
static ULONG hpMemWin(ULONG w, PULONG lo, PULONG hi)
{
    *lo = (w & 0xFFF0UL) << 16;
    *hi = (((w >> 16) & 0xFFF0UL) << 16) | 0x000FFFFFUL;
    return *lo <= *hi ? 1UL : 0UL;
}

/*
 * A prefetchable window decoded: 0 closed, 1 open below 4 GiB ([*lo, *hi]),
 * 2 open wholly above it (nothing of it below), 3 open across 4 GiB.
 */
static ULONG hpPfWin(const TBT_PCIHP_NODE *n, PULONG lo, PULONG hi)
{
    ULONG upLo;
    ULONG upHi;

    *lo = (n->Pf & 0xFFF0UL) << 16;
    *hi = (((n->Pf >> 16) & 0xFFF0UL) << 16) | 0x000FFFFFUL;
    upLo = XHCI_TBT_PF_64BIT(n->Pf) ? n->PfUp : 0UL;
    upHi = XHCI_TBT_PF_64BIT(n->Pf) ? n->PfLimit : 0UL;
    if (upLo > upHi || (upLo == upHi && *lo > *hi)) {
        return 0;
    }
    if (upLo != 0) {
        return 2;
    }
    return upHi != 0 ? 3UL : 1UL;
}

static ULONG hpOverlap(ULONG alo, ULONG ahi, ULONG blo, ULONG bhi)
{
    return (alo <= bhi && blo <= ahi) ? 1UL : 0UL;
}

/* `v` rounded up to a multiple of the power of two `a`; 0 when it wraps. */
static ULONG hpRound(ULONG v, ULONG a)
{
    if (v + (a - 1UL) < v) {
        return 0;
    }
    return (v + (a - 1UL)) & ~(a - 1UL);
}

/* The windows a node forwards: n == HP_NODE_PORT the port's own, read. */
typedef struct _HP_WINS {
    ULONG MemOpen;
    ULONG MemLo;
    ULONG MemHi;
    ULONG PfOpen;           /* hpPfWin's */
    ULONG PfLo;
    ULONG PfHi;
} HP_WINS;

static VOID hpWins(const TBT_PCIHP_NODE *n, HP_WINS *w)
{
    w->MemOpen = hpMemWin(n->Mem, &w->MemLo, &w->MemHi);
    w->PfOpen = hpPfWin(n, &w->PfLo, &w->PfHi);
}

/* An interval inside one the parent forwards. */
static ULONG hpInside(const HP_WINS *p, ULONG lo, ULONG hi)
{
    if (p->MemOpen && lo >= p->MemLo && hi <= p->MemHi) {
        return 1;
    }
    if (p->PfOpen == 1 && lo >= p->PfLo && hi <= p->PfHi) {
        return 1;
    }
    return 0;
}

/*
 * The windows of a chain kept from before checked (record 0059, section
 * 5.3): each open one inside a window its parent forwards, none across
 * 4 GiB, siblings' apart whatever their kinds. 0, or TBT_PCIHP_WHY_CHAIN.
 */
static ULONG hpCheckWindows(PTBT_PCIHP hp, const TBT_PCIHP_NODE *port)
{
    ULONG k;
    ULONG j;
    HP_WINS w;
    HP_WINS o;
    HP_WINS pw;

    for (k = 0; k < hp->Nodes; k++) {
        const TBT_PCIHP_NODE *n = &hp->Node[k];

        if (n->Layout != XHCI_TBT_HDR_BRIDGE) {
            continue;
        }
        hpWins(n, &w);
        if (w.PfOpen == 3) {
            return TBT_PCIHP_WHY_CHAIN;
        }
        hpWins(n->Parent == HP_NODE_PORT ? port : &hp->Node[n->Parent], &pw);
        if ((w.MemOpen && !hpInside(&pw, w.MemLo, w.MemHi)) ||
            (w.PfOpen == 1 && !hpInside(&pw, w.PfLo, w.PfHi))) {
            return TBT_PCIHP_WHY_CHAIN;
        }
        for (j = k + 1; j < hp->Nodes; j++) {
            const TBT_PCIHP_NODE *s = &hp->Node[j];

            if (s->Layout != XHCI_TBT_HDR_BRIDGE || s->Parent != n->Parent) {
                continue;
            }
            hpWins(s, &o);
            if ((w.MemOpen && o.MemOpen &&
                 hpOverlap(w.MemLo, w.MemHi, o.MemLo, o.MemHi)) ||
                (w.MemOpen && o.PfOpen == 1 &&
                 hpOverlap(w.MemLo, w.MemHi, o.PfLo, o.PfHi)) ||
                (w.PfOpen == 1 && o.MemOpen &&
                 hpOverlap(w.PfLo, w.PfHi, o.MemLo, o.MemHi)) ||
                (w.PfOpen == 1 && o.PfOpen == 1 &&
                 hpOverlap(w.PfLo, w.PfHi, o.PfLo, o.PfHi))) {
                return TBT_PCIHP_WHY_CHAIN;
            }
        }
    }
    return 0;
}

/* ---- the BARs --------------------------------------------------------- */

/* Node n is still the function read (its identity). */
static ULONG hpSame(PTBT_PCIHP hp, const TBT_PCIHP_NODE *n)
{
    ULONG id;

    return (hpCfg(hp, n->Bdf, XHCI_TBT_CFG_ID, &id) && id == n->Id) ? 1UL
                                                                     : 0UL;
}

/* One dword written while the function is the one read, and read back
   under `mask`: 1 when it holds. */
static ULONG hpPut(PTBT_PCIHP hp, const TBT_PCIHP_NODE *n, ULONG off,
                   ULONG value, ULONG mask)
{
    ULONG back;

    if (!hpSame(hp, n)) {
        return 0;
    }
    if (!hpWrite(hp, n->Bdf, off, 4, value)) {
        return 0;
    }
    return (hpCfg(hp, n->Bdf, off, &back) && (back & mask) == (value & mask))
               ? 1UL : 0UL;
}

/*
 * BAR k of node n sized as tbt_brnum.c's brBarSize sizes it: all-ones
 * written, read back, the value read first written back and read again.
 * n->Size[k] is 0 for an I/O BAR or an unimplemented one. 0 when it could
 * not be sized or does not fit 32 bits (one of 4 GiB or more, or above
 * HP_MAX_BAR): the function is then not placed; *lost is 1 where the value
 * read first did not read back.
 */
static ULONG hpSize(PTBT_PCIHP hp, TBT_PCIHP_NODE *n, ULONG k, PULONG lost)
{
    ULONG off;
    ULONG mask;
    ULONG back;
    ULONG got;

    *lost = 0;
    n->Size[k] = 0;
    if ((n->Bar[k] & 1UL) != 0) {
        return 1;
    }
    off = 0x10UL + 4UL * k;
    if (!hpSame(hp, n)) {
        return 0;
    }
    got = hpWrite(hp, n->Bdf, off, 4, HP_ALL_ONES) &&
          hpCfg(hp, n->Bdf, off, &mask);
    if (!hpSame(hp, n) || !hpWrite(hp, n->Bdf, off, 4, n->Bar[k]) ||
        !hpCfg(hp, n->Bdf, off, &back) || back != n->Bar[k]) {
        *lost = 1;
        return 0;
    }
    if (!got) {
        return 0;
    }
    mask &= 0xFFFFFFF0UL;
    if (mask == 0) {
        /* Unimplemented, or a 64-bit BAR of 4 GiB or more. */
        return ((n->Bar[k] >> 1) & 3UL) == 2UL ? 0UL : 1UL;
    }
    n->Size[k] = (~mask) + 1UL;
    return n->Size[k] <= HP_MAX_BAR ? 1UL : 0UL;
}

/* BAR k is the lower half of a 64-bit one. */
static ULONG hpWide(const TBT_PCIHP_NODE *n, ULONG k)
{
    return ((n->Bar[k] & 1UL) == 0 && ((n->Bar[k] >> 1) & 3UL) == 2UL)
               ? 1UL : 0UL;
}

/* Every memory BAR of node n sized; the upper half of a 64-bit one
   skipped. 0 when one could not be. */
static ULONG hpSizeAll(PTBT_PCIHP hp, TBT_PCIHP_NODE *n)
{
    ULONG k;
    ULONG last;
    ULONG lost;

    last = n->Layout == XHCI_TBT_HDR_BRIDGE ? 2UL : 6UL;
    for (k = 0; k < last; k++) {
        if (!hpSize(hp, n, k, &lost)) {
            if (lost) {
                hpLog(hp, "pcihp: BAR not put back", n->Bdf);
            }
            return 0;
        }
        if (hpWide(n, k)) {
            if (k + 1 >= last) {
                return 0;
            }
            k++;
        }
    }
    return 1;
}

/* ---- placement -------------------------------------------------------- */

/* The intervals in use on one bus while it is planned. */
typedef struct _HP_USE {
    ULONG Count;
    ULONG Lo[TBT_PCIHP_MAX_NODES + 2 * XHCI_TBT_BRNUM_MAX_BRIDGES];
    ULONG Hi[TBT_PCIHP_MAX_NODES + 2 * XHCI_TBT_BRNUM_MAX_BRIDGES];
} HP_USE;

#define HP_USE_MAX (TBT_PCIHP_MAX_NODES + 2 * XHCI_TBT_BRNUM_MAX_BRIDGES)

static ULONG hpUse(HP_USE *u, ULONG lo, ULONG hi)
{
    ULONG k;

    for (k = 0; k < u->Count; k++) {
        if (hpOverlap(lo, hi, u->Lo[k], u->Hi[k])) {
            return 0;
        }
    }
    if (u->Count >= HP_USE_MAX) {
        return 0;
    }
    u->Lo[u->Count] = lo;
    u->Hi[u->Count] = hi;
    u->Count++;
    return 1;
}

/*
 * The lowest address at or above `lo`, aligned to `size`, where `size`
 * bytes lie inside [lo, hi] apart from every interval in use: 1 with it in
 * *at, 0 when none (every sum checked for overflow).
 */
static ULONG hpFit(const HP_USE *u, ULONG lo, ULONG hi, ULONG size, PULONG at)
{
    ULONG a;
    ULONG k;
    ULONG moved;

    a = hpRound(lo, size);
    if (a == 0 && lo != 0) {
        return 0;
    }
    for (;;) {
        if (a < lo || a + (size - 1UL) < a || a + (size - 1UL) > hi) {
            return 0;
        }
        moved = 0;
        for (k = 0; k < u->Count; k++) {
            if (hpOverlap(a, a + (size - 1UL), u->Lo[k], u->Hi[k])) {
                if (u->Hi[k] == HP_ALL_ONES) {
                    return 0;
                }
                a = hpRound(u->Hi[k] + 1UL, size);
                if (a == 0) {
                    return 0;
                }
                moved = 1;
                break;
            }
        }
        if (!moved) {
            *at = a;
            return 1;
        }
    }
}

/* A function or bridge on the bus of node `parent`. */
static ULONG hpOnBus(const TBT_PCIHP_NODE *n, ULONG parent)
{
    return n->Parent == parent ? 1UL : 0UL;
}

/* The journal slot of a bridge in tbt_brnum.c's record, or MAX_BRIDGES. */
static ULONG hpBrSlot(PTBT_PCIHP hp, ULONG bdf)
{
    ULONG k;

    for (k = 0; k < XHCI_TBT_BRNUM_MAX_BRIDGES; k++) {
        if (hp->Br.Bdf[k] == bdf) {
            return k;
        }
    }
    return XHCI_TBT_BRNUM_MAX_BRIDGES;
}

static ULONG hpJournal(PTBT_PCIHP hp, ULONG node);

/*
 * One bus planned: what it holds placed in [lo, hi], nothing written but
 * the sizing of BARs that do not decode (record 0059, section 5.3). In
 * HP_M_NEW, every BAR of every endpoint and the own BARs of each bridge
 * tbt_brnum.c numbered or reopened, below the lowest child window; such a
 * bridge's Memory Space is turned off and read back off before its BARs
 * are sized (journalled: the pass puts it back). In
 * HP_M_KEPT, only BARs with no address, in what is free between the child
 * windows and the BARs that hold addresses. 0 when planned; 1 when the bus
 * is left alone (logged, nothing on it placed); TBT_PCIHP_WHY_* + 1 for a
 * refusal of the pass.
 */
#define HP_PLAN_AGAIN 0xFFFFUL  /* a function left out: the bus planned again */

static ULONG hpPlanOnce(PTBT_PCIHP hp, ULONG i, ULONG parent, ULONG lo,
                        ULONG hi, ULONG mode)
{
    HP_USE u;
    ULONG k;
    ULONG j;
    ULONG best;
    ULONG bestNode;
    ULONG bestBar;
    ULONG at;
    ULONG wlo;
    ULONG whi;
    ULONG align;
    ULONG lowest;
    ULONG lostAll;
    ULONG told;
    HP_WINS w;
    TBT_PCIHP_NODE *n;

    u.Count = 0;
    lowest = hi;
    lostAll = 0;
    align = HP_GRAIN;
    for (k = 0; k < hp->Nodes; k++) {
        if (hpOnBus(&hp->Node[k], parent)) {
            for (j = 0; j < 6; j++) {
                hp->Node[k].Place[j] = 0;
                hp->Node[k].Held[j] = 0;
            }
        }
    }
    /* The child windows on the bus, in use. */
    for (k = 0; k < hp->Nodes; k++) {
        n = &hp->Node[k];
        if (!hpOnBus(n, parent) || n->Layout != XHCI_TBT_HDR_BRIDGE) {
            continue;
        }
        hpWins(n, &w);
        if (w.PfOpen == 3) {
            return 1UL + TBT_PCIHP_WHY_CHAIN;
        }
        if (w.MemOpen) {
            if (!hpUse(&u, w.MemLo, w.MemHi)) {
                return 1UL + TBT_PCIHP_WHY_CHAIN;
            }
            if (w.MemLo == 0) {
                lostAll = 1;
            } else if (w.MemLo - 1UL < lowest) {
                lowest = w.MemLo - 1UL;
            }
        }
        if (w.PfOpen == 1 && !hpUse(&u, w.PfLo, w.PfHi)) {
            return 1UL + TBT_PCIHP_WHY_CHAIN;
        }
        if (mode == HP_M_NEW) {
            j = hpBrSlot(hp, n->Bdf);
            if (j < XHCI_TBT_BRNUM_MAX_BRIDGES && hp->Br.Align[j] > align) {
                align = hp->Br.Align[j];
            }
        }
    }
    /* What each function holds: sized where it does not decode. */
    for (k = 0; k < hp->Nodes; k++) {
        n = &hp->Node[k];
        if (!hpOnBus(n, parent)) {
            continue;
        }
        told = n->Layout == 0 ? hpTold(hp, i, n) : TBT_PCIHP_MAX_TOLD;
        if (told < TBT_PCIHP_MAX_TOLD) {
            /* Told before: the host's. Never written, not even sized; its
               BARs in use where they were told (record 0059, section 6.1). */
            n->Skip = 1;
            for (j = 0; j < 6; j++) {
                wlo = hp->Told[told].Base[j];
                whi = wlo + (hp->Told[told].Size[j] - 1UL);
                if (hp->Told[told].Size[j] != 0 &&
                    (wlo < lo || whi > hi || !hpUse(&u, wlo, whi))) {
                    hpLog(hp, "pcihp: bus left, told", n->Bdf);
                    return 1;
                }
            }
            continue;
        }
        if (n->Layout == XHCI_TBT_HDR_BRIDGE) {
            if (mode == HP_M_NEW) {
                n->Fresh = hpBrSlot(hp, n->Bdf) < XHCI_TBT_BRNUM_MAX_BRIDGES
                               ? 1UL : 0UL;
            }
            if (!n->Fresh) {
                /* Kept from before: never paused, its own BARs left as
                   found. While it forwards, a BAR of its own cannot be
                   sized, so nothing new goes on this bus. */
                if ((n->Cmd & HP_CMD_MEM) != 0) {
                    for (j = 0; j < 2; j++) {
                        if ((n->Bar[j] & 1UL) == 0) {
                            hpLog(hp, "pcihp: bus left, kept bridge",
                                  n->Bdf);
                            return 1;
                        }
                    }
                    continue;
                }
                if (!hpSizeAll(hp, n)) {
                    return 1UL + TBT_PCIHP_WHY_ACCESS;
                }
                for (j = 0; j < 2; j++) {
                    if (n->Size[j] != 0 && (n->Bar[j] & 0xFFFFFFF0UL) != 0) {
                        wlo = n->Bar[j] & 0xFFFFFFF0UL;
                        if (wlo + (n->Size[j] - 1UL) < wlo ||
                            !hpUse(&u, wlo, wlo + (n->Size[j] - 1UL))) {
                            hpLog(hp, "pcihp: bus left, BARs", n->Bdf);
                            return 1;
                        }
                    }
                    n->Size[j] = 0;
                }
                continue;
            }
            if (n->Skip) {
                continue;
            }
            /* Paused before it is sized: nothing below it is told yet, so
               nothing runs behind it. */
            if (!hpJournal(hp, k)) {
                return 1UL + TBT_PCIHP_WHY_ROOM;
            }
            /* Its two BARs written back by an undo; a sizing that could not
               put one back marks its own transaction failed (below). */
            hp->Journal[hp->Journaled - 1].Bars = 0x3UL;
            if (!hpPut(hp, n, XHCI_TBT_CFG_COMMAND, n->Cmd & ~HP_CMD_MEM,
                       HP_CMD_MEM)) {
                /* Its own transaction failed at its pause: left off. */
                hp->Journal[hp->Journaled - 1].Failed = 1;
                return 1UL + TBT_PCIHP_WHY_PLACE;
            }
        } else if ((n->Cmd & HP_CMD_DECODE) != 0) {
            /* Not this handle's. A BAR of it inside the window leaves the
               bus alone: its size cannot be read without moving it. */
            n->Skip = 1;
            for (j = 0; j < 6; j++) {
                wlo = n->Bar[j] & 0xFFFFFFF0UL;
                if ((n->Bar[j] & 1UL) == 0 && wlo != 0 && wlo >= lo &&
                    wlo <= hi) {
                    hpLog(hp, "pcihp: bus left, decodes", n->Bdf);
                    return 1;
                }
                if (hpWide(n, j)) {
                    j++;
                }
            }
            hpLog(hp, "pcihp: function decodes, left", n->Bdf);
            continue;
        }
        if (!hpSizeAll(hp, n)) {
            if (n->Layout == XHCI_TBT_HDR_BRIDGE && n->Fresh &&
                hp->Journaled != 0 &&
                hp->Journal[hp->Journaled - 1].Node == k) {
                /* Its own transaction failed: left off by the undo. */
                hp->Journal[hp->Journaled - 1].Failed = 1;
            }
            if (mode == HP_M_NEW || n->Layout == XHCI_TBT_HDR_BRIDGE) {
                return 1UL + TBT_PCIHP_WHY_PLACE;
            }
            n->Skip = 1;
            hpLog(hp, "pcihp: function not sized", n->Bdf);
            continue;
        }
        for (j = 0; j < 6; j++) {
            if (n->Size[j] == 0) {
                continue;
            }
            if (n->Size[j] > align) {
                align = n->Size[j];
            }
            wlo = n->Bar[j] & 0xFFFFFFF0UL;
            if (mode == HP_M_KEPT &&
                (wlo != 0 || (hpWide(n, j) && n->Bar[j + 1] != 0))) {
                /* Holds an address: in use where it is, checked. */
                whi = wlo + (n->Size[j] - 1UL);
                if ((hpWide(n, j) && n->Bar[j + 1] != 0) ||
                    whi < wlo || (wlo & (n->Size[j] - 1UL)) != 0 ||
                    wlo < lo || whi > hi || !hpUse(&u, wlo, whi)) {
                    hpLog(hp, "pcihp: bus left, BARs", n->Bdf);
                    return 1;
                }
                n->Place[j] = wlo;
                n->Held[j] = n->Size[j];
                n->Size[j] = 0;
            }
        }
    }
    if (mode == HP_M_NEW) {
        /* The room tbt_brnum.c reserved: from the bus's base rounded up as
           it rounds it, below the lowest child window. */
        wlo = hpRound(lo, align);
        if (wlo == 0 && lo != 0) {
            lostAll = 1;
        }
        lo = wlo;
        if (lowest < hi) {
            hi = lowest;
        }
        if (lo > hi) {
            lostAll = 1;
        }
    }
    /* Largest first, each aligned to its size. */
    for (;;) {
        best = 0;
        bestNode = 0;
        bestBar = 0;
        for (k = 0; k < hp->Nodes; k++) {
            n = &hp->Node[k];
            if (!hpOnBus(n, parent) || n->Skip ||
                (n->Layout == XHCI_TBT_HDR_BRIDGE && !n->Fresh)) {
                continue;
            }
            for (j = 0; j < 6; j++) {
                if (n->Size[j] > best && n->Place[j] == 0) {
                    best = n->Size[j];
                    bestNode = k;
                    bestBar = j;
                }
            }
        }
        if (best == 0) {
            break;
        }
        n = &hp->Node[bestNode];
        if (lostAll || !hpFit(&u, lo, hi, best, &at) ||
            !hpUse(&u, at, at + (best - 1UL))) {
            if (mode == HP_M_NEW) {
                return 1UL + TBT_PCIHP_WHY_PLACE;
            }
            /* Kept: the function unplaced, never written 0 (D2); what it
               was given in this plan given back. */
            n->Skip = 1;
            hpLog(hp, "pcihp: BAR does not fit", n->Bdf);
            return HP_PLAN_AGAIN;
        }
        n->Place[bestBar] = at;
    }
    return 0;
}

/*
 * One bus planned, again without each function that does not fit (one more
 * left out each time, so at most once per node): hpPlanOnce's results.
 */
static ULONG hpPlanBus(PTBT_PCIHP hp, ULONG i, ULONG parent, ULONG lo,
                       ULONG hi, ULONG mode)
{
    ULONG rc;
    ULONG k;

    for (k = 0; k <= TBT_PCIHP_MAX_NODES; k++) {
        rc = hpPlanOnce(hp, i, parent, lo, hi, mode);
        if (rc != HP_PLAN_AGAIN) {
            return rc;
        }
    }
    return 1UL + TBT_PCIHP_WHY_PLACE;
}

/* The pass's journal: node n written; 0 when the journal is full. */
static ULONG hpJournal(PTBT_PCIHP hp, ULONG node)
{
    if (hp->Journaled >= TBT_PCIHP_MAX_JOURNAL) {
        return 0;
    }
    hp->Journal[hp->Journaled].Node = node;
    hp->Journal[hp->Journaled].Bars = 0;
    hp->Journal[hp->Journaled].Cmd = 0;
    hp->Journal[hp->Journaled].Failed = 0;
    hp->Journaled++;
    return 1;
}

/* Every BAR of node n journalled in `bars` written back as read. 1 when
   each reads back. */
static ULONG hpBarsBack(PTBT_PCIHP hp, const TBT_PCIHP_NODE *n, ULONG bars)
{
    ULONG k;
    ULONG ok;

    ok = 1;
    for (k = 0; k < 6; k++) {
        if ((bars & (1UL << k)) != 0 &&
            !hpPut(hp, n, 0x10UL + 4UL * k, n->Bar[k], HP_ALL_ONES)) {
            ok = 0;
        }
    }
    return ok;
}

/*
 * One journal entry undone. An endpoint: its BARs and Command written back
 * as read. A bridge: Memory Space turned off and read back off first, its
 * BARs written back, its Command written back only when they all read back
 * and its own transaction did not fail; else Memory Space and Bus Master
 * left off (record 0059, section 5.3).
 */
static VOID hpUndoOne(PTBT_PCIHP hp, const TBT_PCIHP_JOURNAL *e)
{
    const TBT_PCIHP_NODE *n;
    ULONG ok;

    n = &hp->Node[e->Node];
    if (n->Layout == XHCI_TBT_HDR_BRIDGE) {
        if (!hpPut(hp, n, XHCI_TBT_CFG_COMMAND,
                   n->Cmd & ~(HP_CMD_MEM | HP_CMD_BM), HP_CMD_MEM)) {
            hpLog(hp, "pcihp: bridge not paused", n->Bdf);
            return;
        }
        ok = hpBarsBack(hp, n, e->Bars);
        if (!ok || e->Failed) {
            (VOID)hpPut(hp, n, XHCI_TBT_CFG_COMMAND,
                        n->Cmd & ~(HP_CMD_MEM | HP_CMD_BM),
                        HP_CMD_MEM | HP_CMD_BM);
            hpLog(hp, "pcihp: bridge left off", n->Bdf);
        } else if (!hpPut(hp, n, XHCI_TBT_CFG_COMMAND, n->Cmd,
                          HP_CMD_MEM | HP_CMD_BM)) {
            hpLog(hp, "pcihp: bridge not put back", n->Bdf);
        }
        return;
    }
    ok = hpBarsBack(hp, n, e->Bars);
    if (e->Cmd) {
        ok &= hpPut(hp, n, XHCI_TBT_CFG_COMMAND, n->Cmd, 0xFFFFUL);
    }
    if (!ok) {
        hpLog(hp, "pcihp: function not put back", n->Bdf);
    }
}

static VOID hpUndo(PTBT_PCIHP hp)
{
    ULONG k;

    for (k = hp->Journaled; k > 0; k--) {
        hpUndoOne(hp, &hp->Journal[k - 1]);
    }
    hp->Journaled = 0;
}

/* Node n's placed BARs written, each read back; a 64-bit one's upper half
   0. 0 when one does not hold. */
static ULONG hpWriteBars(PTBT_PCIHP hp, TBT_PCIHP_NODE *n,
                         TBT_PCIHP_JOURNAL *e)
{
    ULONG k;

    for (k = 0; k < 6; k++) {
        if (n->Size[k] == 0 || n->Place[k] == 0) {
            continue;
        }
        e->Bars |= 1UL << k;
        if (!hpPut(hp, n, 0x10UL + 4UL * k,
                   n->Place[k] | (n->Bar[k] & 0xFUL), 0xFFFFFFF0UL)) {
            return 0;
        }
        if (hpWide(n, k)) {
            e->Bars |= 1UL << (k + 1);
            if (!hpPut(hp, n, 0x10UL + 4UL * (k + 1), 0, HP_ALL_ONES)) {
                return 0;
            }
        }
    }
    return 1;
}

/*
 * Node k written as planned. An endpoint, its own transaction: Interrupt
 * Disable set and read back, its BARs written and read back; a failure
 * writes everything back and the function is not told (1 returned, the
 * pass going on). A bridge tbt_brnum.c numbered or reopened, paused by the
 * plan: its BARs, then its Command back as read only once they read back;
 * a failure refuses the pass (0), whose undo leaves it off.
 */
static ULONG hpWriteNode(PTBT_PCIHP hp, ULONG k)
{
    TBT_PCIHP_NODE *n;
    TBT_PCIHP_JOURNAL *e;
    ULONG j;
    ULONG any;

    n = &hp->Node[k];
    any = 0;
    for (j = 0; j < 6; j++) {
        if (n->Size[j] != 0 && n->Place[j] != 0) {
            any = 1;
        }
    }
    if (n->Layout == XHCI_TBT_HDR_BRIDGE) {
        /* Paused by the plan, its entry in the journal. */
        for (j = 0; j < hp->Journaled; j++) {
            if (hp->Journal[j].Node == k) {
                break;
            }
        }
        if (j == hp->Journaled) {
            return 0;
        }
        e = &hp->Journal[j];
        e->Failed = 1;
        if ((any && !hpWriteBars(hp, n, e)) ||
            !hpPut(hp, n, XHCI_TBT_CFG_COMMAND, n->Cmd,
                   HP_CMD_MEM | HP_CMD_BM)) {
            return 0;
        }
        e->Failed = 0;
        return 1;
    }
    if (!hpJournal(hp, k)) {
        return 0;
    }
    e = &hp->Journal[hp->Journaled - 1];
    e->Cmd = 1;
    if (!hpPut(hp, n, XHCI_TBT_CFG_COMMAND, n->Cmd | HP_CMD_INTX_OFF,
               HP_CMD_INTX_OFF | HP_CMD_DECODE) ||
        !hpWriteBars(hp, n, e)) {
        hpUndoOne(hp, e);
        hp->Journaled--;
        n->Skip = 1;
        hpLog(hp, "pcihp: function not placed", n->Bdf);
        return 1;
    }
    return 1;
}

/* The class code of an OHCI, EHCI or xHCI: the host's to start. */
static ULONG hpStarts(ULONG cls)
{
    return (cls == 0x0C0310UL || cls == 0x0C0320UL || cls == 0x0C0330UL)
               ? 1UL : 0UL;
}

/* Every endpoint placed by the pass told, now that it has ended well. */
static VOID hpTell(PTBT_PCIHP hp, ULONG i)
{
    ULONG k;
    ULONG t;
    ULONG j;
    TBT_PCIHP_NODE *n;

    for (k = 0; k < hp->Nodes; k++) {
        n = &hp->Node[k];
        if (n->Layout != 0 || n->Skip) {
            continue;
        }
        for (t = 0; t < TBT_PCIHP_MAX_TOLD; t++) {
            if (!hp->Told[t].Used) {
                break;
            }
        }
        if (t == TBT_PCIHP_MAX_TOLD) {
            /* Not reached: hpPlace counted the room first. */
            hpLog(hp, "pcihp: no room to tell", n->Bdf);
            continue;
        }
        (VOID)hpNextGeneration(hp);
        hp->Told[t].Used = 1;
        hp->Told[t].Port = i;
        hp->Told[t].Bdf = n->Bdf;
        hp->Told[t].Id = n->Id;
        hp->Told[t].Class = n->Class;
        hp->Told[t].Multi = n->Multi;
        hp->Told[t].Generation = hp->Generation;
        hp->Told[t].Start = hpStarts(n->Class);
        hp->Told[t].Claimed = 0;
        hp->Told[t].StopAsked = 0;
        hp->Told[t].Stopped = 0;
        hp->Told[t].Refused = 0;
        for (j = 0; j < 6; j++) {
            hp->Told[t].Base[j] = n->Place[j];
            hp->Told[t].Size[j] = n->Place[j] == 0 ? 0UL
                                  : n->Size[j] != 0 ? n->Size[j] : n->Held[j];
        }
        if (!hp->Told[t].Start) {
            hpLog(hp, "pcihp: placed, not started, class", n->Class);
        }
        hpTellTold(hp, TBT_PCIHP_EV_PLACED, &hp->Told[t]);
    }
}

/*
 * The functions below the port placed: the chain walked (and, kept from
 * before, checked whole), each bus planned, then written, then told. 0
 * when the pass ended well; a TBT_PCIHP_WHY_* for a refusal, everything
 * the pass wrote written back.
 */
static ULONG hpPlace(PTBT_PCIHP hp, ULONG i, ULONG mode)
{
    PTBT_PCIHP_PORT p;
    TBT_PCIHP_NODE port;
    ULONG bridges;
    ULONG rc;
    ULONG k;
    ULONG lo;
    ULONG hi;
    HP_WINS w;

    p = &hp->Port[i];
    hp->Nodes = 0;
    hp->Journaled = 0;
    port.Bdf = p->Bdf;
    port.Pf = 0;
    port.PfUp = 0;
    port.PfLimit = 0;
    if (!hpCfg(hp, p->Bdf, XHCI_TBT_CFG_MEMWIN, &port.Mem) ||
        !hpCfg(hp, p->Bdf, XHCI_TBT_CFG_PFWIN, &port.Pf) ||
        (XHCI_TBT_PF_64BIT(port.Pf) &&
         (!hpCfg(hp, p->Bdf, XHCI_TBT_CFG_PFUPBASE, &port.PfUp) ||
          !hpCfg(hp, p->Bdf, XHCI_TBT_CFG_PFUPLIMIT, &port.PfLimit)))) {
        return TBT_PCIHP_WHY_ACCESS;
    }
    bridges = 0;
    rc = hpWalk(hp, hp->AtSec, hp->AtSec + 1UL, hp->AtSub, HP_NODE_PORT, 0,
                &bridges);
    if (hp->Pending || hp->Dropped || hp->Failed) {
        /* A guard below met: the read stops, nothing placed. */
        return rc == 0 ? TBT_PCIHP_WHY_TRIES : rc;
    }
    if (rc != 0) {
        return rc;
    }
    if (mode == HP_M_KEPT) {
        rc = hpCheckWindows(hp, &port);
        if (rc != 0) {
            return rc;
        }
    }
    hpWins(&port, &w);
    if (!w.MemOpen) {
        return TBT_PCIHP_WHY_PLACE;
    }
    /* Room to tell every endpoint not told before, counted before the
       planner's first write. */
    lo = 0;
    for (k = 0; k < hp->Nodes; k++) {
        if (hp->Node[k].Layout == 0 &&
            hpTold(hp, i, &hp->Node[k]) == TBT_PCIHP_MAX_TOLD) {
            lo++;
        }
    }
    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        if (hp->Told[k].Used) {
            lo++;
        }
    }
    if (lo > TBT_PCIHP_MAX_TOLD) {
        return TBT_PCIHP_WHY_ROOM;
    }
    /* Each bus planned: the port's secondary, then each bridge's. */
    for (k = HP_NODE_PORT;; k++) {
        if (k == HP_NODE_PORT) {
            lo = w.MemLo;
            hi = w.MemHi;
        } else {
            if (k >= hp->Nodes) {
                break;
            }
            if (hp->Node[k].Layout != XHCI_TBT_HDR_BRIDGE ||
                !hpMemWin(hp->Node[k].Mem, &lo, &hi)) {
                if (hp->Node[k].Layout == XHCI_TBT_HDR_BRIDGE) {
                    /* A closed window: nothing below it decodes memory. */
                    ULONG j;

                    for (j = 0; j < hp->Nodes; j++) {
                        if (hp->Node[j].Parent == k) {
                            hp->Node[j].Skip = 1;
                            if (hp->Node[j].Layout == 0 &&
                                hp->Node[j].Cmd == 0 &&
                                hpTold(hp, i, &hp->Node[j]) ==
                                    TBT_PCIHP_MAX_TOLD) {
                                /* No window is written on a kept chain. */
                                hpLog(hp, "pcihp: behind a closed window",
                                      hp->Node[j].Bdf);
                            }
                        }
                    }
                }
                continue;
            }
        }
        rc = hpPlanBus(hp, i, k, lo, hi, mode);
        if (rc > 1 || (rc == 1 && mode == HP_M_NEW)) {
            /* A new chain is this pass's whole: a bus it cannot place
               refuses it. */
            hpUndo(hp);
            return rc > 1 ? rc - 1UL : TBT_PCIHP_WHY_PLACE;
        }
        if (rc == 1) {
            ULONG j;

            /* The bus left alone: nothing on it placed. */
            for (j = 0; j < hp->Nodes; j++) {
                if (hp->Node[j].Parent == k) {
                    hp->Node[j].Skip = 1;
                    hp->Node[j].Fresh = 0;
                }
            }
        }
    }
    /* Written: the bridges first, the forwarding the endpoints need. */
    for (k = 0; k < hp->Nodes; k++) {
        if (hp->Node[k].Layout == XHCI_TBT_HDR_BRIDGE && hp->Node[k].Fresh &&
            !hpWriteNode(hp, k)) {
            hpUndo(hp);
            return TBT_PCIHP_WHY_PLACE;
        }
    }
    for (k = 0; k < hp->Nodes; k++) {
        if (hp->Node[k].Layout == 0 && !hp->Node[k].Skip &&
            !hpWriteNode(hp, k)) {
            hpUndo(hp);
            return TBT_PCIHP_WHY_ROOM;
        }
    }
    if (hp->Pending || hp->Dropped || hp->Failed) {
        hpUndo(hp);
        return TBT_PCIHP_WHY_ACCESS;
    }
    hpTell(hp, i);
    hp->Journaled = 0;
    return 0;
}

/* ---- the arrival ------------------------------------------------------ */

static VOID hpArrival(PTBT_PCIHP_PORT p)
{
    p->Tries = 0;
    p->Attempts = 0;
    p->Guards = 0;
    p->LinkSeen = 0;
    p->NextTry = 0;
}

static VOID hpRefuse(PTBT_PCIHP hp, ULONG i, ULONG why)
{
    TBT_PCIHP_EVENT ev;
    PTBT_PCIHP_PORT p;

    p = &hp->Port[i];
    p->State = TBT_PCIHP_S_REFUSED;
    hpEvZero(&ev);
    ev.Kind = TBT_PCIHP_EV_REFUSED;
    ev.Port = p->Bdf;
    ev.Why = why;
    ev.Outcome = hp->Br.Outcome;
    ev.WinOutcome = hp->Br.WinOutcome;
    if (why == TBT_PCIHP_WHY_FOREIGN) {
        ev.Bdf = hp->ForeignBdf;
    }
    hpLog(hp, "pcihp: port refused", p->Bdf);
    hpLog(hp, "pcihp: why", why);
    hpLog(hp, "pcihp: outcome", hp->Br.Outcome);
    hpLog(hp, "pcihp: window outcome", hp->Br.WinOutcome);
    hpPush(hp, &ev);
}

/*
 * One attempt at the arrival below port i (record 0059, sections 5.1 to
 * 5.3): the numbering and windows by tbt_brnum.c through the guarded
 * accessors, then the BARs. Returns HP_A_*.
 */
static ULONG hpAttempt(PTBT_PCIHP hp, ULONG i, ULONG again)
{
    PTBT_PCIHP_PORT p;
    ULONG k;
    ULONG buses;
    ULONG flags;
    ULONG out;
    ULONG rc;
    ULONG mode;

    p = &hp->Port[i];
    p->Attempts++;
    hp->AtPort = i;
    hp->Pending = 0;
    hp->PendingMs = hp->Now;
    hp->Dropped = 0;
    hp->Foreign = 0;
    hp->ForeignBdf = XHCI_TBT_NO_BDF;
    hp->NewPass = 0;
    hp->Failed = 0;
    hp->SeenCount = 0;
    hp->AtLast = (p->Tries + 1UL >= TBT_PCIHP_TRIES) ? 1UL : 0UL;
    hp->AtAgain = again;
    hp->Br.Outcome = 0;
    hp->Br.WinOutcome = 0;
    if (!hpRaw(hp, p->Bdf, XHCI_TBT_CFG_BUSES, &buses) ||
        buses == HP_ALL_ONES) {
        hp->AtPort = TBT_PCIHP_MAX_PORTS;
        hpRefuse(hp, i, TBT_PCIHP_WHY_ACCESS);
        return HP_A_REFUSED;
    }
    hp->AtSec = (buses >> 8) & 0xFFUL;
    hp->AtSub = (buses >> 16) & 0xFFUL;
    flags = XHCI_TBT_BRNUM_F_WINDOWS;
    if (!hp->AtLast) {
        flags |= XHCI_TBT_BRNUM_F_WAIT_EMPTY;
    }
    if (again) {
        /* A look again numbers nothing and writes no window: tbt_brnum.c
           is not called (it would size what it meets, the host's
           functions among them); the chain is read as it stands, and one
           not numbered is refused by the walk. */
        hp->Br.Outcome = XHCI_TBT_BRNUM_NUMBERED;
        hp->Br.WinOutcome = XHCI_TBT_BRWIN_NONE;
        hp->Br.Functions = 1;
        hp->Br.UndoFailed = 0;
        for (k = 0; k < XHCI_TBT_BRNUM_MAX_BRIDGES; k++) {
            hp->Br.Bdf[k] = XHCI_TBT_NO_BDF;
        }
        out = XHCI_TBT_BRNUM_NUMBERED;
    } else {
        hp->InBrnum = 1;
        out = XhciTbtNumberBridgesAt(&hp->Cfg, p->Bdf, p->Bdf, 0, flags,
                                     hpGo, hp, &hp->Br);
        hp->InBrnum = 0;
    }
    rc = 0;
    mode = HP_M_NEW;
    if (out == XHCI_TBT_BRNUM_NUMBERED) {
        /* A chain numbered before, and every look again: kept, what holds
           addresses in use. */
        mode = HP_M_KEPT;
    }
    if (!hp->Pending && !hp->Dropped && !hp->Failed &&
        (out == XHCI_TBT_BRNUM_NUMBERED ||
         (out == XHCI_TBT_BRNUM_NONE && hp->Br.Functions != 0) ||
         ((out == XHCI_TBT_BRNUM_DONE || out == XHCI_TBT_BRNUM_REOPENED) &&
          hp->Br.WinOutcome == XHCI_TBT_BRWIN_DONE))) {
        rc = hpPlace(hp, i, mode);
    }
    hp->AtPort = TBT_PCIHP_MAX_PORTS;
    if (hp->Dropped) {
        hpRefuse(hp, i, TBT_PCIHP_WHY_LINK);
        return HP_A_REFUSED;
    }
    if (hp->Failed) {
        hpRefuse(hp, i, TBT_PCIHP_WHY_ACCESS);
        return HP_A_REFUSED;
    }
    if (hp->Pending) {
        if ((out == XHCI_TBT_BRNUM_DONE || out == XHCI_TBT_BRNUM_REOPENED) &&
            hp->Br.WinOutcome == XHCI_TBT_BRWIN_DONE) {
            /* Not reached: the go callback refuses every write once a
               guard is pending, and the window stage ends with one. */
            hpRefuse(hp, i, TBT_PCIHP_WHY_BRNUM);
            return HP_A_REFUSED;
        }
        if (hp->NewPass) {
            p->Tries = 0;
        }
        p->NextTry = hp->PendingMs;
        return HP_A_PENDING;
    }
    if (hp->NewPass) {
        /* Counted afresh from this attempt. */
        p->Tries = 0;
    }
    if (rc == 0 && (out == XHCI_TBT_BRNUM_NUMBERED ||
                    (out == XHCI_TBT_BRNUM_NONE && hp->Br.Functions != 0) ||
                    ((out == XHCI_TBT_BRNUM_DONE ||
                      out == XHCI_TBT_BRNUM_REOPENED) &&
                     hp->Br.WinOutcome == XHCI_TBT_BRWIN_DONE))) {
        return HP_A_PLACED;
    }
    if (rc == TBT_PCIHP_WHY_TRIES || out == XHCI_TBT_BRNUM_NOT_READY ||
        (out == XHCI_TBT_BRNUM_NONE && hp->Br.Functions == 0)) {
        p->Tries++;
        if (p->Tries >= TBT_PCIHP_TRIES) {
            hpRefuse(hp, i, TBT_PCIHP_WHY_TRIES);
            return HP_A_REFUSED;
        }
        p->NextTry = hp->Now + TBT_PCIHP_TRY_MS;
        return HP_A_RETRY;
    }
    if (rc != 0) {
        hpRefuse(hp, i, rc);
        return HP_A_REFUSED;
    }
    if (out == XHCI_TBT_BRNUM_STALE && hp->Foreign) {
        hpRefuse(hp, i, TBT_PCIHP_WHY_FOREIGN);
        return HP_A_REFUSED;
    }
    if (hp->Br.UndoFailed != 0) {
        hpLog(hp, "pcihp: not put back", hp->Br.UndoFailed);
    }
    hpRefuse(hp, i, TBT_PCIHP_WHY_BRNUM);
    return HP_A_REFUSED;
}

/* ---- the slot --------------------------------------------------------- */

/* A command carrying out the button's request, its Slot Status `v` showing a
   card changed since it was last cleared (a latch whose clear failed is an
   old one): neither written nor held, the next look seeing the change. */
static ULONG hpChanged(PTBT_PCIHP hp, PTBT_PCIHP_PORT p, ULONG v)
{
    /* an old latch read clear is retired: set again, it is a new one */
    p->Unacked &= (v >> 16);
    return (hp->Commit &&
            ((v >> 16) & HP_STA_PDC & ~p->Unacked) != 0) ? 1UL : 0UL;
}

/*
 * One Slot Control command: `mask` replaced with `value`, the power
 * indicator's part left out where the slot has none. One at a time (record
 * 0059, section 5.6): 0, nothing written, while the last has not completed
 * and its second has not passed. 1 only when the bits asked read back; a
 * write that failed or did not hold is a command all the same (its effect
 * unknown, the next one waits for it) and answers 0, so that the state it
 * was for is not entered and the command is made again at a later look.
 */
static ULONG hpCommand(PTBT_PCIHP hp, PTBT_PCIHP_PORT p, ULONG mask,
                       ULONG value)
{
    ULONG v;
    ULONG ok;

    if (p->CmdBusy) {
        return 0;
    }
    if ((p->SlotCap & HP_SLOTCAP_PIP) == 0) {
        mask &= ~HP_CTL_PIC;
        value &= ~HP_CTL_PIC;
    }
    if ((p->SlotCap & HP_SLOTCAP_PCP) == 0) {
        mask &= ~HP_CTL_PCC;
        value &= ~HP_CTL_PCC;
    }
    if (mask == 0) {
        /* nothing to write: the card's change is read all the same */
        if (hp->Commit && (!hpRaw(hp, p->Bdf, p->Cap + HP_SLOTCTL, &v) ||
                           v == HP_ALL_ONES || hpChanged(hp, p, v))) {
            return 0;
        }
        return 1;
    }
    if (!hpRaw(hp, p->Bdf, p->Cap + HP_SLOTCTL, &v) || v == HP_ALL_ONES) {
        hpLog(hp, "pcihp: Slot Control not read", p->Bdf);
        return 0;
    }
    if (hpChanged(hp, p, v)) {
        return 0;
    }
    v = ((v & 0xFFFFUL) & ~mask) | value;
    ok = hpRawWrite(hp, p->Bdf, p->Cap + HP_SLOTCTL, 2, v);
    if ((p->SlotCap & HP_SLOTCAP_NCCS) == 0) {
        p->CmdBusy = 1;
        p->CmdDeadline = hp->Now + TBT_PCIHP_CMD_MS;
    }
    if (!ok || !hpRaw(hp, p->Bdf, p->Cap + HP_SLOTCTL, &v) ||
        v == HP_ALL_ONES || (v & mask) != value) {
        hpLog(hp, "pcihp: Slot Control not held", p->Bdf);
        return 0;
    }
    return hpChanged(hp, p, v) ? 0UL : 1UL;
}

/* An arrival begun at `eventMs`: the guard of the watched port first. */
static VOID hpSettle(PTBT_PCIHP_PORT p, ULONG eventMs)
{
    hpArrival(p);
    p->Refused = 0;
    p->State = TBT_PCIHP_S_SETTLING;
    p->EventMs = eventMs;
}

/* The power-on command: an inserted card, or the button. */
static VOID hpPowerOn(PTBT_PCIHP hp, PTBT_PCIHP_PORT p)
{
    if (hpCommand(hp, p, HP_CTL_PCC | HP_CTL_PIC, HP_CTL_PIC_ON)) {
        hpArrival(p);
        p->State = TBT_PCIHP_S_POWERING;
        p->EventMs = hp->Now;
    }
}

/* Every stop asked answered. With none refused, power off by a command that
   leaves the indicator, every function told gone. With one refused the
   request is withdrawn (record 0124): the power left as it is, the
   indicator on again (the PCI Express Base Specification, section 6.7.1.5,
   gives a cancelled request's indicator), each function asked given a new
   generation and told kept, so that an answer to this request names none
   of a later one, and the port placed again. A function that has left is
   owed no answer; a refusal it gave stands. Until the command holds, the
   port stays in stopping and is tried at a later look. */
static VOID hpStopsDone(PTBT_PCIHP hp, ULONG i)
{
    PTBT_PCIHP_PORT p;
    TBT_PCIHP_EVENT ev;
    TBT_PCIHP_TOLD *t;
    ULONG reason;
    ULONG k;
    ULONG done;

    p = &hp->Port[i];
    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        t = &hp->Told[k];
        if (t->Used && t->Port == i && t->StopAsked && !t->Stopped &&
            !t->Refused) {
            return;
        }
    }
    reason = p->Refused;
    /* The functions may have been read since the look's Slot Status: the
       command reads it again, for a host that knows KEPT, and is not made or
       not taken as made for a card changed meanwhile. */
    hp->Commit = hp->OldHost ? 0UL : 1UL;
    done = hpCommand(hp, p, reason != 0 ? HP_CTL_PIC : HP_CTL_PCC,
                     reason != 0 ? HP_CTL_PIC_ON : HP_CTL_PCC);
    hp->Commit = 0;
    if (!done) {
        return;
    }
    if (reason != 0) {
        for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
            t = &hp->Told[k];
            if (!t->Used || t->Port != i || !t->StopAsked) {
                continue;
            }
            t->StopAsked = 0;
            t->Stopped = 0;
            t->Refused = 0;
            t->Generation = hpNextGeneration(hp);
            hpEvZero(&ev);
            ev.Kind = TBT_PCIHP_EV_KEPT;
            ev.Port = p->Bdf;
            ev.Bdf = t->Bdf;
            ev.Id = t->Id;
            ev.Class = t->Class;
            ev.Generation = t->Generation;
            ev.Start = t->Start;
            ev.Why = reason;
            hpPush(hp, &ev);
        }
        p->Refused = 0;
        hpLog(hp, "pcihp: slot kept on, port", p->Bdf);
        hpLog(hp, "pcihp: stop refused", reason);
        p->State = TBT_PCIHP_S_PLACED;
        return;
    }
    hpGoneAll(hp, i);
    /* a look again owed for this card goes with its power */
    p->Rescan = 0;
    p->State = TBT_PCIHP_S_POWERING_OFF;
    p->Deadline = hp->Now + TBT_PCIHP_POWEROFF_MS;
}

/* A function left, or could not be read, while the button's request ran:
   the request is refused, and no later one takes the power off this card
   (record 0124), since what was lost cannot be asked. */
static VOID hpLost(PTBT_PCIHP_PORT p)
{
    p->Left = 1;
    if (p->Refused == 0) {
        p->Refused = TBT_PCIHP_STOP_OTHER;
    }
}

/* The functions told below port i read again: FFFFh or another identity is
   gone, the second a look again owed. From the button's press to the
   decision (not for a host of an earlier minor) one gone or not read, a
   Configuration Request Retry Status among them, is hpLost's; outside that,
   a function answering Retry Status is not gone for those hosts. */
static VOID hpRemoval(PTBT_PCIHP hp, ULONG i)
{
    PTBT_PCIHP_PORT p;
    TBT_PCIHP_TOLD *t;
    ULONG k;
    ULONG v;
    ULONG asking;

    p = &hp->Port[i];
    asking = (!hp->OldHost && (p->State == TBT_PCIHP_S_STOP_WINDOW ||
                               p->State == TBT_PCIHP_S_STOPPING ||
                               p->Button)) ? 1UL : 0UL;
    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        t = &hp->Told[k];
        if (!t->Used || t->Port != i) {
            continue;
        }
        if (!hpRaw(hp, t->Bdf, XHCI_TBT_CFG_ID, &v) ||
            (!hp->OldHost && (v & 0xFFFFUL) == 0x0001UL)) {
            if (asking) {
                hpLost(p);
            }
            continue;
        }
        if ((v & 0xFFFFUL) == 0xFFFFUL || v != t->Id) {
            if (asking) {
                hpLost(p);
            }
            hpTellTold(hp, TBT_PCIHP_EV_GONE, t);
            t->Used = 0;
            if ((v & 0xFFFFUL) != 0xFFFFUL) {
                p->Rescan = 1;
            }
        }
    }
}

/*
 * The watched port's own guard, then the next attempt when due (record
 * 0059, section 5.2): for an arrival (SETTLING) and for a look again of a
 * placed port (`again`), which runs the same guard and tries over the chain
 * as it stands. Returns HP_A_*, or HP_A_WAIT with nothing attempted.
 */
#define HP_A_WAIT       4UL

static ULONG hpSeries(PTBT_PCIHP hp, ULONG i, ULONG link, ULONG again)
{
    PTBT_PCIHP_PORT p;
    ULONG due;
    ULONG a;

    p = &hp->Port[i];
    if (p->Report) {
        if (!link) {
            if (p->LinkSeen && p->Attempts != 0) {
                hpRefuse(hp, i, TBT_PCIHP_WHY_LINK);
                return HP_A_REFUSED;
            }
            /* Not up yet: looked at again at the period. */
            p->LinkSeen = 0;
            return HP_A_WAIT;
        }
        if (!p->LinkSeen) {
            p->LinkSeen = 1;
            p->LinkMs = hp->Now;
        }
        due = p->LinkMs + TBT_PCIHP_LINK_MS;
    } else {
        due = p->EventMs + TBT_PCIHP_NOLINK_MS;
    }
    if (!HP_DUE(hp->Now, due)) {
        p->Due = hpEarlier(hp->Now, p->Due, due);
        return HP_A_WAIT;
    }
    if (p->Attempts != 0 && !HP_DUE(hp->Now, p->NextTry)) {
        p->Due = hpEarlier(hp->Now, p->Due, p->NextTry);
        return HP_A_WAIT;
    }
    a = hpAttempt(hp, i, again);
    hpLog(hp, "pcihp: attempt", (p->Attempts << 16) | (hp->Br.Outcome << 8) | a);
    if (a == HP_A_PENDING || a == HP_A_RETRY) {
        p->Due = hpEarlier(hp->Now, p->Due, p->NextTry);
    }
    return a;
}

/* One look at port i (record 0059, sections 5.2, 5.6 and 5.7). */
static VOID hpLook(PTBT_PCIHP hp, ULONG i, ULONG kick)
{
    PTBT_PCIHP_PORT p;
    ULONG v;
    ULONG lsta;
    ULONG ctl;
    ULONG sta;
    ULONG ev;
    ULONG fresh;
    ULONG link;
    ULONG present;
    ULONG off;
    ULONG a;
    ULONG k;
    ULONG was;
    ULONG done;

    p = &hp->Port[i];
    was = p->State;
    if (kick && !hp->OldHost && (p->State == TBT_PCIHP_S_STOP_WINDOW ||
                                 p->State == TBT_PCIHP_S_STOPPING)) {
        /* kept for a port that may be kept on, before anything can fail */
        p->Rescan = 1;
    }
    p->Looked = 1;
    p->Due = hp->Now + TBT_PCIHP_PERIOD_MS;
    if (!hpRaw(hp, p->Bdf, p->Cap + HP_SLOTCTL, &v) || v == HP_ALL_ONES ||
        !hpRaw(hp, p->Bdf, p->Cap + XHCI_TBT_PCIE_LINKSTA, &lsta)) {
        hpLog(hp, "pcihp: port not read", p->Bdf);
        return;
    }
    ctl = v & 0xFFFFUL;
    sta = (v >> 16) & 0xFFFFUL;
    link = (p->Report && ((lsta >> 16) & XHCI_TBT_LINKSTA_DLLLA) != 0)
               ? 1UL : 0UL;
    ev = sta & HP_STA_EVENTS;
    /* An event whose clear failed at an earlier look and that reads set
       again is that same latch, not a new event: acted on once (a press
       of the button read twice would cancel the ejection it began). Its
       clear is made again; an event read clear is forgotten. */
    fresh = ev & ~p->Unacked;
    if (ev != 0) {
        /* Only the bits read set written back: a clear of more is dropped
           by some (WINUSB 1.4, 1868). */
        p->Unacked = hpRawWrite(hp, p->Bdf, p->Cap + HP_SLOTSTA, 2, ev)
                         ? 0UL : ev;
    } else {
        p->Unacked = 0;
    }
    ev = fresh;
    if ((ev & HP_STA_CC) != 0 ||
        (p->CmdBusy && HP_DUE(hp->Now, p->CmdDeadline))) {
        p->CmdBusy = 0;
    }
    if ((ev & HP_STA_ABP) != 0 && (p->SlotCap & HP_SLOTCAP_PCP) != 0) {
        p->Button = 1;
    }
    present = ((sta & HP_STA_PDS) != 0 || link) ? 1UL : 0UL;
    p->Present = present;
    off = (p->SlotCap & HP_SLOTCAP_PCP) != 0 && (ctl & HP_CTL_PCC) != 0
              ? 1UL : 0UL;

    switch (p->State) {
    case TBT_PCIHP_S_EMPTY:
        if (present) {
            p->Button = 0;
            if (off) {
                hpPowerOn(hp, p);
            } else {
                hpSettle(p, hp->Now);
            }
        } else if (p->Button && off) {
            /* The button on an empty slot whose power is off: powered on,
               as WINUSB 1.4 (1887-1891). */
            hpPowerOn(hp, p);
            if (p->State == TBT_PCIHP_S_POWERING) {
                p->Button = 0;
            }
        } else {
            p->Button = 0;
        }
        break;
    case TBT_PCIHP_S_POWERING:
        if (!p->CmdBusy) {
            if (present) {
                p->State = TBT_PCIHP_S_SETTLING;
            } else {
                p->State = TBT_PCIHP_S_EMPTY;
            }
        }
        break;
    case TBT_PCIHP_S_SETTLING:
        if (!present) {
            p->State = TBT_PCIHP_S_EMPTY;
            break;
        }
        break;
    case TBT_PCIHP_S_PLACED:
        if (p->Button && present && !hp->OldHost && (ev & HP_STA_PDC) != 0) {
            /* taken out and put back since the last look: the press was for
               a card that has gone, or the new one's before it was told */
            hpGoneAll(hp, i);
            p->Button = 0;
            p->State = TBT_PCIHP_S_EMPTY;
            break;
        }
        hpRemoval(hp, i);
        if (!present) {
            hpGoneAll(hp, i);
            p->State = TBT_PCIHP_S_EMPTY;
            break;
        }
        if (p->Button && p->Left) {
            /* never powered off by the button: the indicator stays on */
            p->Button = 0;
            hpLog(hp, "pcihp: press refused, a function was lost, port",
                  p->Bdf);
            break;
        }
        /* a look again owed is made before a press is taken, so that what
           it finds is asked */
        if (p->Button && (hp->OldHost || p->Rescan == 0)) {
            if (kick && !hp->OldHost) {
                p->Rescan = 1;
            }
            if (hpCommand(hp, p, HP_CTL_PIC, HP_CTL_PIC_BLINK)) {
                p->Button = 0;
                p->State = TBT_PCIHP_S_STOP_WINDOW;
                p->Deadline = hp->Now + TBT_PCIHP_WINDOW_MS;
            }
            break;
        }
        if (kick || p->Rescan == 1) {
            /* A look again: an arrival's history of its own, counted from
               this look as an arrival's is from its event. */
            hpArrival(p);
            p->EventMs = hp->Now;
            p->Rescan = 2;
        }
        if (p->Rescan == 2) {
            a = hpSeries(hp, i, link, 1);
            if (a == HP_A_PLACED || a == HP_A_REFUSED) {
                p->Rescan = 0;
                p->Tries = 0;
                if (a == HP_A_REFUSED && hpToldCount(hp, i) != 0) {
                    /* What was told stays the host's: a refused look
                       again takes nothing away. */
                    p->State = TBT_PCIHP_S_PLACED;
                }
            }
        }
        break;
    case TBT_PCIHP_S_STOP_WINDOW:
        if (present && !hp->OldHost && (ev & HP_STA_PDC) != 0) {
            /* taken out and put back between two looks */
            hpGoneAll(hp, i);
            p->State = TBT_PCIHP_S_EMPTY;
            break;
        }
        hpRemoval(hp, i);
        if (!present) {
            hpGoneAll(hp, i);
            p->State = TBT_PCIHP_S_EMPTY;
            break;
        }
        if (p->Button || p->Left) {
            /* the second press, or a function lost: the request cancelled */
            hp->Commit = hp->OldHost ? 0UL : 1UL;
            done = hpCommand(hp, p, HP_CTL_PIC, HP_CTL_PIC_ON);
            hp->Commit = 0;
            if (done) {
                p->Button = 0;
                p->Refused = 0;
                p->State = TBT_PCIHP_S_PLACED;
            }
            break;
        }
        if (HP_DUE(hp->Now, p->Deadline)) {
            /* the functions' reads may have taken long: no stop is told for
               a card changed meanwhile, the next look seeing it */
            if (!hp->OldHost) {
                if (!hpRaw(hp, p->Bdf, p->Cap + HP_SLOTCTL, &v) ||
                    v == HP_ALL_ONES) {
                    break;
                }
                hp->Commit = 1;
                k = hpChanged(hp, p, v);
                hp->Commit = 0;
                if (k) {
                    break;
                }
            }
            p->State = TBT_PCIHP_S_STOPPING;
            for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
                if (hp->Told[k].Used && hp->Told[k].Port == i &&
                    (hp->Told[k].Start || hp->Told[k].Claimed)) {
                    hp->Told[k].StopAsked = 1;
                    hpTellTold(hp, TBT_PCIHP_EV_STOP, &hp->Told[k]);
                }
            }
            hpStopsDone(hp, i);
        } else if (HP_DUE(p->Due, p->Deadline)) {
            p->Due = p->Deadline;
        }
        break;
    case TBT_PCIHP_S_STOPPING:
        if (!present) {
            hpGoneAll(hp, i);
            p->State = TBT_PCIHP_S_EMPTY;
            break;
        }
        /* A press now is no cancel: the window is over (dropped). A card
           taken out and put back between two looks is a card gone; a function
           that has left, or another at its place, is told gone and owes no
           answer. A host of an earlier minor is served as before. */
        p->Button = 0;
        if (!hp->OldHost) {
            if ((ev & HP_STA_PDC) != 0) {
                hpGoneAll(hp, i);
                p->State = TBT_PCIHP_S_EMPTY;
                break;
            }
            if (off) {
                /* the power is off already, a power off made and not read
                   back: nothing left to keep on */
                hpGoneAll(hp, i);
                p->Rescan = 0;
                p->State = TBT_PCIHP_S_POWERING_OFF;
                p->Deadline = hp->Now + TBT_PCIHP_POWEROFF_MS;
                break;
            }
            hpRemoval(hp, i);
        }
        hpStopsDone(hp, i);
        break;
    case TBT_PCIHP_S_POWERING_OFF:
        /* At least a second, whatever else happens meanwhile. */
        p->Button = 0;
        if (HP_DUE(hp->Now, p->Deadline)) {
            if (hpCommand(hp, p, HP_CTL_PIC, HP_CTL_PIC_OFF)) {
                p->State = TBT_PCIHP_S_EJECTED;
            }
        } else if (HP_DUE(p->Due, p->Deadline)) {
            p->Due = p->Deadline;
        }
        break;
    case TBT_PCIHP_S_EJECTED:
        if ((sta & HP_STA_PDS) == 0) {
            p->Button = 0;
            p->State = TBT_PCIHP_S_EMPTY;
        } else if (p->Button) {
            hpPowerOn(hp, p);
            if (p->State == TBT_PCIHP_S_POWERING) {
                p->Button = 0;
            }
        }
        break;
    case TBT_PCIHP_S_REFUSED:
    default:
        p->Button = 0;
        if (!present) {
            p->State = TBT_PCIHP_S_EMPTY;
        } else if (kick) {
            hpSettle(p, hp->Now);
        }
        break;
    }

    if (p->State == TBT_PCIHP_S_EMPTY) {
        p->Left = 0;        /* the card is out */
    }

    if (p->State == TBT_PCIHP_S_SETTLING) {
        a = hpSeries(hp, i, link, 0);
        if (a == HP_A_PLACED) {
            p->State = TBT_PCIHP_S_PLACED;
            p->Tries = 0;
        }
    }
    if (p->CmdBusy) {
        p->Due = hpEarlier(hp->Now, p->Due, p->CmdDeadline);
    }
    if (p->State != was) {
        /* Each change of a port's state, for the log: the port, the state
           it left and the one it entered, Slot Control and Status. */
        hpLog(hp, "pcihp: port", p->Bdf);
        hpLog(hp, "pcihp: state", (was << 8) | p->State);
        hpLog(hp, "pcihp: slot", v);
    }
}

/* ---- the entries ------------------------------------------------------ */

ULONG TbtPciHpInit(PTBT_PCIHP hp, const TBT_PCIHP_IO *io, const ULONG *ports,
                   ULONG count, PULONG which)
{
    ULONG k;
    ULONG off;
    ULONG v;
    ULONG caps;
    ULONG slot;
    ULONG lc;
    PUCHAR b;
    PTBT_PCIHP_PORT p;

    b = (PUCHAR)hp;
    for (k = 0; k < sizeof(*hp); k++) {
        b[k] = 0;
    }
    *which = 0;
    hp->Io = *io;
    hp->AtPort = TBT_PCIHP_MAX_PORTS;
    hp->Cfg.Read = hpRead;
    hp->Cfg.Write = hpWrite;
    hp->Cfg.Context = hp;
    hp->Raw.Read = io->Read;
    hp->Raw.Write = io->Write;
    hp->Raw.Context = io->Context;
    for (k = 0; k < XHCI_TBT_BRNUM_MAX_BRIDGES; k++) {
        hp->Br.Bdf[k] = XHCI_TBT_NO_BDF;
    }
    if (io->Read == NULL || io->Write == NULL) {
        return TBT_PCIHP_NO_WRITER;
    }
    for (k = TBT_PCIHP_MAX_PORTS; k < count; k++) {
        /* WINUSB 1.4's HP_MAX: a seventeenth is logged, not watched. */
        hpLog(hp, "pcihp: port not watched", ports[k]);
    }
    if (count > TBT_PCIHP_MAX_PORTS) {
        count = TBT_PCIHP_MAX_PORTS;
    }
    for (k = 0; k < count; k++) {
        p = &hp->Port[k];
        *which = k;
        p->Bdf = ports[k];
        if (!hpRaw(hp, p->Bdf, XHCI_TBT_CFG_ID, &p->Id)) {
            return TBT_PCIHP_ACCESS;
        }
        v = XhciTbtFindCapStatus(&hp->Raw, p->Bdf, XHCI_TBT_CAP_PCIE, &off);
        if (v == XHCI_TBT_CAP_FAILED) {
            return TBT_PCIHP_ACCESS;
        }
        if (v != XHCI_TBT_CAP_FOUND) {
            return TBT_PCIHP_BAD_PORT;
        }
        if (!hpRaw(hp, p->Bdf, off + XHCI_TBT_PCIE_CAPS, &caps) ||
            !hpRaw(hp, p->Bdf, off + XHCI_TBT_PCIE_SLOTCAP, &slot) ||
            !hpRaw(hp, p->Bdf, off + XHCI_TBT_PCIE_LINKCAP, &lc)) {
            return TBT_PCIHP_ACCESS;
        }
        caps = (caps >> 16) & 0xFFFFUL;
        if (!XhciTbtPcieHotPlug(caps, slot)) {
            return TBT_PCIHP_BAD_PORT;
        }
        for (v = 0; v < k; v++) {
            if (hp->Port[v].Bdf == p->Bdf) {
                return TBT_PCIHP_BAD_PORT;
            }
        }
        p->Cap = off;
        p->Caps = caps;
        p->SlotCap = slot;
        p->Report = (lc & XHCI_TBT_LINKCAP_DLLLARC) ? 1UL : 0UL;
        p->State = TBT_PCIHP_S_EMPTY;
    }
    hp->Ports = count;
    *which = 0;
    return TBT_PCIHP_OK;
}

VOID TbtPciHpWork(PTBT_PCIHP hp, ULONG nowMs, ULONG kicks, PULONG nextMs)
{
    ULONG i;
    ULONG next;
    ULONG kick;

    hp->Now = nowMs;
    hp->KickPending |= kicks;
    next = nowMs + TBT_PCIHP_PERIOD_MS;
    for (i = 0; i < hp->Ports; i++) {
        kick = (hp->KickPending >> i) & 1UL;
        if (kick || !hp->Port[i].Looked || HP_DUE(nowMs, hp->Port[i].Due)) {
            if (hp->EventCount != 0) {
                /* No look until the host has read the events: one look
                   makes at most what the queue holds, so none is lost and
                   no state is entered without its events. */
                next = nowMs;
                continue;
            }
            hp->KickPending &= ~(1UL << i);
            hpLook(hp, i, kick);
        }
        next = hpEarlier(nowMs, next, hp->Port[i].Due);
    }
    *nextMs = next;
}

ULONG TbtPciHpPortIndex(const TBT_PCIHP *hp, ULONG bdf)
{
    ULONG i;

    for (i = 0; i < hp->Ports; i++) {
        if (hp->Port[i].Bdf == bdf) {
            return i;
        }
    }
    return TBT_PCIHP_MAX_PORTS;
}

ULONG TbtPciHpEvent(PTBT_PCIHP hp, PTBT_PCIHP_EVENT ev)
{
    if (hp->EventCount == 0) {
        return 0;
    }
    *ev = hp->Event[hp->EventHead];
    hp->EventHead = (hp->EventHead + 1UL) % TBT_PCIHP_MAX_EVENTS;
    hp->EventCount--;
    return 1;
}

ULONG TbtPciHpClaim(PTBT_PCIHP hp, ULONG bdf, ULONG generation)
{
    TBT_PCIHP_TOLD *t;
    ULONG k;

    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        t = &hp->Told[k];
        if (t->Used && t->Bdf == bdf && t->Generation == generation &&
            !t->Start) {
            t->Claimed = 1;
            /* The window already over: asked now, before the power off. */
            if (hp->Port[t->Port].State == TBT_PCIHP_S_STOPPING &&
                !t->StopAsked) {
                t->StopAsked = 1;
                hpTellTold(hp, TBT_PCIHP_EV_STOP, t);
            }
            return 1;
        }
    }
    return 0;
}

ULONG TbtPciHpStopped(PTBT_PCIHP hp, ULONG bdf, ULONG generation)
{
    ULONG k;

    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        if (hp->Told[k].Used && hp->Told[k].Bdf == bdf &&
            hp->Told[k].Generation == generation && hp->Told[k].StopAsked &&
            !hp->Told[k].Stopped && hp->Told[k].Refused == 0) {
            hp->Told[k].Stopped = 1;
            return 1;
        }
    }
    hp->StaleAnswers++;
    return 0;
}

ULONG TbtPciHpStopRefused(PTBT_PCIHP hp, ULONG bdf, ULONG generation,
                          ULONG reason)
{
    ULONG k;

    if (hp->OldHost) {
        return 0;
    }
    if (reason < TBT_PCIHP_STOP_UNWRITTEN || reason > TBT_PCIHP_STOP_OTHER) {
        return 0;
    }
    for (k = 0; k < TBT_PCIHP_MAX_TOLD; k++) {
        if (hp->Told[k].Used && hp->Told[k].Bdf == bdf &&
            hp->Told[k].Generation == generation && hp->Told[k].StopAsked &&
            !hp->Told[k].Stopped && hp->Told[k].Refused == 0) {
            hp->Told[k].Refused = 1;
            if (hp->Port[hp->Told[k].Port].Refused == 0 ||
                reason < hp->Port[hp->Told[k].Port].Refused) {
                hp->Port[hp->Told[k].Port].Refused = reason;
            }
            hpLog(hp, "pcihp: stop refused", bdf);
            hpLog(hp, "pcihp: refused for", reason);
            return 1;
        }
    }
    hp->StaleAnswers++;
    return 0;
}
