/*
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include "xhci_core.h"

static RDCU_U32 Sample;
static ULONG Traces;
static ULONG Failures;

/* Context: any. The test advances the sampled clock explicitly. */
RDCU_U32 RdcuSvcClockMs(void)
{
    return Sample;
}

/* Context: any. The fake sample stays fixed through the probe stalls. */
void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

/* Context: any. The fake sink counts lines without waiting. */
RDCU_BOOL RdcuSvcLogLine(const char *text)
{
    (void)text;
    Traces++;
    return RDCU_TRUE;
}

/* Context: work. This suite uses stack storage. */
void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    (void)bytes;
    return RDCU_NULL;
}

/* Context: work. This suite uses stack storage. */
void RdcuSvcMemFree(void *p)
{
    (void)p;
}

#define CHECK(ok) do { if (!(ok)) { \
    printf("test_xhci_waitbudget:%d: %s\n", __LINE__, #ok); \
    Failures++; \
} } while (0)

/* Context: host test work, no lock held. */
static void frozen(void)
{
    XHCI_DEADLINE wait;
    ULONG i;

    Sample = 21;
    XhciWaitArm(&wait, 21, 10);
    for (i = 1; i < 395; i++) {
        CHECK(!XhciWaitSpent(&wait, "frozen"));
    }
    CHECK(XhciWaitSpent(&wait, "frozen"));
    CHECK(XhciWaitSpent(&wait, "frozen"));
    CHECK(Traces == 1);
}

/* Context: host test work, no lock held. */
static void movesThenStops(void)
{
    XHCI_DEADLINE wait;
    ULONG i;

    Sample = 0;
    XhciWaitArm(&wait, 20, 10);
    for (i = 1; i < 391; i++) {
        CHECK(!XhciWaitSpent(&wait, "first sample"));
    }
    Sample++;
    for (i = 1; i < 391; i++) {
        CHECK(!XhciWaitSpent(&wait, "second sample"));
    }
    CHECK(XhciWaitSpent(&wait, "second sample"));
    CHECK(Traces == 2);
}

/* Context: host test work, no lock held. */
int main(void)
{
    XHCI_DEADLINE wait;

    frozen();
    movesThenStops();
    Sample = 0xFFFFFFF0UL;
    XhciWaitArm(&wait, 20, 10);
    Sample = 3;
    CHECK(!XhciWaitSpent(&wait, "wrap"));
    Sample = 4;
    CHECK(XhciWaitSpent(&wait, "wrap"));
    CHECK(Traces == 2);
    printf("test_xhci_waitbudget: %lu failures\n", Failures);
    return Failures != 0;
}
