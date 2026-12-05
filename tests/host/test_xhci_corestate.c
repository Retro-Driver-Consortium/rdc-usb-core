/*
 * test_xhci_corestate.c - host test of the state that record 0050's pair 1
 * moves into the xHCI core's own state (src/xhci/xhci_core.h): the hubs'
 * records, the enumeration's scratch and the two deadlines that replace
 * the bus driver's relative kernel timers, on a modelled millisecond clock
 * (RdcuSvcClockMs) and the core's own src/xhci/xhci_core.c, which it
 * includes (record 0050, sections 5 and 7):
 *
 * - a deadline never armed: not due, at any value of the clock;
 * - armed, not yet due, due: at the clock's value it comes at and not one
 *   millisecond before; an interval of 0 due at once;
 * - read again and again once due: due at every read, past half the
 *   clock's range too, until it is armed again, as a fired kernel timer
 *   stays signalled; armed again, not due until its new time;
 * - disarmed: stopped before its time, never due until armed again;
 *   stopped after its time but before a read, due, as a kernel timer
 *   cancelled after its expiry stays signalled; initialised again, not
 *   due, its count of refusals kept;
 * - the root links' one deadline (LinkRecoverTimer) re-armed by a later
 *   warm reset: the earlier bound extended, and armed again after it was
 *   due, not due until the new bound;
 * - a hub's re-arm tick (RearmTimer with RearmArmed) as rdc-usb-windows's
 *   rdcu_hcd_hub.c uses it: one tick armed while none is, taken once due,
 *   none taken after the hub stops being served;
 * - a clock that moves in coarse steps (10 and 16 ms), armed at each
 *   millisecond of real time within a tick: due at the first clock value
 *   at or past the deadline, never at an earlier one, and so within one
 *   step of the interval in real time, on either side of the clock's wrap;
 * - the wrap: a deadline past the count's wrap due only once the clock has
 *   wrapped and reached it;
 * - the half-range bound (record 0034, section 4.3): the longest interval
 *   armed, one past it refused and counted with the deadline as it was;
 *   and the stated limit (question 913): a deadline's coming is
 *   recognised only when first read less than half the clock's range
 *   after its time; first read or stopped at half the range past it, not
 *   due; a whole wrap past it, due again;
 * - the state as XhciCoreCreate gives it: the scratch's words empty until
 *   the host gives them and then as it gave them, the device address 32
 *   bits, every hub record and both deadlines not armed and not due.
 *
 * The file under test is included by XHCI_CORESTATE_SRC when it is
 * defined, so that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202)
#endif
#ifdef XHCI_CORESTATE_SRC
#include XHCI_CORESTATE_SRC
#else
#include "../../src/xhci/xhci_core.c"
#endif

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The modelled host ---------------------------------------------- */

static ULONG Now;               /* RdcuSvcClockMs */
static ULONG ClockReads;
static ULONG PoolLive;

RDCU_U32 RdcuSvcClockMs(void)
{
    ClockReads++;
    return Now;
}

void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    PVOID p = malloc(bytes);
    if (p != NULL) {
        memset(p, 0xA5, bytes);     /* XhciCoreCreate must zero it */
        PoolLive++;
    }
    return p;
}

/* The contract does not say that it takes RDCU_NULL: a NULL given is
 * counted, and the core's XhciMemFree must never give one (record 0050's
 * pair 6, as record 0061, section 12 amends it). */
static ULONG NullFrees;

void RdcuSvcMemFree(void *p)
{
    if (p != NULL) {
        PoolLive--;
    } else {
        NullFrees++;
    }
    free(p);
}

/* ---- The hub's use, as rdcu_hcd_hub.c's three functions make it ----- */

#define TICK_MS 1000UL          /* HCD_SSHUB_REARM_TICK_MS */

static void hubStop(PHCD_HUB hub)       /* hcdHubRearmStop */
{
    if (hub->RearmArmed) {
        XhciDeadlineStop(&hub->RearmTimer);
        hub->RearmArmed = 0;
    }
}

static void hubTick(PHCD_HUB hub)       /* hcdHubRearmTick */
{
    if (hub->RearmArmed) {
        return;
    }
    (VOID)XhciDeadlineArm(&hub->RearmTimer, TICK_MS);
    hub->RearmArmed = 1;
}

static int hubTaken(PHCD_HUB hub)       /* hcdHubRearmPorts's test */
{
    if (!hub->RearmArmed) {
        return 0;
    }
    if (!XhciDeadlineDue(&hub->RearmTimer)) {
        return 0;
    }
    hub->RearmArmed = 0;
    return 1;
}

/* ---- The cases ------------------------------------------------------ */

static void testNeverArmed(void)
{
    XHCI_DEADLINE d;
    static const ULONG at[] = { 0UL, 1UL, 0x7FFFFFFFUL, 0x80000000UL, 0xFFFFFFFFUL };
    ULONG i;

    Case = "never armed";
    memset(&d, 0x5A, sizeof(d));
    XhciDeadlineInit(&d);
    for (i = 0; i < sizeof(at) / sizeof(at[0]); i++) {
        Now = at[i];
        CHECK(!XhciDeadlineDue(&d), "not due at any value of the clock");
    }
    XhciDeadlineStop(&d);
    Now = 12345UL;
    CHECK(!XhciDeadlineDue(&d), "stopped never armed: still not due");
}

static void testArmedDue(void)
{
    XHCI_DEADLINE d;

    Case = "armed, not yet due, due";
    XhciDeadlineInit(&d);
    Now = 1000UL;
    CHECK(XhciDeadlineArm(&d, 500UL) == 1, "armed");
    CHECK(d.Due == 1500UL, "its value the clock's now and the interval");
    CHECK(!XhciDeadlineDue(&d), "not due at once");
    Now = 1499UL;
    CHECK(!XhciDeadlineDue(&d), "not due 1 ms before its time");
    Now = 1500UL;
    CHECK(XhciDeadlineDue(&d), "due at its time");

    Case = "an interval of 0";
    XhciDeadlineInit(&d);
    Now = 77UL;
    CHECK(XhciDeadlineArm(&d, 0UL) == 1, "armed");
    CHECK(XhciDeadlineDue(&d), "due at once");
}

static void testReadAgain(void)
{
    XHCI_DEADLINE d;
    ULONG i;

    Case = "read again and again once due";
    XhciDeadlineInit(&d);
    Now = 0UL;
    (VOID)XhciDeadlineArm(&d, 2000UL);
    Now = 2000UL;
    CHECK(XhciDeadlineDue(&d), "due at its time");
    for (i = 0; i < 5; i++) {
        CHECK(XhciDeadlineDue(&d), "due at each read again at that time");
    }
    Now = 2001UL;
    CHECK(XhciDeadlineDue(&d), "due a millisecond later");
    Now = 2000UL + 0x80000000UL + 5UL;
    CHECK(XhciDeadlineDue(&d), "due past half the clock's range: it stays fired");
    Now = 1999UL;
    CHECK(XhciDeadlineDue(&d), "due when the clock reads before it again");

    Case = "armed again after it was due";
    Now = 5000UL;
    (VOID)XhciDeadlineArm(&d, 300UL);
    CHECK(!XhciDeadlineDue(&d), "the fired state gone with the new arm");
    Now = 5299UL;
    CHECK(!XhciDeadlineDue(&d), "not due before its new time");
    Now = 5300UL;
    CHECK(XhciDeadlineDue(&d), "due at its new time");
}

static void testStop(void)
{
    XHCI_DEADLINE d;

    Case = "stopped before its time";
    XhciDeadlineInit(&d);
    Now = 0UL;
    (VOID)XhciDeadlineArm(&d, 1000UL);
    Now = 999UL;
    XhciDeadlineStop(&d);
    CHECK(!XhciDeadlineDue(&d), "not due when stopped");
    Now = 1000UL;
    CHECK(!XhciDeadlineDue(&d), "not due at what was its time");
    Now = 50000UL;
    CHECK(!XhciDeadlineDue(&d), "not due long after");
    (VOID)XhciDeadlineArm(&d, 10UL);
    Now = 50009UL;
    CHECK(!XhciDeadlineDue(&d), "armed again: not before its time");
    Now = 50010UL;
    CHECK(XhciDeadlineDue(&d), "armed again: due at its time");

    Case = "stopped after its time, unread";
    XhciDeadlineInit(&d);
    Now = 100UL;
    (VOID)XhciDeadlineArm(&d, 1000UL);
    Now = 1100UL;
    XhciDeadlineStop(&d);
    CHECK(XhciDeadlineDue(&d), "due: its time had come when it was stopped");
    Now = 900000UL;
    CHECK(XhciDeadlineDue(&d), "and stays due");

    Case = "initialised again";
    d.Refused = 3UL;
    XhciDeadlineInit(&d);
    CHECK(!XhciDeadlineDue(&d), "not due after an initialisation");
    CHECK(d.Refused == 3UL, "the count of refusals kept");
}

static void testLinkShared(void)
{
    PXHCI_CORE core;
    PXHCI_DEADLINE d;

    Case = "the root links' deadline re-armed by a later warm reset";
    core = XhciCoreCreate((PVOID)&Now);
    CHECK(core != NULL, "state created");
    if (core == NULL) {
        return;
    }
    d = &core->LinkRecoverTimer;
    XhciDeadlineInit(d);                 /* rdcu_hcd_ctl.c, the AddDevice */
    Now = 10000UL;
    (VOID)XhciDeadlineArm(d, 2000UL);     /* port A's warm reset */
    Now = 11500UL;
    CHECK(!XhciDeadlineDue(d), "port A in recovery, its bound not reached");
    (VOID)XhciDeadlineArm(d, 2000UL);     /* port B's, later */
    Now = 12000UL;
    CHECK(!XhciDeadlineDue(d), "port A's bound extended by port B's reset");
    Now = 13499UL;
    CHECK(!XhciDeadlineDue(d), "not due before the later reset's bound");
    Now = 13500UL;
    CHECK(XhciDeadlineDue(d), "due at the later reset's bound");
    CHECK(XhciDeadlineDue(d), "and for the other link read after it");
    Now = 14000UL;
    (VOID)XhciDeadlineArm(d, 2000UL);     /* a third warm reset */
    CHECK(!XhciDeadlineDue(d), "armed again after it was due: not due");
    Now = 15999UL;
    CHECK(!XhciDeadlineDue(d), "not due before the new bound");
    Now = 16000UL;
    CHECK(XhciDeadlineDue(d), "due at the new bound");
    Now = 16500UL;
    (VOID)XhciDeadlineArm(d, 2000UL);
    XhciDeadlineStop(d);                  /* the thread leaves */
    Now = 30000UL;
    CHECK(!XhciDeadlineDue(d), "stopped as the thread leaves: never due");
    XhciCoreFree(core);
}

static void testHubTick(void)
{
    PXHCI_CORE core;
    PHCD_HUB hub;
    ULONG first;

    Case = "a hub's re-arm tick";
    core = XhciCoreCreate((PVOID)&Now);
    CHECK(core != NULL, "state created");
    if (core == NULL) {
        return;
    }
    hub = &core->Hubs[3];
    CHECK(!hubTaken(hub), "no tick taken with none armed");
    first = 0xFFFFFE00UL;
    Now = first;
    hubTick(hub);
    CHECK(hub->RearmArmed == 1, "armed");
    Now = 0xFFFFFF00UL;
    hubTick(hub);                         /* armed already: not re-armed */
    Now = first + TICK_MS - 1UL;
    CHECK(!hubTaken(hub), "not taken before its tick");
    CHECK(hub->RearmArmed == 1, "still armed");
    Now = first + TICK_MS;
    CHECK(hubTaken(hub), "taken at its tick, across the wrap, from the first arm");
    CHECK(hub->RearmArmed == 0, "disarmed once taken");
    CHECK(!hubTaken(hub), "taken once");
    hubTick(hub);
    Now += 400UL;
    hubStop(hub);                         /* HcdHubForget, HcdHubFree */
    Now += TICK_MS;
    CHECK(!hubTaken(hub), "none taken after the hub stops being served");
    hubTick(hub);
    CHECK(hub->RearmArmed == 1, "a later tick armed afresh");
    Now += TICK_MS;
    CHECK(hubTaken(hub), "and taken at its time");
    CHECK((ULONG)(hub - core->Hubs) == 3UL, "the record's index in the state's array");
    XhciCoreFree(core);
}

/* The clock a coarse host gives at real time `real` ms: the value of its
 * last tick, the ticks `step` apart from `base`. */
static ULONG coarse(ULONG base, ULONG step, ULONG real)
{
    return base + (real / step) * step;
}

static void testCoarse(void)
{
    static const ULONG steps[] = { 10UL, 16UL };
    static const ULONG bases[] = { 0x00001000UL, 0xFFFFFC00UL };
    XHCI_DEADLINE d;
    ULONG s;
    ULONG b;
    ULONG at;
    ULONG real;
    ULONG armed;
    ULONG due;
    ULONG elapsed;
    int seen;

    for (b = 0; b < sizeof(bases) / sizeof(bases[0]); b++) {
        for (s = 0; s < sizeof(steps) / sizeof(steps[0]); s++) {
            /* Armed at each millisecond of real time within a tick: the
             * clock reads the tick's value whatever the phase. */
            for (at = 2UL * steps[s]; at < 3UL * steps[s]; at++) {
                Case = b == 0 ? "a coarse clock" : "a coarse clock across the wrap";
                XhciDeadlineInit(&d);
                Now = coarse(bases[b], steps[s], at);
                armed = Now;
                (VOID)XhciDeadlineArm(&d, 1000UL);
                due = armed + 1000UL;
                seen = 0;
                elapsed = 0;
                for (real = at + 1UL; real <= at + 1000UL + 2UL * steps[s]; real++) {
                    Now = coarse(bases[b], steps[s], real);
                    if (XhciDeadlineDue(&d)) {
                        if (!seen) {
                            elapsed = real - at;
                        }
                        seen = 1;
                    } else {
                        CHECK(!seen, "due once seen due");
                    }
                    CHECK(seen == ((LONG)(Now - due) >= 0),
                          "due exactly from the first clock value at or past its time");
                }
                CHECK(seen, "seen due");
                CHECK(elapsed > 1000UL - steps[s] && elapsed < 1000UL + steps[s],
                      "seen due within one step of the interval in real time");
            }
        }
    }
}

static void testWrap(void)
{
    XHCI_DEADLINE d;

    Case = "the clock's wrap";
    XhciDeadlineInit(&d);
    Now = 0xFFFFFF00UL;
    (VOID)XhciDeadlineArm(&d, 0x200UL);
    CHECK(d.Due == 0x100UL, "its value past the wrap");
    Now = 0xFFFFFFFFUL;
    CHECK(!XhciDeadlineDue(&d), "not due before the wrap");
    Now = 0UL;
    CHECK(!XhciDeadlineDue(&d), "not due at the wrap");
    Now = 0xFFUL;
    CHECK(!XhciDeadlineDue(&d), "not due 1 ms before its time");
    Now = 0x100UL;
    CHECK(XhciDeadlineDue(&d), "due at its time");
}

static void testBound(void)
{
    XHCI_DEADLINE d;
    ULONG late;

    Case = "the half-range bound";
    XhciDeadlineInit(&d);
    d.Refused = 0;
    Now = 5UL;
    CHECK(XhciDeadlineArm(&d, XHCI_TIMER_LIMIT_MS) == 1, "the longest interval armed");
    Now = 5UL + XHCI_TIMER_LIMIT_MS - 1UL;
    CHECK(!XhciDeadlineDue(&d), "not due 1 ms before it");
    Now = 5UL + XHCI_TIMER_LIMIT_MS;
    CHECK(XhciDeadlineDue(&d), "due at it");

    XhciDeadlineInit(&d);
    Now = 100UL;
    (VOID)XhciDeadlineArm(&d, 50UL);
    CHECK(XhciDeadlineArm(&d, XHCI_TIMER_LIMIT_MS + 1UL) == 0, "one past it refused");
    CHECK(d.Refused == 1UL, "counted");
    CHECK(XhciDeadlineArm(&d, 0xFFFFFFFFUL) == 0, "the widest refused");
    CHECK(d.Refused == 2UL, "counted again");
    CHECK(d.Armed == 1UL && d.Due == 150UL, "the deadline as it was");
    Now = 150UL;
    CHECK(XhciDeadlineDue(&d), "due at its earlier time");

    /* The stated limit (record 0050, section 9.3, question 913): a
     * deadline's coming is recognised only when it is first read less than
     * half the clock's range after its time; past that the answer is
     * ambiguous, the clock alone unable to tell how many times it has
     * wrapped: not due while the clock less its time is 0x80000000 to
     * 0xFFFFFFFF, due again after a whole wrap. One read before then stays
     * due. */
    Case = "a deadline first read half the range past its time";
    XhciDeadlineInit(&d);
    Now = 0UL;
    (VOID)XhciDeadlineArm(&d, 1000UL);
    late = 1000UL + 0x7FFFFFFFUL;
    Now = late;
    CHECK(XhciDeadlineDue(&d), "due at the last value under half the range past it");
    XhciDeadlineInit(&d);
    Now = 0UL;
    (VOID)XhciDeadlineArm(&d, 1000UL);
    Now = late + 1UL;
    CHECK(!XhciDeadlineDue(&d), "not due when first read half the range past it");
    XhciDeadlineInit(&d);
    Now = 0UL;
    (VOID)XhciDeadlineArm(&d, 1000UL);
    Now = 1000UL;                       /* a full wrap later reads the same */
    Now += 0xFFFFFFFFUL;
    Now += 1UL;
    CHECK(XhciDeadlineDue(&d), "a full wrap past it reads as its own time");
    XhciDeadlineInit(&d);
    Now = 0UL;
    (VOID)XhciDeadlineArm(&d, 1000UL);
    Now = late + 1UL;
    XhciDeadlineStop(&d);
    CHECK(!XhciDeadlineDue(&d), "stopped first half the range past it: not due");
}

static void testCreate(void)
{
    PXHCI_CORE core;
    UCHAR block[64];
    ULONG width;
    ULONG i;
    ULONG bad;
    ULONG pool;

    Case = "the state as created";
    pool = PoolLive;
    core = XhciCoreCreate((PVOID)block);
    CHECK(core != NULL, "state created");
    if (core == NULL) {
        return;
    }
    CHECK(core->Host == (PVOID)block, "the host's handle kept");
    CHECK(core->ScratchVa == NULL, "no scratch until the host gives one");
    CHECK(core->ScratchPa == 0, "its address 0 until then");
    width = (ULONG)sizeof(core->ScratchPa);
    CHECK(width == 4UL, "the address the contract's 32-bit device address");
    Now = 0x40000000UL;
    CHECK(!XhciDeadlineDue(&core->LinkRecoverTimer), "the links' deadline not armed, not due");
    bad = 0;
    for (i = 0; i < HCD_MAX_HUBS; i++) {
        if (core->Hubs[i].Used || core->Hubs[i].RearmArmed ||
            core->Hubs[i].RearmPorts || XhciDeadlineDue(&core->Hubs[i].RearmTimer)) {
            bad++;
        }
    }
    CHECK(bad == 0, "every hub record free, its tick not armed and not due");
    width = (ULONG)(sizeof(core->Hubs) / sizeof(core->Hubs[0]));
    CHECK(width == HCD_MAX_HUBS, "one record per topology node");

    Case = "the scratch's words as the host gives them";
    core->ScratchVa = (PVOID)block;      /* rdcu_hcd_dma.c, at the start */
    core->ScratchPa = 0xFFFFF000UL;
    CHECK(core->ScratchVa == (PVOID)block, "the virtual address as given");
    CHECK(core->ScratchPa == 0xFFFFF000UL, "the device address as given, below 4 GB");
    core->ScratchVa = NULL;              /* and at the release */
    CHECK(core->ScratchVa == NULL, "taken back");
    XhciCoreFree(core);
    CHECK(PoolLive == pool, "the state released");

    Case = "the core's free passes over NULL";
    NullFrees = 0;
    XhciCoreFree(NULL);
    XhciMemFree(NULL);
    CHECK(NullFrees == 0 && PoolLive == pool,
          "no NULL given to RdcuSvcMemFree");
}

int main(void)
{
    testNeverArmed();
    testArmedDue();
    testReadAgain();
    testStop();
    testLinkShared();
    testHubTick();
    testCoarse();
    testWrap();
    testBound();
    testCreate();
    printf("test_xhci_corestate: %d failures\n", Fails);
    return Fails != 0;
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

/* Context: any. The fixture's clock advances on its scripted waits. */
void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

#include "wait_log_fake.h"
