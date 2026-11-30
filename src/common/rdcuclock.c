/*
 * rdcuclock.c - fixed-period count accumulator (record 0082, E1).
 * Moved from rdc-usb-windows rdcu_ehci_pure.c, written there for record 0015.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 */

#include "rdcuclock.h"

/* Any context; exclusive before publication or after all readers stop.
   No lock taken, no services and no waits. Reject before changing state. */
int RdcuClockInit(RDCU_CLOCK *Clock, RDCU_U32 Tick,
                       RDCU_U32 Increment)
{
    if (Increment > 4294957UL) {
        return 0;
    }
    Clock->LastTick = Tick;
    Clock->Increment = (Increment != 0) ? Increment : 100000UL;
    Clock->Ms = 0;
    Clock->Frac = 0;
    return 1;
}

/* Any context; caller serializes At and excludes init. No lock taken,
   no services and no waits. Samples must be less than a full wrap apart. */
RDCU_U32 RdcuClockAt(RDCU_CLOCK *Clock, RDCU_U32 Tick)
{
    RDCU_U32 delta = Tick - Clock->LastTick;

    Clock->LastTick = Tick;
    while (delta != 0) {
        RDCU_U32 chunk = (delta > 1000UL) ? 1000UL : delta;

        Clock->Frac += chunk * Clock->Increment;
        Clock->Ms += Clock->Frac / 10000UL;
        Clock->Frac %= 10000UL;
        delta -= chunk;
    }
    return Clock->Ms;
}

/* Any context; no lock held or taken, no services and no waits. Init
   excluded; At may overlap because Increment is immutable. */
RDCU_U32 RdcuClockStep(const RDCU_CLOCK *Clock)
{
    return (Clock->Increment + 9999UL) / 10000UL;
}

