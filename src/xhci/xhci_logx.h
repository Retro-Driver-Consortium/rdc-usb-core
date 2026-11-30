/*
 * xhci_logx.h - the xHCI core's part of the log's export (design record
 * 0060, section 5, step 2b; record 0037, sections 3.2 to 3.7): one
 * controller's four sections, its identity, its log state, its counters
 * and its notes, read in one hold of the controller lock; the drain every
 * drain of the notes goes through, which keeps the state the export needs
 * to tell whether the oldest held byte begins a record; and the clear of
 * the notes. On PXHCI_CORE: the table's members that reach these from an
 * RDCU_CTL are step 2c's, with record 0050's pair 6.
 *
 * The drain state is XHCI_CORE's member Logx, appended at its end, outside
 * the extension, which every start clears (question 1180): it belongs to
 * the start epoch it records, and the first look that finds StartEpoch
 * another resets it, its count of clears kept.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_LOGX_H
#define XHCI_LOGX_H

#include "xhci_core.h"
#include "rdcucore.h"

/* The directory entries of one controller: identity, log state, counters,
   notes, in that order (record 0060, section 5.4). */
#define XHCI_LOGX_ENTRIES       4UL

/* The words of the log state: XHCI_LOG's 22 from Enabled to FlushFailures,
   ErrorRecords' 64 bytes as 16 words, then Drained, Clears and ClearAt
   (record 0060, section 5.6). */
#define XHCI_LOGX_STATE_WORDS   41UL

/* Takes at most capacity of the notes' oldest bytes into out, as
   XhciLogDrain does, and answers what it answered; first a look (the
   epoch, a drop seen), then, only when it took a byte, the drain's state:
   the bytes drained, the front's position after it, the last byte taken.
   Every drain of a controller's notes, the host's flush among them, goes
   through this (record 0037, question 88 (a)).
   Context: any in which the host may hold the controller lock, which is
   held; calls no service. */
ULONG XhciLogxDrain(PXHCI_CORE core, UCHAR *out, ULONG capacity);

/* The controller's sections into part's image (rdcucore.h, RDCU_LOG_PART):
   its four entries at part->EntryAt and its sections from part->At, in
   one hold of the controller lock; nothing written with part->Image
   RDCU_NULL, part->Needed filled either way. id is the identity the
   controller was created with, its words 2 and 3; RDCU_NULL writes them
   RDCU_LOG_IDENT_NONE. Returns RDCU_OK.
   Context: RdcuLogExport's (work or deferred), no contract lock held; the
   image memory the host may touch with the controller lock held; not
   while the controller's start or stop runs (record 0060, section 6). */
RDCU_STATUS XhciLogxPart(PXHCI_CORE core, const RDCU_PCI_ID *id, RDCU_LOG_PART *part);

/* The notes cleared in one hold: drained through XhciLogxDrain into a
   chunk on the stack and discarded until it answers 0, the clear's record
   number set to Appends and the clears counted. Counters are never
   cleared. Returns RDCU_OK.
   Context: RdcuLogClear's (work or deferred), no contract lock held; not
   while the controller's start or stop runs. */
RDCU_STATUS XhciLogxClear(PXHCI_CORE core);

/* Record 0082: synchronous flush result. Decision is meaningful only for
 * NO_GO/DONE; AcceptedBytes only for DONE. Private busy state lasts from
 * allocation through destruction and is held under controller lock. */
#define XHCI_LOG_RUN_INVALID 0UL
#define XHCI_LOG_RUN_DISABLED 1UL
#define XHCI_LOG_RUN_SINK_OFF 2UL
#define XHCI_LOG_RUN_BUSY 3UL
#define XHCI_LOG_RUN_NO_GO 4UL
#define XHCI_LOG_RUN_DONE 5UL
typedef struct _XHCI_LOG_FLUSH_RESULT {
    ULONG State, Decision, AcceptedBytes;
} XHCI_LOG_FLUSH_RESULT;
/* Work, no contract lock held; may wait in unlocked sink only. External
 * caller serializes sink settings and lifecycle/destruction. Borrows core
 * through return; overlap/recursion returns BUSY without any callback. */
XHCI_LOG_FLUSH_RESULT XhciLogFlushRun(PXHCI_CORE core, ULONG reason, ULONG counters);

#endif /* XHCI_LOGX_H */
