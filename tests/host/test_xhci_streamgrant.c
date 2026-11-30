/*
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 * Record 0080, step 1: the pure grant rule. Context: host test, no locks.
 */
#include "xhci_stream.h"
#include <stdio.h>

int main(void)
{
    static const RDCU_U32 cases[][4] = {
        {0, 0, 0, 0}, {1, 0, 0, 0}, {1, 2, 0, 0},
        {15, 15, 1, 1}, {15, 14, 1, 0}, {15, 16, 1, 0},
        {15, 0, 1, 0}, {15, 14, 0, 1}, {1, 1, 0, 1},
        {1, 1, 2, 1}, {15, 14, 2, 0},
        {0xffffffffUL, 0xffffffffUL, 0xffffffffUL, 1},
        {0xffffffffUL, 0xfffffffeUL, 0, 1},
        {0xfffffffeUL, 0xffffffffUL, 0, 0},
        {0xffffffffUL, 0xfffffffeUL, 0xffffffffUL, 0},
        {0, 1, 0, 0}
    };
    unsigned i;
    unsigned failures;

    failures = 0;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (XhciStreamGrantOk(cases[i][0], cases[i][1], cases[i][2]) !=
            cases[i][3]) {
            printf("FAIL grant case %u\n", i);
            failures++;
        }
    }
    printf("test_xhci_streamgrant: %u checks, %u failures\n", i, failures);
    return failures ? 1 : 0;
}
