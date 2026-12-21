/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
/* Build the real transfer engine alongside the adapter's fakes. */
#define XhciEventRingPending LifeModelXhciEventRingPending
#define XhciRingDequeueCycle LifeModelXhciRingDequeueCycle
#define XhciRingDequeuePA LifeModelXhciRingDequeuePA
#define XhciTrbResetEndpoint LifeModelXhciTrbResetEndpoint
#define XhciTrbSetTrDequeue LifeModelXhciTrbSetTrDequeue
#define XhciTrbStopEndpoint LifeModelXhciTrbStopEndpoint
#define XhciXferQueueDrain FixtureXhciXferQueueDrain
#define XhciXferSubmitControlEx FixtureXhciXferSubmitControlEx
#define XhciXferSubmitNormal FixtureXhciXferSubmitNormal
#define XhciRingCapacity LifeModelXhciRingCapacity
#define XhciRingFree LifeModelXhciRingFree
#include "xhci_xfer.c"
