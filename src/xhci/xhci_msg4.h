/*
 * xhci_msg4.h - neutral mode-4 state and helpers (record 0082, M1).
 * Source: xHCI98 3.6.0.0 snapshot.
 */

#ifndef XHCI_MSG4_H
#define XHCI_MSG4_H
#include "xhci_types.h"

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4Window(PVOID mappedBar, ULONG barLength,
                      ULONG_PTR *resourceBase, PULONG ioSpaceLength);
#define XHCI_MSG4_SHARE_MIN             2UL
#define XHCI_MSG4_SHARE_MAX             16UL
#define XHCI_MSG4_SHARE_DEFAULT         8UL

#define XHCI_MSG4_NOT_FOUND             0xFFFFFFFFUL

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4ShareValue(ULONG read);

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4MaxMembers(ULONG share);

#define XHCI_MSG4_REFUSAL_SLOTS         8UL

typedef struct _XHCI_MSG4_REFUSALS {
    ULONG Count;
    ULONG Latched;
    ULONG Bdf[XHCI_MSG4_REFUSAL_SLOTS];
} XHCI_MSG4_REFUSALS, *PXHCI_MSG4_REFUSALS;

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4Bdf(ULONG bus, ULONG device, ULONG function);

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4Refused(const XHCI_MSG4_REFUSALS *t, ULONG known, ULONG bdf);

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4RefusalAdd(PXHCI_MSG4_REFUSALS t, ULONG known, ULONG bdf);

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4RefusalCount(const XHCI_MSG4_REFUSALS *t);

#define XHCI_MSG4_STRAY_LIMIT           256UL

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4StrayStep(PULONG run, ULONG claimed, ULONG pending);

#define XHCI_MSG4_STRANDED_LIMIT        8UL
#define XHCI_MSG4_STRANDED_WINDOW_TICKS 600UL

#define XHCI_MSG4_JUDGE_OK              0UL
#define XHCI_MSG4_JUDGE_TRIP            1UL

typedef struct _XHCI_MSG4_JUDGE {
    ULONG Stranded;         
    ULONG Held;             
    ULONG Stamp[XHCI_MSG4_STRANDED_LIMIT];  
    ULONG Run;              
    ULONG Claims;           
    ULONG DeadlineValid;
    ULONG Deadline;         
    ULONG Tripped;          
} XHCI_MSG4_JUDGE, *PXHCI_MSG4_JUDGE;

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
VOID XhciMsg4JudgeReset(PXHCI_MSG4_JUDGE j, ULONG claims);

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4JudgeStranded(PXHCI_MSG4_JUDGE j, ULONG now);

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
VOID XhciMsg4JudgeDrain(PXHCI_MSG4_JUDGE j, ULONG events, ULONG claims,
                        ULONG now);

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4JudgeTick(PXHCI_MSG4_JUDGE j, ULONG claims, ULONG now);

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
VOID XhciMsg4PackReasons(const UCHAR *reasons16, PULONG words4);

#endif
