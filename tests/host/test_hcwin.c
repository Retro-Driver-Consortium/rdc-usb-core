/*
 * test_hcwin.c - record 0082 E2 actual shared decoder.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "../../src/common/rdcuhcwin.h"
#include <stdio.h>

static unsigned Checks, Failures;
#define CHECK(x) do { Checks++; if (!(x)) { Failures++; \
    printf("line %u failed\n", (unsigned)__LINE__); } } while (0)

/* Host test context; no locks. Each call must overwrite the output even
   when it refuses a class, space type or masked-zero address. */
static void Window(RDCU_U32 Class, RDCU_U32 Bar0, RDCU_U32 Bar4,
                   RDCU_U32 Kind, RDCU_U32 Address)
{
    RDCU_U32 start = 0xDEADBEEFUL;
    CHECK(RdcuHcWindow(Class, Bar0, Bar4, &start) == Kind);
    CHECK(start == Address);
}

/* Host test context, no locks. Distinct BARs expose wrong-BAR selection;
   revision and attribute vectors expose wrong shifts and masks. */
int main(void)
{
    Window(0x0C030000UL, 0xFEBF1000UL, 0xC041UL, RDCU_WINDOW_IO, 0xC040UL);
    Window(0x0C0300FFUL, 0, 0xC05DUL, RDCU_WINDOW_IO, 0xC040UL);
    Window(0x0C030001UL, 0, 0xABCDC05DUL, RDCU_WINDOW_IO, 0xC040UL);
    Window(0x0C030000UL, 0xC041UL, 0, RDCU_WINDOW_NONE, 0);
    Window(0x0C030000UL, 0, 0xC040UL, RDCU_WINDOW_NONE, 0);
    Window(0x0C030000UL, 0, 1, RDCU_WINDOW_NONE, 0);
    Window(0x0C030000UL, 0, 0x1DUL, RDCU_WINDOW_NONE, 0);
    Window(0x0C031000UL, 0xFEBF1008UL, 0xC041UL, RDCU_WINDOW_MEMORY, 0xFEBF1000UL);
    Window(0x0C0310FFUL, 0xFEBF101EUL, 0, RDCU_WINDOW_MEMORY, 0xFEBF1010UL);
    Window(0x0C032001UL, 0xFEBF1000UL, 0xC041UL, RDCU_WINDOW_MEMORY, 0xFEBF1000UL);
    Window(0x0C0320FFUL, 0xFFFFFFFEUL, 0, RDCU_WINDOW_MEMORY, 0xFFFFFFF0UL);
    Window(0x0C031000UL, 0, 0xFEBF1000UL, RDCU_WINDOW_NONE, 0);
    Window(0x0C032000UL, 0, 0xFEBF1000UL, RDCU_WINDOW_NONE, 0);
    Window(0x0C031000UL, 0xFEBF1001UL, 0, RDCU_WINDOW_NONE, 0);
    Window(0x0C032000UL, 0xFEBF1001UL, 0, RDCU_WINDOW_NONE, 0);
    Window(0x0C031000UL, 0xEUL, 0, RDCU_WINDOW_NONE, 0);
    Window(0x0C032000UL, 0xEUL, 0, RDCU_WINDOW_NONE, 0);
    Window(0x0C033000UL, 0xFEBF1000UL, 0xC041UL, RDCU_WINDOW_NONE, 0);
    Window(0x0C038000UL, 0xFEBF1000UL, 0xC041UL, RDCU_WINDOW_NONE, 0);
    Window(0x02000000UL, 0xFEBF1000UL, 0xC041UL, RDCU_WINDOW_NONE, 0);
    Window(0, 0xFEBF1000UL, 0xC041UL, RDCU_WINDOW_NONE, 0);
    Window(0xFFFFFFFFUL, 0xFFFFFFFFUL, 0xFFFFFFFFUL, RDCU_WINDOW_NONE, 0);
    printf("test_hcwin: %u checks, %u failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
