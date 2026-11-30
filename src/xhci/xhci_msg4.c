/*
 * xhci_msg4.c - neutral mode-4 helpers and judge (record 0082, M1).
 * Source: xHCI98 3.6.0.0 snapshot.
 */

#include "xhci_msg4.h"
#include "xhci.h"

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4Window(PVOID mappedBar, ULONG barLength,
                      ULONG_PTR *resourceBase, PULONG ioSpaceLength)
{
    *resourceBase = 0;
    *ioSpaceLength = 0;
    if (mappedBar == NULL || barLength < XHCI_CAP_REGISTERS_BYTES) {
        return 0;
    }
    *resourceBase = (ULONG_PTR)mappedBar;
    *ioSpaceLength = barLength;
    return 1;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4ShareValue(ULONG read)
{
    if (read == XHCI_MSG4_NOT_FOUND) {
        return XHCI_MSG4_SHARE_DEFAULT;
    }
    if (read < XHCI_MSG4_SHARE_MIN) {
        
        return 0;
    }
    if (read > XHCI_MSG4_SHARE_MAX) {
        return XHCI_MSG4_SHARE_MAX;
    }
    return read;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4MaxMembers(ULONG share)
{
    return share;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4Bdf(ULONG bus, ULONG device, ULONG function)
{
    return ((bus & 0xFFUL) << 8) | ((device & 0x1FUL) << 3) |
           (function & 0x7UL);
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4Refused(const XHCI_MSG4_REFUSALS *t, ULONG known, ULONG bdf)
{
    ULONG i;

    if (t->Latched) {
        return 1;
    }
    if (!known) {
        return 0;
    }
    for (i = 0; i < t->Count && i < XHCI_MSG4_REFUSAL_SLOTS; i++) {
        if (t->Bdf[i] == bdf) {
            return 1;
        }
    }
    return 0;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4RefusalAdd(PXHCI_MSG4_REFUSALS t, ULONG known, ULONG bdf)
{
    ULONG i;

    if (!known) {
        t->Latched = 1;
        return 1;
    }
    for (i = 0; i < t->Count && i < XHCI_MSG4_REFUSAL_SLOTS; i++) {
        if (t->Bdf[i] == bdf) {
            return 1;
        }
    }
    if (t->Count >= XHCI_MSG4_REFUSAL_SLOTS) {
        t->Latched = 1;
        return 0;
    }
    t->Bdf[t->Count] = bdf;
    t->Count++;
    if (t->Count >= XHCI_MSG4_REFUSAL_SLOTS) {
        t->Latched = 1;
    }
    return 1;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4RefusalCount(const XHCI_MSG4_REFUSALS *t)
{
    return t->Count + (t->Latched ? 1UL : 0UL);
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4StrayStep(PULONG run, ULONG claimed, ULONG pending)
{
    if (claimed || pending) {
        *run = 0;
        return 0;
    }
    if (*run >= XHCI_MSG4_STRAY_LIMIT) {
        return 0;
    }
    (*run)++;
    return (*run == XHCI_MSG4_STRAY_LIMIT) ? 1UL : 0UL;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
VOID XhciMsg4JudgeReset(PXHCI_MSG4_JUDGE j, ULONG claims)
{
    ULONG i;

    j->Held = 0;
    for (i = 0; i < XHCI_MSG4_STRANDED_LIMIT; i++) {
        j->Stamp[i] = 0;
    }
    j->Run = 0;
    j->Claims = claims;
    j->DeadlineValid = 0;
    j->Deadline = 0;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4JudgeStranded(PXHCI_MSG4_JUDGE j, ULONG now)
{
    ULONG i;

    j->Stranded++;
    if (j->Tripped) {
        return XHCI_MSG4_JUDGE_OK;
    }
    if (j->Held >= XHCI_MSG4_STRANDED_LIMIT) {
        for (i = 1; i < XHCI_MSG4_STRANDED_LIMIT; i++) {
            j->Stamp[i - 1] = j->Stamp[i];
        }
        j->Held = XHCI_MSG4_STRANDED_LIMIT - 1;
    }
    j->Stamp[j->Held] = now;
    j->Held++;
    if (j->Held == XHCI_MSG4_STRANDED_LIMIT &&
        now - j->Stamp[0] <= XHCI_MSG4_STRANDED_WINDOW_TICKS) {
        j->Tripped = 1;
        return XHCI_MSG4_JUDGE_TRIP;
    }
    return XHCI_MSG4_JUDGE_OK;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
VOID XhciMsg4JudgeDrain(PXHCI_MSG4_JUDGE j, ULONG events, ULONG claims,
                        ULONG now)
{
    if (j->Tripped) {
        return;
    }
    if (claims != j->Claims) {
        j->Claims = claims;
        j->Run = 0;
        j->DeadlineValid = 0;
        return;
    }
    if (events == 0) {
        return;
    }
    if (j->Run < XHCI_MSG4_STRANDED_LIMIT) {
        j->Run++;
    }
    if (j->Run == XHCI_MSG4_STRANDED_LIMIT && !j->DeadlineValid) {
        j->DeadlineValid = 1;
        j->Deadline = now + 1;
    }
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
ULONG XhciMsg4JudgeTick(PXHCI_MSG4_JUDGE j, ULONG claims, ULONG now)
{
    if (j->Tripped) {
        return XHCI_MSG4_JUDGE_OK;
    }
    if (claims != j->Claims) {
        j->Claims = claims;
        j->Run = 0;
        j->DeadlineValid = 0;
        return XHCI_MSG4_JUDGE_OK;
    }
    if (j->DeadlineValid && (LONG)(now - j->Deadline) >= 0) {
        j->Tripped = 1;
        return XHCI_MSG4_JUDGE_TRIP;
    }
    return XHCI_MSG4_JUDGE_OK;
}

/* Context: any; nonwaiting, no services or locks taken.
 * Caller serializes mutable state and owns outputs; no retention. */
VOID XhciMsg4PackReasons(const UCHAR *reasons16, PULONG words4)
{
    ULONG w;
    ULONG b;

    for (w = 0; w < 4; w++) {
        words4[w] = 0;
        for (b = 0; b < 4; b++) {
            words4[w] |= (ULONG)reasons16[w * 4 + b] << (b * 8);
        }
    }
}
