/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
/* The adapter uses its ordinary fakes outside the transfer engine. */
#define XhciRingCapacity UnusedXhciRingCapacity
#define XhciRingFree UnusedXhciRingFree
#define XhciXferIsoBei UnusedXhciXferIsoBei
#define XhciXferIsoFinalise UnusedXhciXferIsoFinalise
#define XhciXferIsoFlowNext UnusedXhciXferIsoFlowNext
#define XhciXferIsoFramePolicy UnusedXhciXferIsoFramePolicy
#define XhciXferIsoSiaNote UnusedXhciXferIsoSiaNote
#define XhciXferIsoStartPlan UnusedXhciXferIsoStartPlan
#define XhciXferSubmitIso UnusedXhciXferSubmitIso
#define XhciXferSubmitIsoDirect UnusedXhciXferSubmitIsoDirect
#define XhciFrameSample UnusedXhciFrameSample
#define XhciFrameIdNow UnusedXhciFrameIdNow
#define XhciTdSizeFormOf UnusedXhciTdSizeFormOf
#include "xadapt_rest.c"
#undef XhciTdSizeFormOf
#undef XhciRingCapacity
#undef XhciRingFree
#undef XhciXferIsoBei
#undef XhciXferIsoFinalise
#undef XhciXferIsoFlowNext
#undef XhciXferIsoFramePolicy
#undef XhciXferIsoSiaNote
#undef XhciXferIsoStartPlan
#undef XhciXferSubmitIso
#undef XhciXferSubmitIsoDirect
#undef XhciFrameSample
#undef XhciFrameIdNow
#define RdcuXhciCfgLinkReadyLocked UnusedPrototypeCfgLinkReadyLocked
#include "xhci.h"
#include "xhci_frameax.h"
#undef RdcuXhciCfgLinkReadyLocked

ULONG LifeModelXhciRingCapacity(const XHCI_RING *ring);
ULONG LifeModelXhciRingFree(const XHCI_RING *ring);

ULONG XhciRingCapacity(const XHCI_RING *ring)
{
    return LifeModelXhciRingCapacity(ring);
}

ULONG XhciRingFree(const XHCI_RING *ring)
{
    return LifeModelXhciRingFree(ring);
}

VOID XhciFrameSample(PXHCI_EXTENSION ext)
{
    (VOID)ext;
}

ULONG XhciFrameIdNow(PXHCI_EXTENSION ext, ULONG *frame)
{
    *frame = XhciFrameRead(ext, NULL);
    return 1;
}

ULONG XhciTdSizeFormOf(ULONG version)
{
    return (version >= XHCI_HCIVERSION_1_0) ? XHCI_TD_SIZE_FORM_PACKETS :
                                            XHCI_TD_SIZE_FORM_KIB;
}
