/*
 * test_clock.c - record 0082 E1, actual shared accumulator bodies.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include "../../src/common/rdcuclock.h"

static unsigned Checks, Failures;
#define CHECK(c) do { Checks++; if (!(c)) { Failures++; \
    printf("FAIL line %d\n", __LINE__); } } while (0)

/* Build-host context, no locks; no shared state. */
int main(void)
{
    RDCU_CLOCK c, before, one;
    RDCU_U32 i, ms;

    CHECK(RdcuClockInit(&c, 5000, 100144));
    CHECK(RdcuClockAt(&c, 5000) == 0 && c.Frac == 0);
    CHECK(RdcuClockAt(&c, 5001) == 10 && c.Frac == 144);
    CHECK(RdcuClockAt(&c, 5100) == 1001 && c.Frac == 4400);
    CHECK(RdcuClockInit(&c, 0, 0));
    CHECK(c.Increment == 100000 && RdcuClockAt(&c, 3) == 30);
    CHECK(RdcuClockInit(&c, 0, 100144));
    CHECK(RdcuClockAt(&c, 1000) == 10014 && c.Frac == 4000);
    CHECK(RdcuClockInit(&c, 0, 100144));
    CHECK(RdcuClockAt(&c, 1001) == 10024 && c.Frac == 4144);
    CHECK(RdcuClockInit(&c, 0, 100144));
    CHECK(RdcuClockAt(&c, 100000) == 1001440 && c.Frac == 0);
    CHECK(RdcuClockInit(&one, 0, 100144));
    for (i = 1; i <= 100000; i++) {
        (void)RdcuClockAt(&one, i);
    }
    CHECK(one.Ms == c.Ms && one.Frac == c.Frac);
    CHECK(RdcuClockInit(&c, 0xFFFFFFFEUL, 156250));
    CHECK(RdcuClockAt(&c, 2) == 62 && c.Frac == 5000);
    CHECK(RdcuClockInit(&c, 0, 10000));
    c.Ms = 0xFFFFFFFEUL;
    CHECK(RdcuClockAt(&c, 4) == 2);
    /* A delta with the sign bit set is still a forward modulo delta. */
    CHECK(RdcuClockInit(&c, 0, 1));
    CHECK(RdcuClockAt(&c, 0x80000001UL) == 214748UL);
    CHECK(c.Frac == 3649);
    CHECK(RdcuClockInit(&c, 0, 4294957UL));
    CHECK(RdcuClockAt(&c, 2) == 858 && c.Frac == 9914);
    CHECK(RdcuClockAt(&c, 1002) == 430354UL && c.Frac == 6914);
    CHECK(RdcuClockInit(&c, 0, 4294957UL));
    c.Frac = 9999;
    CHECK(RdcuClockAt(&c, 1000) == 429496UL && c.Frac == 6999);
    before = c;
    CHECK(!RdcuClockInit(&c, 17, 4294958UL));
    CHECK(c.LastTick == before.LastTick && c.Increment == before.Increment &&
          c.Ms == before.Ms && c.Frac == before.Frac);
    CHECK(!RdcuClockInit(&c, 0, 4294966UL));
    CHECK(c.LastTick == before.LastTick && c.Increment == before.Increment &&
          c.Ms == before.Ms && c.Frac == before.Frac);
    CHECK(!RdcuClockInit(&c, 0, 0xFFFFFFFFUL));
    CHECK(RdcuClockInit(&c, 0, 160000));
    CHECK(RdcuClockStep(&c) == 16);
    CHECK(RdcuClockInit(&c, 0, 160001));
    CHECK(RdcuClockStep(&c) == 17); /* host must refuse this resolution */
    CHECK(RdcuClockInit(&c, 0, 100144));
    (void)RdcuClockAt(&c, 11);
    before = c;
    for (i = 0; i < 5; i++) {
        CHECK(RdcuClockStep(&c) == 11);
        CHECK(c.LastTick == before.LastTick && c.Increment == before.Increment &&
              c.Ms == before.Ms && c.Frac == before.Frac);
    }
    ms = RdcuClockAt(&c, 12);
    CHECK(ms == 120 && c.Frac == 1728 && c.Increment == 100144);
    printf("test_clock: %u checks, %u failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
