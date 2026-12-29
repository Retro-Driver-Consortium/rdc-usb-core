/*
 * test_pcihp_ct.c - host tests for src\usb4\rdcupcihp.c, the hot plug's
 * part of the host contract (rdcutbt.h from minor 12; design record 0059,
 * section 6, step 2), over test_pcihp.c's modelled configuration space,
 * which it includes for the model alone.
 *
 * The services rdcupcihp.c asks for are written here: RdcuSvcPciReadAt and
 * RdcuSvcPciWriteAt over the model, by bus address, with the lengths and
 * alignments rdcuhost.h states; the clock the model's; the cancel word, the
 * wake, the log, the memory and the exchange the test's. Cases: the
 * creation's checks (the grant's version, size and settings, a port that
 * is not one and its index, a failed read, RdcuSvcPciWriteAt not supplied,
 * nothing left allocated on any failure), the setting off (nothing read),
 * a value outside its range taken as the default, an arrival placed and
 * told through the entries, a kick by location and one of a location not
 * granted, the button's stop answered by generation, the cancel word gone
 * (nothing more read or written), the log's lines, the destruction, and a
 * host that holds the handle to the ownership, refusing every read of a
 * function told but its identity and every write to it, under which a look
 * again still places what arrived beside it.
 *
 * C89.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdlib.h>
#include "rdcuhost.h"
#include "rdcutbt.h"

#define TEST_PCIHP_MODEL_ONLY
#include "test_pcihp.c"

struct RdcuHost {
    RDCU_U32    Cancel;
    RDCU_U32    Wakes;
    RDCU_BOOL   ReadAt;             /* RdcuSvcPciReadAt supplied        */
    RDCU_BOOL   WriteAt;            /* RdcuSvcPciWriteAt supplied       */
    RDCU_U32    AtCalls;            /* calls of either                  */
    RDCU_U32    BadCalls;           /* a length or offset not allowed   */
    RDCU_BOOL   ShortEmptyId;       /* a HAL that returns only FFFFh    */
    RDCU_U32    FailDwordId;       /* fail a present function's ID     */
    /* A host that holds the handle to the ownership (rdcutbt.h): once a
       function is told by a PLACED event read, until its GONE, a read of
       it other than its identity, and any write, refused and counted. */
    RDCU_BOOL   Strict;
    RDCU_U32    Owned[8];           /* the locations told, 0xFFFFFFFF none */
    RDCU_U32    OwnedRefused;       /* accesses refused by the rule     */
};

static RDCU_BOOL hostOwns(const struct RdcuHost *h, RDCU_U32 loc)
{
    RDCU_U32 k;

    for (k = 0; k < 8; k++) {
        if (h->Owned[k] == loc) {
            return RDCU_TRUE;
        }
    }
    return RDCU_FALSE;
}

static VOID hostTold(struct RdcuHost *h, RDCU_U32 loc, RDCU_BOOL told)
{
    RDCU_U32 k;

    for (k = 0; k < 8; k++) {
        if (told && h->Owned[k] == 0xFFFFFFFFUL) {
            h->Owned[k] = loc;
            return;
        }
        if (!told && h->Owned[k] == loc) {
            h->Owned[k] = 0xFFFFFFFFUL;
            return;
        }
    }
}

static struct RdcuHost host;
static RDCU_U32 allocs;
static RDCU_U32 frees;
static RDCU_U32 lines;
static RDCU_U32 badLines;

void *RdcuSvcMemAlloc(RDCU_SIZE size)
{
    allocs++;
    return malloc((size_t)size);
}

void RdcuSvcMemFree(void *p)
{
    frees++;
    free(p);
}

RDCU_U32 RdcuSvcClockMs(void)
{
    return (RDCU_U32)m.Now;
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    RDCU_U32 was = *p;

    *p = value;
    return was;
}

void RdcuSvcWakeWork(RDCU_HOST *h)
{
    h->Wakes++;
}

RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *h)
{
    return h->Cancel;
}

RDCU_BOOL RdcuSvcLogLine(const char *text)
{
    const char *p;

    lines++;
    if (text[0] != 'p' || text[1] != 'c' || text[2] != 'i' || text[3] != 'h' ||
        text[4] != 'p' || text[5] != ':') {
        badLines++;
    }
    for (p = text; *p != 0; p++) {
        if ((unsigned char)*p < 0x20 || (unsigned char)*p > 0x7E) {
            badLines++;
        }
    }
    return RDCU_TRUE;
}

RDCU_STATUS RdcuSvcPciReadAt(RDCU_HOST *h, RDCU_U32 bus, RDCU_U32 device,
                             RDCU_U32 function, RDCU_U32 offset,
                             void *buffer, RDCU_U32 length, RDCU_U32 *moved)
{
    RDCU_U8 *b = (RDCU_U8 *)buffer;
    ULONG v;
    RDCU_U32 k;

    h->AtCalls++;
    *moved = 0;
    if (!h->ReadAt) {
        return RDCU_E_NOT_SUPPLIED;
    }
    if ((length != 4 && (length != 2 || offset != XHCI_TBT_CFG_ID)) ||
        (offset & 3UL) != 0 || bus > 255 || device > 31 || function > 7) {
        h->BadCalls++;
        return RDCU_E_PARAM;
    }
    if (h->Strict && offset != 0 &&
        hostOwns(h, RDCU_PCIHP_LOC(bus, device, function))) {
        h->OwnedRefused++;
        for (k = 0; k < 4; k++) {
            b[k] = 0;
        }
        return RDCU_E_IO;
    }
    if (!mread(NULL, XHCI_TBT_BDF(bus, device, function), offset, &v) ||
        (offset == XHCI_TBT_CFG_ID && length == 4 &&
         ((h->ShortEmptyId && (v & 0xFFFFUL) == 0xFFFFUL) ||
          h->FailDwordId == XHCI_TBT_BDF(bus, device, function)))) {
        for (k = 0; k < length; k++) {
            b[k] = 0;
        }
        return RDCU_E_IO;
    }
    for (k = 0; k < length; k++) {
        b[k] = (RDCU_U8)((v >> (8 * k)) & 0xFFUL);
    }
    *moved = length;
    return RDCU_OK;
}

RDCU_STATUS RdcuSvcPciWriteAt(RDCU_HOST *h, RDCU_U32 bus, RDCU_U32 device,
                              RDCU_U32 function, RDCU_U32 offset,
                              const void *buffer, RDCU_U32 length,
                              RDCU_U32 *moved)
{
    const RDCU_U8 *b = (const RDCU_U8 *)buffer;
    ULONG v;
    RDCU_U32 k;

    *moved = 0;
    if (!h->WriteAt) {
        return RDCU_E_NOT_SUPPLIED;
    }
    if (length == 0) {
        return RDCU_OK;
    }
    h->AtCalls++;
    if ((length != 1 && length != 2 && length != 4) ||
        (offset & (length - 1UL)) != 0) {
        h->BadCalls++;
        return RDCU_E_PARAM;
    }
    if (h->Strict && hostOwns(h, RDCU_PCIHP_LOC(bus, device, function))) {
        h->OwnedRefused++;
        return RDCU_E_IO;
    }
    v = 0;
    for (k = 0; k < length; k++) {
        v |= (ULONG)b[k] << (8 * k);
    }
    if (!mwrite(NULL, XHCI_TBT_BDF(bus, device, function), offset, length,
                v)) {
        return RDCU_E_IO;
    }
    *moved = length;
    return RDCU_OK;
}

/* ---- driving ---------------------------------------------------------- */

static RDCU_SETTING set[RDCU_PCIHP_SET_COUNT];
static RDCU_PCIHP_GRANT grant;
static RDCU_U32 ports[2];

static VOID hreset(VOID)
{
    RDCU_U32 k;

    mreset();
    host.ShortEmptyId = RDCU_FALSE;
    host.FailDwordId = XHCI_TBT_NO_BDF;
    host.Strict = RDCU_FALSE;
    host.OwnedRefused = 0;
    for (k = 0; k < 8; k++) {
        host.Owned[k] = 0xFFFFFFFFUL;
    }
    host.Cancel = RDCU_CANCEL_NONE;
    host.Wakes = 0;
    host.ReadAt = RDCU_TRUE;
    host.WriteAt = RDCU_TRUE;
    host.AtCalls = 0;
    host.BadCalls = 0;
    set[0].Id = RDCU_PCIHP_SET_ENABLE;
    set[0].Value = 1;
    set[0].State = RDCU_SET_FOUND;
    ports[0] = RDCU_PCIHP_LOC(0, 1, 0);
    ports[1] = RDCU_PCIHP_LOC(0, 2, 0);
    grant.Version = RDCU_CONTRACT_VERSION;
    grant.Size = sizeof(grant);
    grant.Ports = ports;
    grant.Count = 1;
    grant.Settings = set;
    grant.SettingCount = RDCU_PCIHP_SET_COUNT;
    grant.SettingsVersion = RDCU_PCIHP_SET_TABLE_VERSION;
}

/* The events read after each work call, as test_pcihp.c's cases read them. */
static VOID hdrain(RDCU_PCIHP *h)
{
    RDCU_PCIHP_EVENT e;

    while (RdcuPciHpEvent(h, &e)) {
        if (e.Kind == RDCU_PCIHP_EV_PLACED || e.Kind == RDCU_PCIHP_EV_GONE) {
            hostTold(&host, e.Location,
                     e.Kind == RDCU_PCIHP_EV_PLACED ? RDCU_TRUE : RDCU_FALSE);
        }
        if (nev < 64) {
            evs[nev].Kind = e.Kind;
            evs[nev].Port = e.Port;
            evs[nev].Bdf = e.Location;
            evs[nev].Id = e.Id;
            evs[nev].Class = e.Class;
            evs[nev].Generation = e.Generation;
            evs[nev].Start = e.Start ? 1UL : 0UL;
            evs[nev].Why = e.Why;
            evs[nev].Outcome = e.Outcome;
            evs[nev].WinOutcome = e.WinOutcome;
            nev++;
        }
    }
}

/* The work entry called at each deadline it gives, up to `until`. */
static VOID hrun(RDCU_PCIHP *h, ULONG until)
{
    RDCU_U32 nb;
    ULONG same;

    same = 0;
    for (;;) {
        CHECK_EQ(RdcuPciHpWork(h, &nb), RDCU_WORK_IDLE, "ct: the work idle");
        hdrain(h);
        if ((LONG)(nb - m.Now) <= 0) {
            if (++same > 4) {
                nb = m.Now + 1;
            } else {
                continue;
            }
        }
        same = 0;
        if ((LONG)(nb - until) > 0) {
            m.Now = until;
            return;
        }
        m.Now = nb;
    }
}

/* ---- the cases -------------------------------------------------------- */

static VOID testCreate(VOID)
{
    RDCU_PCIHP *h;
    RDCU_PCIHP_NEEDS needs;
    RDCU_U32 refused;
    RDCU_U32 a;

    hreset();
    mport(0, 1);
    a = allocs - frees;
    CHECK_EQ(RdcuPciHpCreate(&host, RDCU_NULL, &h, &needs, &refused),
             RDCU_E_PARAM, "create: no grant");
    CHECK(h == RDCU_NULL, "create: no handle");
    grant.Size = sizeof(grant) - 4;
    needs.WorkStackBytes = 0x5A5AUL;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused),
             RDCU_E_PARAM, "create: a grant too small");
    CHECK_EQ(needs.WorkStackBytes, RDCU_PCIHP_WORK_STACK_BYTES,
             "create: the stack stated on a grant refused");
    grant.Size = sizeof(grant);
    grant.Version = (RDCU_CONTRACT_MAJOR << 16) | 11UL;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused),
             RDCU_E_PARAM, "create: a host of minor 11");
    grant.Version = RDCU_CONTRACT_VERSION;
    set[0].Id = 5;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused),
             RDCU_E_PARAM, "create: a setting out of its place");
    set[0].Id = RDCU_PCIHP_SET_ENABLE;
    grant.SettingCount = 0;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused),
             RDCU_E_PARAM, "create: a setting short");
    grant.SettingCount = RDCU_PCIHP_SET_COUNT;
    host.WriteAt = RDCU_FALSE;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused),
             RDCU_E_NOT_SUPPLIED, "create: no write supplied");
    host.WriteAt = RDCU_TRUE;
    host.ReadAt = RDCU_FALSE;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused),
             RDCU_E_NOT_SUPPLIED, "create: no read supplied");
    host.ReadAt = RDCU_TRUE;
    grant.Count = 2;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused),
             RDCU_E_PARAM, "create: the second port not one");
    CHECK_EQ(refused, 1, "create: its index");
    grant.Count = 1;
    m.FailReadBdf = PORT_BDF;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused),
             RDCU_E_IO, "create: a read failed");
    CHECK_EQ(refused, 0, "create: the port's index");
    m.FailReadBdf = XHCI_TBT_NO_BDF;
    CHECK_EQ(allocs - frees, a, "create: nothing left allocated");
    CHECK_EQ(m.Writes, 0, "create: nothing written");
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "create: a hot plug Root Port");
    CHECK_EQ(needs.WorkStackBytes, RDCU_PCIHP_WORK_STACK_BYTES,
             "create: the work stack stated");
    CHECK_EQ(m.Writes, 0, "create: nothing written, still");
    CHECK_EQ(host.BadCalls, 0, "create: every access as stated");
    CHECK_EQ(RdcuPciHpDestroy(h), RDCU_OK, "create: destroyed");
    CHECK_EQ(allocs - frees, a, "create: freed");
}

/* The setting off: nothing read, nothing watched; out of range: on. */
static VOID testSetting(VOID)
{
    RDCU_PCIHP *h;
    RDCU_PCIHP_NEEDS needs;
    RDCU_U32 refused;
    ULONG x;

    hreset();
    x = mport(0, 1);
    madd(x, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(m.Count - 1, 0, 0x10000UL, 0);
    m.N[x].CardIn = 1;
    set[0].Value = 0;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "setting: off, created");
    hrun(h, 5000);
    CHECK_EQ(m.Reads, 0, "setting: off, nothing read");
    CHECK_EQ(nev, 0, "setting: off, nothing told");
    CHECK_EQ(RdcuPciHpKick(h, ports[0]), RDCU_E_PARAM,
             "setting: off, no port to kick");
    (VOID)RdcuPciHpDestroy(h);

    hreset();
    x = mport(0, 1);
    madd(x, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(m.Count - 1, 0, 0x10000UL, 0);
    m.N[x].CardIn = 1;
    set[0].Value = 7;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "setting: out of range, created");
    hrun(h, 5000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1,
             "setting: out of range, the default: watched");
    (VOID)RdcuPciHpDestroy(h);
}

/* An arrival through the entries, a kick, the button's stop, the cancel
   word, the log. */
static VOID testFlow(VOID)
{
    RDCU_PCIHP *h;
    RDCU_PCIHP_NEEDS needs;
    RDCU_U32 refused;
    ULONG port;
    ULONG x;
    ULONG u;
    ULONG w;
    ULONG r;
    const TBT_PCIHP_EVENT *e;

    hreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    m.N[x].Header |= 0x800000UL;
    mbar(x, 0, 0x10000UL, 0x4UL);
    u = madd(port, 0, 1, 0x24C28086UL, CLS_UHCI, 0);
    mbar(u, 4, 0x20UL, 1UL);
    m.N[port].CardIn = 1;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "flow: created");
    hrun(h, 5000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "flow: placed");
    e = find(TBT_PCIHP_EV_PLACED, bdfOf(u));
    CHECK(e != NULL && e->Start == 0, "flow: the UHCI told, not started");
    CHECK(apart(x, x), "flow: the xHCI's BARs apart");
    e = find(TBT_PCIHP_EV_PLACED, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Bdf == RDCU_PCIHP_LOC(1, 0, 0),
          "flow: its location");
    CHECK(e != NULL && e->Port == ports[0], "flow: its port");
    CHECK(e != NULL && e->Start == 1, "flow: the host's to start");
    CHECK(e != NULL && e->Class == CLS_XHCI, "flow: its class");
    CHECK(placedIn(x, WIN_LO, WIN_HI), "flow: its BARs in the window");
    CHECK_EQ(m.N[x].Bar[1], 0, "flow: the upper half by a dword write");
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0,
             "flow: powered by a two-byte write");
    CHECK_EQ(host.BadCalls, 0, "flow: every access as stated");

    w = host.Wakes;
    CHECK_EQ(RdcuPciHpKick(h, RDCU_PCIHP_LOC(0, 9, 0)), RDCU_E_PARAM,
             "flow: a kick of a port not granted");
    CHECK_EQ(RdcuPciHpKick(h, ports[0]), RDCU_OK, "flow: a kick");
    CHECK_EQ(host.Wakes, w + 1, "flow: the work woken");
    hrun(h, m.Now + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 2, "flow: not told again");

    m.N[port].SlotSta |= 0x1UL;
    hrun(h, m.Now + TBT_PCIHP_WINDOW_MS + 2000);
    e = find(TBT_PCIHP_EV_STOP, XHCI_TBT_NO_BDF);
    CHECK(e != NULL, "flow: the stop asked");
    if (e != NULL) {
        CHECK_EQ(RdcuPciHpStopped(h, e->Bdf, e->Generation + 1),
                 RDCU_E_PARAM, "flow: an answer of another generation");
        w = host.Wakes;
        CHECK_EQ(RdcuPciHpStopped(h, e->Bdf, e->Generation), RDCU_OK,
                 "flow: the answer");
        CHECK_EQ(host.Wakes, w + 1, "flow: the work woken by it");
    }
    hrun(h, m.Now + 3000);
    CHECK_EQ(count(TBT_PCIHP_EV_GONE), 2, "flow: gone at the power off");
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL, "flow: powered off");

    host.Cancel = RDCU_CANCEL_GONE;
    r = m.Reads + m.Writes;
    m.N[port].SlotSta |= 0x1UL;
    hrun(h, m.Now + 5000);
    CHECK_EQ(m.Reads + m.Writes, r, "flow: gone, nothing read or written");
    CHECK(lines != 0, "flow: logged");
    CHECK_EQ(badLines, 0, "flow: every line pcihp: and printable");
    CHECK_EQ(RdcuPciHpDestroy(h), RDCU_OK, "flow: destroyed");
}

/* A host that refuses every read of a function told other than its
   identity: a look again still finds what arrived beside it, on the
   port's bus and behind a dock, and places it; nothing refused. */
/* The stop refused through the entries (record 0124): the kept event with
   its reason, the work woken, the slot's power left. */
static VOID testRefused(VOID)
{
    RDCU_PCIHP *h;
    RDCU_PCIHP_NEEDS needs;
    RDCU_U32 refused;
    ULONG port;
    ULONG x;
    ULONG w;
    RDCU_U32 bdf;
    RDCU_U32 gen;
    const TBT_PCIHP_EVENT *e;

    hreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "refused: created");
    hrun(h, 5000);
    m.N[port].SlotSta |= 0x1UL;
    hrun(h, m.Now + TBT_PCIHP_WINDOW_MS + 2000);
    e = find(TBT_PCIHP_EV_STOP, XHCI_TBT_NO_BDF);
    CHECK(e != NULL, "refused: the stop asked");
    bdf = e != NULL ? e->Bdf : 0;
    gen = e != NULL ? e->Generation : 0;
    w = host.Wakes;
    CHECK_EQ(RdcuPciHpStopRefused(h, bdf, gen, 0), RDCU_E_PARAM,
             "refused: no reason");
    CHECK_EQ(RdcuPciHpStopRefused(h, bdf, gen + 1,
                                  RDCU_PCIHP_STOP_UNWRITTEN),
             RDCU_E_PARAM, "refused: another generation");
    CHECK_EQ(host.Wakes, w, "refused: nothing woken");
    CHECK_EQ(RdcuPciHpStopRefused(h, bdf, gen, RDCU_PCIHP_STOP_UNWRITTEN),
             RDCU_OK, "refused: taken");
    CHECK_EQ(host.Wakes, w + 1, "refused: the work woken");
    hrun(h, m.Now + 3000);
    e = find(RDCU_PCIHP_EV_KEPT, XHCI_TBT_NO_BDF);
    CHECK(e != NULL && e->Why == RDCU_PCIHP_STOP_UNWRITTEN &&
          e->Generation != gen && e->Generation != 0 && e->Bdf == bdf,
          "refused: kept told with a new generation");
    CHECK_EQ(m.N[port].SlotCtl & 0x0700UL, 0x0100UL,
             "refused: powered, the indicator on");
    CHECK_EQ(badLines, 0, "refused: every line pcihp: and printable");
    CHECK_EQ(RdcuPciHpDestroy(h), RDCU_OK, "refused: destroyed");
}

/* A grant of an earlier minor: the stop answered as ever. */
static VOID testEarlierGrant(VOID)
{
    RDCU_PCIHP *h;
    RDCU_PCIHP_NEEDS needs;
    RDCU_U32 refused;
    ULONG port;
    ULONG x;
    const TBT_PCIHP_EVENT *e;

    hreset();
    port = mport(1, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);
    m.N[port].CardIn = 1;
    grant.Version = (RDCU_CONTRACT_MAJOR << 16) | 49UL;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "earlier: served");
    hrun(h, 5000);
    m.N[port].SlotSta |= 0x1UL;
    hrun(h, m.Now + TBT_PCIHP_WINDOW_MS + 2000);
    e = find(TBT_PCIHP_EV_STOP, XHCI_TBT_NO_BDF);
    CHECK(e != NULL, "earlier: the stop asked");
    if (e != NULL) {
        CHECK_EQ(RdcuPciHpStopRefused(h, e->Bdf, e->Generation,
                                      RDCU_PCIHP_STOP_OTHER), RDCU_E_PARAM,
                 "earlier: no refusal");
        CHECK_EQ(RdcuPciHpStopped(h, e->Bdf, e->Generation), RDCU_OK,
                 "earlier: the answer");
    }
    hrun(h, m.Now + 3000);
    CHECK_EQ(m.N[port].SlotCtl & 0x0400UL, 0x0400UL, "earlier: powered off");
    CHECK_EQ(count(RDCU_PCIHP_EV_KEPT), 0, "earlier: no kept");
    CHECK_EQ(RdcuPciHpDestroy(h), RDCU_OK, "earlier: destroyed");
}

static VOID testOwned(VOID)
{
    RDCU_PCIHP *h;
    RDCU_PCIHP_NEEDS needs;
    RDCU_U32 refused;
    ULONG port;
    ULONG x;
    ULONG y;
    ULONG z;
    ULONG up;
    ULONG d1;
    ULONG w;

    hreset();
    port = mport(0, 1);
    x = madd(port, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    m.N[x].Header |= 0x800000UL;
    mbar(x, 0, 0x10000UL, 0);
    y = madd(port, 0, 1, 0x24CD8086UL, CLS_EHCI, 0);
    mbar(y, 0, 0x400UL, 0);
    m.N[y].AppearAt = NEVER;
    z = madd(port, 1, 0, 0xA8041234UL, CLS_NVME, 0);
    mbar(z, 0, 0x4000UL, 0);
    m.N[z].AppearAt = NEVER;
    m.N[port].CardIn = 1;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "owned: created");
    hrun(h, 5000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "owned: the xHCI told");
    host.Strict = RDCU_TRUE;
    w = m.N[x].Writes;
    m.N[y].AppearAt = m.Now;
    m.N[z].AppearAt = m.Now;
    CHECK_EQ(RdcuPciHpKick(h, ports[0]), RDCU_OK, "owned: a kick");
    hrun(h, m.Now + 6000);
    CHECK_EQ(host.OwnedRefused, 0, "owned: no access of the told refused");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(y)) != NULL,
          "owned: its second function placed");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(z)) != NULL,
          "owned: a device beside it placed");
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 3, "owned: the xHCI not told again");
    CHECK_EQ(count(TBT_PCIHP_EV_REFUSED), 0, "owned: nothing refused");
    CHECK_EQ(m.N[x].Writes, w, "owned: the xHCI not written");
    CHECK(apart(x, y) && apart(x, z) && apart(y, z), "owned: apart");
    (VOID)RdcuPciHpDestroy(h);

    hreset();
    port = mport(0, 1);
    up = mswport(port, 0, 5, 0, 0);
    d1 = mswport(up, 1, 6, 1, 0);
    x = madd(d1, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    m.N[x].Header |= 0x800000UL;
    mbar(x, 0, 0x10000UL, 0);
    y = madd(d1, 0, 1, 0x24CD8086UL, CLS_EHCI, 0);
    mbar(y, 0, 0x400UL, 0);
    m.N[y].AppearAt = NEVER;
    m.N[port].CardIn = 1;
    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "owned: the dock created");
    hrun(h, 10000);
    CHECK_EQ(count(TBT_PCIHP_EV_PLACED), 1, "owned: the dock's xHCI told");
    host.Strict = RDCU_TRUE;
    m.N[y].AppearAt = m.Now;
    CHECK_EQ(RdcuPciHpKick(h, ports[0]), RDCU_OK, "owned: the dock kicked");
    hrun(h, m.Now + 6000);
    CHECK_EQ(host.OwnedRefused, 0, "owned: the dock, nothing refused");
    CHECK(find(TBT_PCIHP_EV_PLACED, bdfOf(y)) != NULL,
          "owned: the dock's second function placed");
    CHECK_EQ(count(TBT_PCIHP_EV_REFUSED), 0, "owned: the dock, none refused");
    (VOID)RdcuPciHpDestroy(h);
}

/* The 4.7-R port at 2:1.0 has buses 4 through 40 reserved. Model the
   dock behind it and the HAL's empty-slot reply on the sparse buses. */
static VOID testTunnelHal(ULONG failPresent)
{
    RDCU_PCIHP *h;
    RDCU_PCIHP_NEEDS needs;
    RDCU_U32 refused;
    ULONG port;
    ULONG up;
    ULONG down;
    ULONG x;
    const TBT_PCIHP_EVENT *e;

    hreset();
    host.ShortEmptyId = RDCU_TRUE;
    if (failPresent) {
        host.FailDwordId = XHCI_TBT_BDF(4, 0, 0);
    }
    port = mport(0, 1);
    m.N[port].FixedBus = 2;
    m.N[port].PType = 6;
    m.N[port].Buses = 0x00280402UL;
    m.N[port].CardIn = 1;
    ports[0] = RDCU_PCIHP_LOC(2, 1, 0);
    up = mswport(port, 0, 5, 0, 0);
    down = mswport(up, 1, 6, 1, 0);
    x = madd(down, 0, 0, 0x15B51022UL, CLS_XHCI, 0);
    mbar(x, 0, 0x10000UL, 0);

    CHECK_EQ(RdcuPciHpCreate(&host, &grant, &h, &needs, &refused), RDCU_OK,
             "tunnel HAL: created");
    if (h == NULL) {
        return;
    }
    hrun(h, 10000);
    e = find(TBT_PCIHP_EV_REFUSED, XHCI_TBT_NO_BDF);
    if (failPresent) {
        CHECK(e != NULL && e->Why == TBT_PCIHP_WHY_BRNUM &&
              e->Outcome == XHCI_TBT_BRNUM_ACCESS && e->WinOutcome == 0,
              "tunnel HAL: true access error still refused in numbering");
        CHECK_EQ(m.N[up].Buses, 0, "tunnel HAL: failed ID left buses alone");
    } else {
        CHECK(e == NULL, "tunnel HAL: absent slots did not refuse numbering");
        e = find(TBT_PCIHP_EV_PLACED, RDCU_PCIHP_LOC(6, 0, 0));
        CHECK(e != NULL && e->Start == 1 && e->Class == CLS_XHCI,
              "tunnel HAL: xHCI placed on the newly numbered bus");
    }
    CHECK_EQ(host.BadCalls, 0, "tunnel HAL: valid access sizes");
    CHECK_EQ(RdcuPciHpDestroy(h), RDCU_OK, "tunnel HAL: destroyed");
}

int main(void)
{
    testCreate();
    testSetting();
    testFlow();
    testRefused();
    testEarlierGrant();
    testOwned();
    testTunnelHal(0);
    testTunnelHal(1);
    printf("test_pcihp_ct: %d checks, %d failures\n", checks, failures);
    return failures != 0 ? 1 : 0;
}

/* Synthetic retry clock; context: any, no lock acquired. */
RDCU_U32 RdcuSvcClockUnits(void) { return 0; }
/* Retry disabled model; context: work/deferred, controller lock held. */
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out)
{
    (void)host;
    out->MessageLost = 0;
    out->MessageBarred = 0;
    out->MessageQueryReleased = 0;
    out->MessageRemoval = 0;
    out->Powered = 0;
    out->SuspendedWhilePowered = 0;
    out->Started = 0;
    out->WindowLive = 0;
    out->LifetimeAdmitted = 0;
}
