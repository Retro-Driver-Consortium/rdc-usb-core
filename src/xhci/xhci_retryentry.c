/* Retry handle entries, record 0078.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "xhci_retryburst.h"
#include "rdcuxhc.h"

/* Context: work, start serialized, no contract lock held. */
void RdcuXhciRetrySetup(RDCU_CTL *ctl, RDCU_U32 found,
                        RDCU_U32 raw, RDCU_U32 scale)
{
    XhciRetryStart(RdcuXhciCore(ctl), found, raw, scale);
}

/* Context: work or deferred, controller lock held; no wait or re-lock. */
RDCU_U32 RdcuXhciRetryStatusLocked(RDCU_CTL *ctl, RDCU_U32 *value,
                                  RDCU_U32 *tries, RDCU_U32 *nextS)
{
    PXHCI_CORE core;
    core = RdcuXhciCore(ctl);
    return XhciRetryStatusLocked(core,
                                value, tries, nextS);
}

/* Context: work, serialized resume; lifecycle exclusion then controller
 * lock held; no wait or acquisition. Writes no resumed state. */
RDCU_U32 RdcuXhciRetryResumeAdmitLocked(RDCU_CTL *ctl)
{
    return XhciRetryResumeAdmitLocked(RdcuXhciCore(ctl));
}

/* Context: work, same serialized resume; lifecycle exclusion then controller
 * lock held; successful Admit and host re-arm precede this, no wait. */
void RdcuXhciRetryResumeCommitLocked(RDCU_CTL *ctl)
{
    XhciRetryResumeCommitLocked(RdcuXhciCore(ctl));
}
