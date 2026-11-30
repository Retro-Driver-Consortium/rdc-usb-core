/*
 * rdcutbv.c - the connection manager's view (design record 0064, section
 * 3): the nodes of rdcutbt.h's RdcuTbtView built from tier A's state as
 * the last pass left it, the routers and the firmware's devices by the
 * status record's builder (cm_status.c), the host router, the adapters and
 * the tunnels from the software connection manager's records. Written new
 * here; pure: it reads no register and calls no service.
 *
 * What the view knows is what tier A keeps (record 0064, section 3.2): an
 * adapter's lane state only for a host port's lane 0 read on tier A's own
 * path for the port's present connection, a tunnel's ends from the
 * adapters tier A paired with the port, no bandwidth.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcuhost.h"
#include "rdcutbt.h"
#include "rdcutypes.h"
#include "tbt_regs.h"
#include "tbt_ring.h"
#include "tbt_icm.h"
#include "tbt_u4cm.h"
#include "cm_statb.h"
#include "rdcutbv.h"

/* The contract states the status record's encodings: they must stay its. */
RDCU_C_ASSERT(TbvApproved, RDCU_TBT_APPR_APPROVED == CM_ST_APPR_APPROVED);
RDCU_C_ASSERT(TbvBoot, RDCU_TBT_APPR_BOOT == CM_ST_APPR_BOOT);
RDCU_C_ASSERT(TbvRejected, RDCU_TBT_APPR_REJECTED == CM_ST_APPR_REJECTED);
RDCU_C_ASSERT(TbvFailed, RDCU_TBT_APPR_FAILED == CM_ST_APPR_FAILED);
RDCU_C_ASSERT(TbvUnanswered, RDCU_TBT_APPR_UNANSWERED == CM_ST_APPR_UNANSWERED);
RDCU_C_ASSERT(TbvPending, RDCU_TBT_APPR_PENDING == CM_ST_APPR_PENDING);
RDCU_C_ASSERT(TbvHeld, RDCU_TBT_APPR_HELD == CM_ST_APPR_HELD);
RDCU_C_ASSERT(TbvGenTbt3, RDCU_TBT_GEN_TBT3 == CM_ST_GEN_TBT3);
RDCU_C_ASSERT(TbvGenUsb4, RDCU_TBT_GEN_USB4 == CM_ST_GEN_USB4);
RDCU_C_ASSERT(TbvSingle, RDCU_TBT_LANES_SINGLE == CM_ST_LANES_SINGLE);
RDCU_C_ASSERT(TbvBonded, RDCU_TBT_LANES_BONDED == CM_ST_LANES_BONDED);
RDCU_C_ASSERT(TbvTunNone, RDCU_TBT_TUN_NONE == CM_ST_TUN_NONE);
RDCU_C_ASSERT(TbvTunUp, RDCU_TBT_TUN_UP == CM_ST_TUN_UP);
RDCU_C_ASSERT(TbvTunPreserved, RDCU_TBT_TUN_PRESERVED == CM_ST_TUN_PRESERVED);
RDCU_C_ASSERT(TbvTunFailed, RDCU_TBT_TUN_FAILED == CM_ST_TUN_FAILED);
RDCU_C_ASSERT(TbvTunEjected, RDCU_TBT_TUN_EJECTED == CM_ST_TUN_EJECTED);
RDCU_C_ASSERT(TbvTunUnknown, RDCU_TBT_TUN_UNKNOWN == CM_ST_TUN_UNKNOWN);
RDCU_C_ASSERT(TbvNone, RDCU_TBT_VIEW_NONE == CM_ST_UNKNOWN);
RDCU_C_ASSERT(TbvName, RDCU_TBT_VIEW_NAME_BYTES == CM_ST_NAME_BYTES);
RDCU_C_ASSERT(TbvAdpLane, RDCU_TBT_ADP_LANE == TBT_ADP_TYPE_LANE);
RDCU_C_ASSERT(TbvAdpPcieDown, RDCU_TBT_ADP_PCIE_DOWN == TBT_ADP_TYPE_PCIE_DOWN);
RDCU_C_ASSERT(TbvAdpPcieUp, RDCU_TBT_ADP_PCIE_UP == TBT_ADP_TYPE_PCIE_UP);
RDCU_C_ASSERT(TbvAdpUsb3Down, RDCU_TBT_ADP_USB3_DOWN == TBT_ADP_TYPE_USB3_DOWN);
RDCU_C_ASSERT(TbvAdpUsb3Up, RDCU_TBT_ADP_USB3_UP == TBT_ADP_TYPE_USB3_UP);
RDCU_C_ASSERT(TbvAdpDpIn, RDCU_TBT_ADP_DP_IN == TBT_ADP_TYPE_DP_IN);
RDCU_C_ASSERT(TbvAdpDpOut, RDCU_TBT_ADP_DP_OUT == TBT_ADP_TYPE_DP_OUT);
RDCU_C_ASSERT(TbvAdpHi, RDCU_TBT_ADP_HI == TBT_ADP_TYPE_HI);
/* Every router the software connection manager holds an entry of fits the
 * record, so that the walk below and the builder's meet one to one. */
RDCU_C_ASSERT(TbvRouters, TBT_U4_MAX_PORTS + TBT_U4_MAX_KIDS + TBT_U4_MAX_LINKS <= CM_ST_MAX_ROUTERS);
RDCU_C_ASSERT(TbvDevices, TBT_ICM_MAX_DEVICES <= CM_ST_MAX_ROUTERS);

/* The writer: the caller's buffer, the nodes written and the nodes a whole
 * view has. */
typedef struct _TBV_OUT {
    UCHAR *Buf;
    RDCU_SIZE Max;
    ULONG Nodes;
    ULONG Needed;
} TBV_OUT;

/* Context: any; pure; writes only its arguments. */
static VOID tbvCopy(UCHAR *to, const UCHAR *from, ULONG n)
{
    while (n-- != 0) {
        *to++ = *from++;
    }
}

/* Context: any; pure. A word of the status record at `o` of `b`. */
static ULONG tbvGet(const UCHAR *b, ULONG o)
{
    return (ULONG)b[o] | ((ULONG)b[o + 1] << 8) | ((ULONG)b[o + 2] << 16) |
           ((ULONG)b[o + 3] << 24);
}

/* Context: any; pure; writes only the node. Every field not known. */
static VOID tbvBlank(RDCU_TBT_VIEW_NODE *n, ULONG kind)
{
    UCHAR *b;
    ULONG i;

    b = (UCHAR *)n;
    for (i = 0; i < sizeof(*n); i++) {
        b[i] = 0;
    }
    n->Kind = kind;
    n->Known = 0;
    n->Flags = 0;
    n->Depth = RDCU_TBT_VIEW_NONE;
    n->Port = RDCU_TBT_VIEW_NONE;
    n->Ids = RDCU_TBT_VIEW_NONE;
    n->RouteLo = RDCU_TBT_VIEW_NONE;
    n->RouteHi = RDCU_TBT_VIEW_NONE;
    n->Type = RDCU_TBT_VIEW_NONE;
    n->State = RDCU_TBT_VIEW_NONE;
    n->Approval = RDCU_TBT_VIEW_NONE;
    n->Gen = RDCU_TBT_VIEW_NONE;
    n->Lanes = RDCU_TBT_VIEW_NONE;
    n->Tunnels = RDCU_TBT_VIEW_NONE;
    n->Src = RDCU_TBT_VIEW_NONE;
    n->Dst = RDCU_TBT_VIEW_NONE;
    n->NearRouteLo = RDCU_TBT_VIEW_NONE;
    n->NearRouteHi = RDCU_TBT_VIEW_NONE;
    n->BwUp = RDCU_TBT_VIEW_NONE;
    n->BwDown = RDCU_TBT_VIEW_NONE;
    n->Adapters = RDCU_TBT_VIEW_NONE;
    n->ShortId = RDCU_TBT_VIEW_NONE;
    n->Security = RDCU_TBT_VIEW_NONE;
    n->Firmware = RDCU_TBT_VIEW_NONE;
}

/* Context: any; writes only the caller's buffer. A node counted, and
 * written where it fits whole; the order is kept, so a short buffer holds
 * the view's first nodes. */
static VOID tbvPut(TBV_OUT *o, const RDCU_TBT_VIEW_NODE *n)
{
    RDCU_SIZE at;

    o->Needed++;
    at = sizeof(RDCU_TBT_VIEW_HEAD) + (RDCU_SIZE)o->Nodes * sizeof(*n);
    if (o->Nodes + 1 != o->Needed || at > o->Max || o->Max - at < sizeof(*n)) {
        return;
    }
    tbvCopy(o->Buf + at, (const UCHAR *)n, sizeof(*n));
    o->Nodes++;
}

/* Context: any; pure; writes only the node. */
static VOID tbvRoute(RDCU_TBT_VIEW_NODE *n, const TBT_ROUTE *r)
{
    n->RouteLo = r->Lo;
    n->RouteHi = r->Hi;
    n->Known |= RDCU_TBT_VK_ROUTE;
}

/* Context: any; pure. A router's generation word as the status record
 * writes it for a router the software connection manager read. */
static ULONG tbvGen(const TBT_U4_ROUTER *r)
{
    if (r->Tbt3) {
        return RDCU_TBT_GEN_TBT3 | ((r->TbtGen & 0xFFUL) << 8);
    }
    return RDCU_TBT_GEN_USB4 | ((r->Usb4Version & 0xFFUL) << 8);
}

/* Context: any; pure; writes only the node. The flags of a known
 * generation. */
static VOID tbvGenFlags(RDCU_TBT_VIEW_NODE *n)
{
    if ((n->Known & RDCU_TBT_VK_GEN) == 0) {
        return;
    }
    if ((n->Gen & 0xFFUL) == RDCU_TBT_GEN_USB4) {
        n->Flags |= RDCU_TBT_VF_USB4;
    } else if ((n->Gen & 0xFFUL) == RDCU_TBT_GEN_TBT3) {
        n->Flags |= RDCU_TBT_VF_TBT3;
    }
}

/* Context: any; pure; writes only the node. A name of the record's
 * entry, known when it is not empty. */
static VOID tbvName(char *to, const UCHAR *from, ULONG *known, ULONG bit)
{
    if (from[0] == 0) {
        return;
    }
    tbvCopy((UCHAR *)to, from, RDCU_TBT_VIEW_NAME_BYTES);
    to[RDCU_TBT_VIEW_NAME_BYTES - 1] = 0;
    *known |= bit;
}

/* Context: any; pure; writes only the node. The fields a router's or a
 * device's node takes from its entry of the status record (cm_status.h):
 * each word the record marks unknown left not known. The place word gives
 * the port in 7:0 and the depth in 15:8; the port state is taken where
 * `state` asks for it. */
static VOID tbvEntry(RDCU_TBT_VIEW_NODE *n, const UCHAR *e, BOOLEAN state)
{
    ULONG v;
    ULONG t;
    ULONG s;

    v = tbvGet(e, CM_ST_E_PLACE);
    n->Port = v & 0xFFUL;
    n->Depth = (v >> 8) & 0xFFUL;
    n->Known |= RDCU_TBT_VK_PORT | RDCU_TBT_VK_DEPTH;
    v = tbvGet(e, CM_ST_E_IDS);
    if (v != CM_ST_UNKNOWN) {
        n->Ids = v;
        n->Known |= RDCU_TBT_VK_IDS;
    }
    v = tbvGet(e, CM_ST_E_ROUTE_LO);
    if (v != CM_ST_UNKNOWN) {
        n->RouteLo = v;
        n->RouteHi = tbvGet(e, CM_ST_E_ROUTE_HI);
        n->Known |= RDCU_TBT_VK_ROUTE;
    }
    if (state) {
        n->State = tbvGet(e, CM_ST_E_PORT_STATE);
        n->Known |= RDCU_TBT_VK_STATE;
    }
    v = tbvGet(e, CM_ST_E_APPROVAL);
    if (v != CM_ST_APPR_UNKNOWN) {
        n->Approval = v;
        n->Known |= RDCU_TBT_VK_APPROVAL;
    }
    v = tbvGet(e, CM_ST_E_GEN);
    if ((v & 0xFFUL) != CM_ST_GEN_UNKNOWN) {
        n->Gen = v;
        n->Known |= RDCU_TBT_VK_GEN;
    }
    v = tbvGet(e, CM_ST_E_LANES);
    if (v != CM_ST_LANES_UNKNOWN) {
        n->Lanes = v;
        n->Known |= RDCU_TBT_VK_LANES;
    }
    v = tbvGet(e, CM_ST_E_TUNNELS);
    s = 0;
    for (t = 0; t < 3; t++) {
        if (((v >> (4 * t)) & 0xFUL) != CM_ST_TUN_UNKNOWN) {
            s |= RDCU_TBT_VK_TUN_PCIE << t;
        }
    }
    if (s != 0) {
        n->Tunnels = v;
        n->Known |= s;
    }
    v = tbvGet(e, CM_ST_E_SHORT_ID);
    if (v != CM_ST_UNKNOWN) {
        n->ShortId = v;
        n->Known |= RDCU_TBT_VK_SHORT_ID;
    }
    tbvName(n->Vendor, e + CM_ST_E_VENDOR, &n->Known, RDCU_TBT_VK_VENDOR);
    tbvName(n->Model, e + CM_ST_E_MODEL, &n->Known, RDCU_TBT_VK_MODEL);
}

/* Context: any; writes only the caller's buffer. The adapters of a router
 * tier A holds a record of, each read present, in adapter order: its type,
 * and for a host lane 0 tier A read for the port's present connection, its
 * LANE_ADP_CS_1 (`cm` is given for the host router alone). */
static VOID tbvAdapters(TBV_OUT *o, const TBT_U4_ROUTER *r, ULONG depth,
                        const TBT_U4CM *cm)
{
    RDCU_TBT_VIEW_NODE n;
    const TBT_U4_PORT *p;
    ULONG a;
    ULONG i;

    for (a = 1; a <= r->MaxAdp && a < TBT_U4_MAX_ADP; a++) {
        if (!r->Adp[a].Present || r->Adp[a].Type == TBT_ADP_TYPE_UNUSED) {
            continue;
        }
        tbvBlank(&n, RDCU_TBT_VN_ADAPTER);
        n.Depth = depth;
        n.Port = a;
        n.Type = r->Adp[a].Type;
        n.Known |= RDCU_TBT_VK_DEPTH | RDCU_TBT_VK_PORT | RDCU_TBT_VK_TYPE;
        n.Flags |= RDCU_TBT_VF_ACTIVE;
        tbvRoute(&n, &r->Route);
        for (i = 0; cm != NULL && i < cm->PortCount && i < TBT_U4_MAX_PORTS; i++) {
            p = &cm->Ports[i];
            if (p->Lane0 == a && p->LinkSeen &&
                p->LinkGeneration == p->Generation) {
                n.State = p->LinkLane1;
                n.Known |= RDCU_TBT_VK_STATE;
                break;
            }
        }
        tbvPut(o, &n);
    }
}

/* Context: any; pure. The first adapter of `type` a router holds, else 0,
 * as tier A pairs them. */
static ULONG tbvFirstOf(const TBT_U4_ROUTER *r, ULONG type)
{
    ULONG a;

    for (a = 1; a <= r->MaxAdp && a < TBT_U4_MAX_ADP; a++) {
        if (r->Adp[a].Present && r->Adp[a].Type == type) {
            return a;
        }
    }
    return 0;
}

/* Context: any; writes only the caller's buffer. One tunnel: its type,
 * its state (up, or kept as found), the near router's adapter `src` (0:
 * not known) and route, the far router's first adapter of `upType` (0
 * for none: not known) and route. */
static VOID tbvTunnel(TBV_OUT *o, ULONG type, ULONG port, ULONG depth,
                      const TBT_U4_ROUTER *nearR, ULONG src,
                      const TBT_U4_ROUTER *farR, ULONG upType,
                      BOOLEAN found)
{
    RDCU_TBT_VIEW_NODE n;
    ULONG dst;

    tbvBlank(&n, RDCU_TBT_VN_TUNNEL);
    n.Type = type;
    n.Port = port;
    n.Depth = depth;
    n.State = found ? RDCU_TBT_TUN_PRESERVED : RDCU_TBT_TUN_UP;
    n.Known |= RDCU_TBT_VK_TYPE | RDCU_TBT_VK_PORT | RDCU_TBT_VK_DEPTH |
               RDCU_TBT_VK_STATE;
    n.Flags |= RDCU_TBT_VF_ACTIVE | (found ? RDCU_TBT_VF_FOUND : 0);
    tbvRoute(&n, &farR->Route);
    n.NearRouteLo = nearR->Route.Lo;
    n.NearRouteHi = nearR->Route.Hi;
    n.Known |= RDCU_TBT_VK_NEAR_ROUTE;
    if (src != 0) {
        n.Src = src;
        n.Known |= RDCU_TBT_VK_SRC;
    }
    dst = upType != 0 ? tbvFirstOf(farR, upType) : 0;
    if (dst != 0) {
        n.Dst = dst;
        n.Known |= RDCU_TBT_VK_DST;
    }
    tbvPut(o, &n);
}

/* Context: any; writes only the caller's buffer. The software connection
 * manager's routers, adapters and tunnels, in the status record's order:
 * the host router, each host port's router, each kid, each link below
 * depth 1. */
static VOID tbvSoftware(TBV_OUT *o, const TBT_U4CM *u4, const UCHAR *rec)
{
    RDCU_TBT_VIEW_NODE n;
    const TBT_U4_PORT *p;
    const TBT_U4_KID *k;
    const TBT_U4_LINK *l;
    const TBT_U4_ROUTER *hr;
    ULONG count;
    ULONG e;
    ULONG i;

    count = tbvGet(rec, CM_ST_O_ROUTER_COUNT);
    e = 0;
    hr = &u4->HostRouter;
    if (hr->Present) {
        tbvBlank(&n, RDCU_TBT_VN_ROUTER);
        n.Depth = 0;
        n.Ids = (hr->Vendor & 0xFFFFUL) | ((hr->Device & 0xFFFFUL) << 16);
        n.Gen = tbvGen(hr);
        n.Adapters = hr->MaxAdp;
        n.Known |= RDCU_TBT_VK_DEPTH | RDCU_TBT_VK_IDS | RDCU_TBT_VK_GEN |
                   RDCU_TBT_VK_ADAPTERS;
        tbvRoute(&n, &hr->Route);
        tbvGenFlags(&n);
        /* No approval is known of the host router: not marked active. */
        tbvPut(o, &n);
        tbvAdapters(o, hr, 0, u4);
    }
    for (i = 0; i < u4->PortCount && i < TBT_U4_MAX_PORTS; i++) {
        p = &u4->Ports[i];
        if (p->State == TBT_U4_EMPTY && !p->Dev.Present) {
            continue;       /* the builder's own rule: no entry */
        }
        if (e >= count) {
            return;
        }
        tbvBlank(&n, RDCU_TBT_VN_ROUTER);
        tbvEntry(&n, rec + CM_ST_HDR_BYTES + e * CM_ST_ENTRY_BYTES, TRUE);
        e++;
        if (p->Dev.Present) {
            n.Adapters = p->Dev.MaxAdp;
            n.Known |= RDCU_TBT_VK_ADAPTERS;
        }
        tbvGenFlags(&n);
        if ((n.Known & RDCU_TBT_VK_APPROVAL) != 0 &&
            n.Approval == RDCU_TBT_APPR_APPROVED) {
            n.Flags |= RDCU_TBT_VF_ACTIVE;
        }
        tbvPut(o, &n);
        if (!p->Dev.Present) {
            continue;
        }
        tbvAdapters(o, &p->Dev, 1, NULL);
        if (p->Pcie.Up) {
            tbvTunnel(o, RDCU_TBT_VT_PCIE, p->Index, 1, hr, p->PcieDown,
                      &p->Dev, TBT_ADP_TYPE_PCIE_UP, p->Pcie.Preserved);
        }
        if (p->Usb3.Up) {
            tbvTunnel(o, RDCU_TBT_VT_USB3, p->Index, 1, hr, p->Usb3Down,
                      &p->Dev, TBT_ADP_TYPE_USB3_UP, p->Usb3.Preserved);
        }
        if (p->DpPreserved) {
            /* Tier A records only that one was found: its ends are not
             * known. */
            tbvTunnel(o, RDCU_TBT_VT_DP, p->Index, 1, hr, 0, &p->Dev, 0, TRUE);
        }
    }
    for (i = 0; i < TBT_U4_MAX_KIDS; i++) {
        k = &u4->Kids[i];
        if (!k->Used) {
            continue;
        }
        if (e >= count) {
            return;
        }
        tbvBlank(&n, RDCU_TBT_VN_ROUTER);
        tbvEntry(&n, rec + CM_ST_HDR_BYTES + e * CM_ST_ENTRY_BYTES, TRUE);
        e++;
        if (k->Dev.Present) {
            n.Adapters = k->Dev.MaxAdp;
            n.Known |= RDCU_TBT_VK_ADAPTERS;
        }
        tbvGenFlags(&n);
        if ((n.Known & RDCU_TBT_VK_APPROVAL) != 0 &&
            n.Approval == RDCU_TBT_APPR_APPROVED) {
            n.Flags |= RDCU_TBT_VF_ACTIVE;
        }
        tbvPut(o, &n);
        if (!k->Dev.Present) {
            continue;
        }
        tbvAdapters(o, &k->Dev, 2, NULL);
        if (k->Pcie.Up && k->Port >= 1 && k->Port <= TBT_U4_MAX_PORTS) {
            tbvTunnel(o, RDCU_TBT_VT_PCIE, k->Port, 2,
                      &u4->Ports[k->Port - 1].Dev, k->ParentPcieDown,
                      &k->Dev, TBT_ADP_TYPE_PCIE_UP, k->Pcie.Preserved);
        }
    }
    for (i = 0; i < TBT_U4_MAX_LINKS; i++) {
        l = &u4->Links[i];
        if (!l->Used) {
            continue;
        }
        if (e >= count) {
            return;
        }
        tbvBlank(&n, RDCU_TBT_VN_ROUTER);
        /* The record gives a link only its host port: its depth is its
         * route's, its state not known. */
        tbvEntry(&n, rec + CM_ST_HDR_BYTES + e * CM_ST_ENTRY_BYTES, FALSE);
        e++;
        n.Depth = TbtRouteDepth(&l->Child);
        tbvGenFlags(&n);
        if ((n.Known & RDCU_TBT_VK_APPROVAL) != 0 &&
            n.Approval == RDCU_TBT_APPR_APPROVED) {
            n.Flags |= RDCU_TBT_VF_ACTIVE;
        }
        tbvPut(o, &n);
    }
}

/* Context: any; writes only the caller's buffer. The devices the
 * firmware's connection manager reports, one for each entry of the
 * record. */
static VOID tbvFirmware(TBV_OUT *o, const UCHAR *rec)
{
    RDCU_TBT_VIEW_NODE n;
    ULONG count;
    ULONG e;

    count = tbvGet(rec, CM_ST_O_ROUTER_COUNT);
    for (e = 0; e < count && e < CM_ST_MAX_ROUTERS; e++) {
        tbvBlank(&n, RDCU_TBT_VN_DEVICE);
        tbvEntry(&n, rec + CM_ST_HDR_BYTES + e * CM_ST_ENTRY_BYTES, FALSE);
        if ((n.Known & RDCU_TBT_VK_APPROVAL) != 0 &&
            (n.Approval == RDCU_TBT_APPR_APPROVED ||
             n.Approval == RDCU_TBT_APPR_BOOT)) {
            n.Flags |= RDCU_TBT_VF_APPROVED;
            if (n.Approval == RDCU_TBT_APPR_BOOT) {
                n.Flags |= RDCU_TBT_VF_FOUND;
            }
        }
        tbvPut(o, &n);
    }
}

/* Context: any; no lock; calls no service (rdcutbv.h). */
RDCU_STATUS TbtViewBuild(const TBT_VIEW_IN *in, void *buffer, RDCU_SIZE max,
                         RDCU_SIZE *bytes)
{
    TBV_OUT o;
    RDCU_TBT_VIEW_NODE n;
    RDCU_TBT_VIEW_HEAD h;
    CM_STATUS_IN st;
    UCHAR *b;
    ULONG i;
    ULONG v;

    o.Buf = (UCHAR *)buffer;
    o.Max = max;
    o.Nodes = 0;
    o.Needed = 0;
    b = (UCHAR *)&st;
    for (i = 0; i < sizeof(st); i++) {
        b[i] = 0;
    }
    st.NhiId = in->Ids;
    st.Stage = CM_ST_STAGE_ACTIVE;
    if (in->U4 != NULL) {
        st.Cm = CM_ST_CM_USB4;
    } else if (in->Icm != NULL) {
        st.Cm = CM_ST_CM_ICM;
    } else {
        st.Cm = CM_ST_CM_NONE;
    }
    /* The record's host side (its tunnel ports, their paths, the
     * handover's tier) is the host's: none is given. */
    (VOID)CmStatusBuild(in->Status, &st, in->Icm, in->U4, NULL);

    tbvBlank(&n, RDCU_TBT_VN_HOST);
    if (in->Kind != RDCU_TBT_VIEW_NONE) {
        n.Type = in->Kind;
        n.Known |= RDCU_TBT_VK_TYPE;
    }
    if (in->Ids != RDCU_TBT_VIEW_NONE) {
        n.Ids = in->Ids;
        n.Known |= RDCU_TBT_VK_IDS;
    }
    if (in->U4 != NULL) {
        n.Flags |= RDCU_TBT_VF_USB4;
    }
    if (in->Icm != NULL) {
        v = tbvGet(in->Status, CM_ST_O_SECURITY);
        if (v != CM_ST_UNKNOWN) {
            n.Security = v;
            n.Known |= RDCU_TBT_VK_SECURITY;
        }
        v = tbvGet(in->Status, CM_ST_O_FW_VERSION);
        if (v != CM_ST_UNKNOWN) {
            n.Firmware = v;
            n.Known |= RDCU_TBT_VK_FIRMWARE;
        }
    }
    tbvPut(&o, &n);
    if (in->U4 != NULL) {
        tbvSoftware(&o, in->U4, in->Status);
    } else if (in->Icm != NULL) {
        tbvFirmware(&o, in->Status);
    }

    h.Version = RDCU_TBT_VIEW_VERSION;
    h.HeadBytes = sizeof(RDCU_TBT_VIEW_HEAD);
    h.NodeBytes = sizeof(RDCU_TBT_VIEW_NODE);
    h.Nodes = o.Nodes;
    h.Needed = o.Needed;
    h.Kind = in->Kind;
    tbvCopy(o.Buf, (const UCHAR *)&h, sizeof(h));
    *bytes = sizeof(h) + (RDCU_SIZE)o.Nodes * sizeof(RDCU_TBT_VIEW_NODE);
    return RDCU_OK;
}
