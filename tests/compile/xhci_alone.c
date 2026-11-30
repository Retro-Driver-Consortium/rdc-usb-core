/*
 * xhci_alone.c - a compile-only check of the xHCI core's headers in
 * src/xhci (design record 0048, step 3), as the core's files include them:
 * the types header alone and twice, with no operating system header, then
 * every other header, hcd_svc.h last, which takes its types from the others.
 * Nothing is linked or run.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_types.h"
#include "xhci_types.h"
#include "rdcu_streams.h"
#include "xhci.h"
#include "xhci_bot.h"
#include "xhci_cntrace.h"
#include "xhci_core.h"
#include "xhci_counters.h"
#include "xhci_ctl.h"
#include "xhci_cfgctl.h"
#include "xhci_cfgqueue.h"
#include "xhci_ctltimers.h"
#include "xhci_dbg.h"
#include "xhci_desc.h"
#include "xhci_devcall.h"
#include "xhci_devev.h"
#include "xhci_enum.h"
#include "xhci_enumctl.h"
#include "xhci_func.h"
#include "xhci_hub.h"
#include "xhci_hubctl.h"
#include "xhci_hw.h"
#include "xhci_inj.h"
#include "xhci_link.h"
#include "xhci_list.h"
#include "xhci_log.h"
#include "xhci_own.h"
#include "xhci_pipe.h"
#include "xhci_pirq.h"
#include "xhci_poll.h"
#include "xhci_poller.h"
#include "xhci_probe.h"
#include "xhci_psw.h"
#include "xhci_quirk.h"
#include "xhci_quirkctl.h"
#include "xhci_rec.h"
#include "xhci_regsrc.h"
#include "xhci_reset.h"
#include "xhci_retry.h"
#include "xhci_retryctl.h"
#include "xhci_sshub.h"
#include "xhci_sshubctl.h"
#include "xhci_stage.h"
#include "xhci_staging.h"
#include "xhci_stream.h"
#include "xhci_strict.h"
#include "xhci_strictchk.h"
#include "xhci_susp.h"
#include "xhci_suspedge.h"
#include "xhci_timers.h"
#include "xhci_tol.h"
#include "xhci_topo.h"
#include "xhci_usbport.h"
#include "xhci_whyrec.h"
#include "xhci_xfer.h"
#include "xhci_xferio.h"
#include "xhci_xpipe.h"
#include "xhci_xport.h"
#include "xhci_xstat.h"
#include "hcd_svc.h"

XHCI_C_ASSERT(AloneLockWordIs8, sizeof(XHCI_LOCK_WORD) == 1);
XHCI_C_ASSERT(AloneUlongPtrIsPointerWide, sizeof(ULONG_PTR) == sizeof(PVOID));
XHCI_C_ASSERT(AlonePushortIsPointerWide, sizeof(PUSHORT) == sizeof(PVOID));
XHCI_C_ASSERT(AlonePcharIsPointerWide, sizeof(PCHAR) == sizeof(PVOID));

typedef struct _XHCI_ALONE {
    UCHAR First;
    ULONG Second;
} XHCI_ALONE;

XHCI_C_ASSERT(AloneFieldOffset, XHCI_FIELD_OFFSET(XHCI_ALONE, Second) == 4);

typedef VOID (NTAPI *XHCI_ALONE_CALL)(PVOID);

ULONG XhciAloneProbe(PVOID Unused, XHCI_LOCK_WORD Word)
{
    UNREFERENCED_PARAMETER(Unused);
    return (ULONG)Word + (ULONG)sizeof(XHCI_ALONE_CALL);
}
