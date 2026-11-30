/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 * Record 0082: the real per-attempt counter initializer. */
#include <stdio.h>
#include <string.h>
#include "xhci_core.h"
#include "xhci_counters.c"
static XHCI_CORE Core;
static ULONG Held, Faults, Takes, Published, FreeRings;
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *word)
{
    if (ext != &Core.Hc || Held) Faults++;
    Held = 1; Takes++; *word = 17;
}
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD word)
{
    if (ext != &Core.Hc || !Held || word != 17) Faults++;
    Held = 0;
}
VOID XhciTimersPublish(PXHCI_TIMERS t, PULONG max, PULONG bins)
{
    ULONG i;
    if (!Held || t != &Core.Timers) Faults++;
    for (i = 0; i < 8; i++) max[i] = 100 + i;
    for (i = 0; i < 32; i++) bins[i] = 200 + i;
    Published++;
}
VOID HcdQuirkPublishLocked(PXHCI_EXTENSION ext, PXHCIHC_COUNTERS c)
{
    if (!Held || ext != &Core.Hc || c != &Core.Counters || !Published) Faults++;
    c->QuirkMsiRefused = ext->Quirk.MsiRefused;
}
ULONG XhciPoolFree(const XHCI_RING_POOL *pool)
{
    if (!Held || pool != &Core.Hc.RingPool) Faults++;
    return FreeRings;
}
int main(void)
{
    ULONG i;
    ULONG *p;
    ULONG fails;
    ULONG checks;

    memset(&Core, 0xA5, sizeof(Core));
    HcdCountersStartBegin(&Core);
    fails = 0;
    checks = 0;
    p = (ULONG *)&Core.Counters;
    for (i = 0; i < sizeof(Core.Counters) / sizeof(ULONG); i++) {
        ULONG expected;
        expected = (&p[i] == &Core.Counters.HciVersions ||
                    &p[i] == &Core.Counters.HciAccept096Value ||
                    &p[i] == &Core.Counters.HciVersionPolicy) ? 0xFFFFFFFFUL : 0;
        checks++;
        if (p[i] != expected) fails++;
    }
    checks += 3;
    if (Core.AttemptPrepared != 1) fails++;
    if (Core.Hc.Flags != 0xA5A5A5A5UL) fails++;
    if (Core.MsiAvoidDecided != 0xA5A5A5A5UL) fails++;
    Core.Counters.QuirkMsiRefused = 3;
    HcdCountersStartBegin(&Core);
    checks++;
    if (Core.Counters.QuirkMsiRefused != 0 || Core.AttemptPrepared != 1) fails++;
    Core.Hc.FatalStatusDetected = 5;
    Core.Hc.InterruptMaskFailures = 7;
    Core.Hc.LineRetireState = 9;
    Core.Hc.Quirk.MsiRefused = 11;
    Core.Counters.SlotsEnabled = 23;
    for (i = 0; i <= XHCI_MAX_POOL_RINGS; i++) {
        ULONG j;
        FreeRings = i;
        XhciCountersPoll(&Core);
        checks += 9;
        if (Held || Faults) fails++;
        if (Takes != i + 1 || Published != i + 1) fails++;
        if (Core.Counters.FatalStatus != 5) fails++;
        if (Core.Counters.InterruptMaskFailures != 7) fails++;
        if (Core.Counters.LineRetireState != 9) fails++;
        if (Core.Counters.QuirkMsiRefused != 11) fails++;
        if (Core.Counters.PoolRingsInUse != XHCI_MAX_POOL_RINGS - i) fails++;
        if (Core.Counters.SlotsEnabled != 23) fails++;
        if (Core.Counters.HciVersions != 0xFFFFFFFFUL) fails++;
        for (j = 0; j < 8; j++) {
            checks++; if (Core.Counters.TimerLateMax[j] != 100 + j) fails++;
        }
        for (j = 0; j < 32; j++) {
            checks++; if (Core.Counters.TimerLate[j] != 200 + j) fails++;
        }
    }
    printf("test_xhci_readers: %lu checks, %lu failures\n", checks, fails);
    return fails ? 1 : 0;
}
