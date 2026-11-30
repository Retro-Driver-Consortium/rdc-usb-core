/*
 * rdcuclock.h - pure fixed-period accumulator (record 0082, E1).
 * Type and arithmetic moved from rdc-usb-windows rdcu_ehci_pure.c/.h.
 * Copyright (c) 2026 Retro Driver Consortium.
 */
#ifndef RDCUCLOCK_H
#define RDCUCLOCK_H

#include "rdcuhost.h"

typedef struct _RDCU_CLOCK {
    RDCU_U32 LastTick;
    RDCU_U32 Increment; /* immutable 100 ns units per tick */
    RDCU_U32 Ms;
    RDCU_U32 Frac;      /* less than 10000 */
} RDCU_CLOCK;

/* Any context, no locks taken/services/waits. Exclusive before publication
   or reinit after readers stop. Zero increment uses 100000; >4294957
   returns 0 unchanged; otherwise initializes to zero and returns 1. */
int RdcuClockInit(RDCU_CLOCK *Clock, RDCU_U32 Tick, RDCU_U32 Increment);

/* Any context, no locks taken/services/waits. Caller serializes At and
   excludes init; initialized live Clock. Unsigned modulo tick delta,
   chunks <=1000; Frac carry included without overflow. Returns wrapping
   milliseconds. Cannot detect a missed full tick wrap. */
RDCU_U32 RdcuClockAt(RDCU_CLOCK *Clock, RDCU_U32 Tick);

/* Any context, no locks held/taken/services/waits. Init excluded through
   last reader; may overlap At. Reads only immutable Increment. */
RDCU_U32 RdcuClockStep(const RDCU_CLOCK *Clock);

#endif
