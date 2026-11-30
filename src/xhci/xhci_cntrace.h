/*
 * xhci_cntrace.h - the trace of a counter block (xhci_cntrace.c), which
 * the host's poll calls (rdc-usb-windows's rdcu_hcd_log.c). Written new
 * for the move: the function was static where it was, and had no
 * declaration. Its name is kept. Only the test build's trace channel
 * (XHCI_DBG_TRACE) has it, as before.
 */

#ifndef XHCI_CNTRACE_H
#define XHCI_CNTRACE_H

#include "xhci_counters.h"
#include "xhci_dbg.h"

#ifdef XHCI_DBG_TRACE
/* Context: work; lock not held. */
VOID hcdCountersTrace(const XHCIHC_COUNTERS *cnt);
#endif

#endif
