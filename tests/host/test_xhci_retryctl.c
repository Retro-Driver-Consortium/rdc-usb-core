/*
 * test_xhci_retryctl.c - host test of the retry's entries that reach the
 * extension alone (src/xhci/xhci_retryctl.c): a controller stopped after
 * repeated failures and tried again, whose every decision is
 * xhci_retry.c's (linked). The file is included, on a fake host with a
 * controller lock that notes who holds it, a note log, and a derivation
 * of the capability registers the test scripts:
 *
 * - the capability guard's revalidation: not needed where the guard is not
 *   set (nothing derived), equal, different and failed from the derivation
 *   and the comparison it is given (the lifetime's decode and the new
 *   one), the decode and the status of the lifetime left as they were;
 * - the burst: the recovery's admission deferred only while a burst runs
 *   and a leave stands; an attempt counted only in a burst, saturating
 *   one at a time;
 * - the lifetime's end: a running burst ended "ended" under the controller
 *   lock, its attempts kept as the last burst's, the note
 *   `ctrl.retry.burst` (the outcome in 31:16, the attempts in 15:0), the
 *   lock let go; no burst: the lock taken and nothing else done;
 * - the leave flag's writes: the value and its generation under the lock,
 *   by the table's path, phase and outcome (a query-stop's entry sets it,
 *   a cancel's outcome and a new lifetime clear it, the end of a lifetime
 *   keeps it set, a refused query's outcome clears it), the generation
 *   advanced at every write;
 * - a suspend and a resume: the clean run broken; a suspend alone clears a
 *   latched resume's mark;
 * - the proved invalidation: the lock taken, the word set, nothing else;
 * - the entries named ...Locked take no lock, and the others take it once
 *   and let it go.
 *
 * The file under test is included by XHCI_RETRYCTL_C_PATH when it is
 * defined, so that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(201, 202, 300)
#endif

#ifndef XHCI_RETRYCTL_C_PATH
#define XHCI_RETRYCTL_C_PATH "../../src/xhci/xhci_retryctl.c"
#endif
#include XHCI_RETRYCTL_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host -------------------------------------------------- */

static XHCI_EXTENSION Ext;

static int LockHeld;
static int LockFaults;
static ULONG LockTakes;

static ULONG DeriveCalls;
static ULONG DeriveAnswer;          /* XHCI_HC_* */
static ULONG DeriveSetsWord;        /* written to the derived info's first word */
static const XHCI_HC_INFO *DeriveDest;
static ULONG EqualBWord;            /* the second decode's first word when compared */
static const XHCI_HC_INFO *EqualA;
static const XHCI_HC_INFO *EqualB;
static ULONG EqualCalls;
static ULONG EqualAnswer;

static ULONG Notes;
static ULONG NotesUnlocked;
static const char *NoteLabel;
static ULONG NoteValue;

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    if (LockHeld) {
        LockFaults++;
    }
    LockHeld = 1;
    LockTakes++;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    if (!LockHeld) {
        LockFaults++;
    }
    LockHeld = 0;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    if (!LockHeld) {
        NotesUnlocked++;
    }
    Notes++;
    NoteLabel = label;
    NoteValue = value;
}

ULONG XhciDeriveControllerInfo(PXHCI_EXTENSION ext, PXHCI_HC_INFO info)
{
    (void)ext;
    DeriveCalls++;
    DeriveDest = info;
    memset(info, 0, sizeof(*info));
    *(PULONG)info = DeriveSetsWord;
    return DeriveAnswer;
}

ULONG XhciHcInfoEqual(const XHCI_HC_INFO *a, const XHCI_HC_INFO *b)
{
    EqualCalls++;
    EqualA = a;
    EqualB = b;
    EqualBWord = *(const ULONG *)b;
    return EqualAnswer;
}

static void reset(void)
{
    memset(&Ext, 0, sizeof(Ext));
    LockHeld = 0;
    LockFaults = 0;
    LockTakes = 0;
    DeriveCalls = 0;
    DeriveAnswer = XHCI_HC_OK;
    DeriveSetsWord = 0;
    DeriveDest = NULL;
    EqualBWord = 0;
    EqualCalls = 0;
    EqualA = EqualB = NULL;
    EqualAnswer = 1;
    Notes = NotesUnlocked = 0;
    NoteLabel = "";
    NoteValue = 0;
}

/* ---- The cases ------------------------------------------------------ */

static void caseReval(void)
{
    ULONG before;

    Case = "the capability guard's revalidation";
    reset();
    Ext.HcInfoStatus = XHCI_HC_OK;
    CHECK(hcdRetryRevalLocked(&Ext) == XHCI_RETRY_REVAL_NOT_NEEDED, "guard not set: not needed");
    CHECK(DeriveCalls == 0 && EqualCalls == 0, "nothing derived or compared");

    reset();
    Ext.HcInfoStatus = XHCI_HC_BAD_RTSOFF;
    *(PULONG)&Ext.HcInfo = 0x12345678UL;
    before = *(PULONG)&Ext.HcInfo;
    DeriveAnswer = XHCI_HC_OK;
    DeriveSetsWord = 0x9ABCDEF0UL;
    EqualAnswer = 1;
    CHECK(hcdRetryRevalLocked(&Ext) == XHCI_RETRY_REVAL_EQUAL, "derived and equal");
    CHECK(EqualB == DeriveDest && EqualBWord == 0x9ABCDEF0UL, "compared with what was derived");
    CHECK(DeriveCalls == 1 && EqualCalls == 1, "one derivation, one comparison");
    CHECK(EqualA == &Ext.HcInfo, "compared with the lifetime's decode first");
    CHECK(EqualB != NULL && EqualB != &Ext.HcInfo, "and with the new derivation, a copy of its own");

    reset();
    Ext.HcInfoStatus = XHCI_HC_BAD_RTSOFF;
    EqualAnswer = 0;
    CHECK(hcdRetryRevalLocked(&Ext) == XHCI_RETRY_REVAL_DIFFERENT, "derived and different");
    CHECK(EqualCalls == 1, "compared");

    reset();
    Ext.HcInfoStatus = XHCI_HC_BAD_RTSOFF;
    DeriveAnswer = XHCI_HC_BAD_VERSION;
    EqualAnswer = 1;
    CHECK(hcdRetryRevalLocked(&Ext) == XHCI_RETRY_REVAL_FAILED, "derivation failed");
    CHECK(EqualCalls == 0, "nothing compared after a failed derivation");

    reset();
    Ext.HcInfoStatus = XHCI_HC_BAD_RTSOFF;
    *(PULONG)&Ext.HcInfo = 0x12345678UL;
    DeriveSetsWord = 0x9ABCDEF0UL;
    before = *(PULONG)&Ext.HcInfo;
    (void)hcdRetryRevalLocked(&Ext);
    CHECK(*(PULONG)&Ext.HcInfo == before, "the lifetime's decode not written");
    CHECK(Ext.HcInfoStatus == XHCI_HC_BAD_RTSOFF, "nor its status");
    CHECK(LockTakes == 0 && LockFaults == 0, "no lock of its own");
}

static void caseBurst(void)
{
    ULONG i;

    Case = "the burst";
    reset();
    Ext.Retry.Burst = 1;
    Ext.Retry.Leave = 1;
    CHECK(HcdRetryDefersLocked(&Ext) == 1, "a burst and a leave: deferred");
    Ext.Retry.Leave = 0;
    CHECK(HcdRetryDefersLocked(&Ext) == 0, "no leave: not deferred");
    Ext.Retry.Burst = 0;
    Ext.Retry.Leave = 1;
    CHECK(HcdRetryDefersLocked(&Ext) == 0, "a leave and no burst: not deferred");
    CHECK(LockTakes == 0, "no lock taken");

    reset();
    Ext.Retry.Burst = 1;
    HcdRetryAttemptLocked(&Ext);
    HcdRetryAttemptLocked(&Ext);
    CHECK(Ext.Retry.BurstAttempts == 2, "attempts counted in a burst, one each");
    Ext.Retry.Burst = 0;
    HcdRetryAttemptLocked(&Ext);
    CHECK(Ext.Retry.BurstAttempts == 2, "not counted outside one");
    Ext.Retry.Burst = 1;
    Ext.Retry.BurstAttempts = 0xFFFFFFFFUL;
    HcdRetryAttemptLocked(&Ext);
    CHECK(Ext.Retry.BurstAttempts == 0xFFFFFFFFUL, "saturating");
    for (i = 0; i < 1; i++) {
        CHECK(LockTakes == 0 && LockFaults == 0, "no lock taken");
    }
}

static void caseStop(void)
{
    Case = "the lifetime's end";
    reset();
    Ext.Retry.Burst = 1;
    Ext.Retry.BurstAttempts = 0x12345UL;
    HcdRetryStop(&Ext);
    CHECK(Ext.Retry.Burst == 0, "the burst ended");
    CHECK(Ext.Retry.LastBurstOutcome == XHCI_RETRY_BURST_ENDED, "its outcome ended");
    CHECK(Ext.Retry.LastBurstAttempts == 0x12345UL, "its attempts kept as the last burst's");
    CHECK(Notes == 1 && strcmp(NoteLabel, "ctrl.retry.burst") == 0, "noted once");
    CHECK(NoteValue == ((XHCI_RETRY_BURST_ENDED << 16) | 0x2345UL),
          "the outcome in 31:16, the attempts' low half in 15:0");
    CHECK(NotesUnlocked == 0, "noted with the lock held");
    CHECK(LockTakes == 1 && LockHeld == 0 && LockFaults == 0, "the lock taken once and let go");

    reset();
    HcdRetryStop(&Ext);
    CHECK(Notes == 0, "no burst: no note");
    CHECK(Ext.Retry.LastBurstOutcome == 0 && Ext.Retry.LastBurstAttempts == 0, "nothing recorded");
    CHECK(LockTakes == 1 && LockHeld == 0 && LockFaults == 0, "the lock taken once and let go");
}

static void leave(ULONG path, ULONG phase, ULONG outcome, ULONG before, ULONG after,
                  const char *what)
{
    ULONG gen;

    Ext.Retry.Leave = before;
    gen = Ext.Retry.LeaveGen;
    LockTakes = 0;
    HcdRetryLeave(&Ext, path, phase, outcome);
    CHECK(Ext.Retry.Leave == after, what);
    CHECK(Ext.Retry.LeaveGen == gen + 1, "the generation advanced by one");
    CHECK(LockTakes == 1 && LockHeld == 0 && LockFaults == 0, "the lock taken once and let go");
}

static void caseLeave(void)
{
    Case = "the leave flag's writes";
    reset();
    leave(XHCI_RETRY_PNP_QUERY_STOP, XHCI_RETRY_PHASE_ENTRY, XHCI_RETRY_OUT_OK, 0, 1,
          "a query-stop's entry sets it");
    leave(XHCI_RETRY_PNP_QUERY_STOP, XHCI_RETRY_PHASE_OUTCOME, XHCI_RETRY_OUT_OK, 1, 1,
          "a query-stop passed keeps it");
    leave(XHCI_RETRY_PNP_QUERY_STOP, XHCI_RETRY_PHASE_OUTCOME, XHCI_RETRY_OUT_REFUSED_BELOW, 1, 0,
          "a query-stop refused clears it");
    leave(XHCI_RETRY_PNP_CANCEL_STOP, XHCI_RETRY_PHASE_OUTCOME, XHCI_RETRY_OUT_OK, 1, 0,
          "a cancel-stop's outcome clears it");
    leave(XHCI_RETRY_PNP_CANCEL_STOP, XHCI_RETRY_PHASE_ENTRY, XHCI_RETRY_OUT_OK, 1, 1,
          "a cancel-stop's entry does not");
    leave(XHCI_RETRY_PNP_STOP, XHCI_RETRY_PHASE_ENTRY, XHCI_RETRY_OUT_OK, 0, 1,
          "a stop sets it");
    leave(XHCI_RETRY_PNP_REMOVE, XHCI_RETRY_PHASE_OUTCOME, XHCI_RETRY_OUT_OK, 0, 1,
          "a removal sets it and keeps it");
    leave(XHCI_RETRY_PNP_NEW_LIFETIME, XHCI_RETRY_PHASE_ENTRY, XHCI_RETRY_OUT_OK, 1, 0,
          "a new lifetime clears it");
    leave(99, XHCI_RETRY_PHASE_ENTRY, XHCI_RETRY_OUT_OK, 1, 1, "an unknown path leaves it, the generation moves");
    CHECK(Ext.Retry.LeaveGen == 9, "nine writes, nine generations");
}

static void casePower(void)
{
    Case = "a suspend and a resume";
    reset();
    Ext.Retry.CleanArmed = 1;
    Ext.Retry.ResumeFailed = 1;
    HcdRetryPowerLocked(&Ext, 1);
    CHECK(Ext.Retry.CleanArmed == 0, "the clean run broken by a suspend");
    CHECK(Ext.Retry.ResumeFailed == 0, "a latched resume's mark cleared by a suspend");

    Ext.Retry.CleanArmed = 1;
    Ext.Retry.ResumeFailed = 1;
    HcdRetryPowerLocked(&Ext, 0);
    CHECK(Ext.Retry.CleanArmed == 0, "the clean run broken by a resume");
    CHECK(Ext.Retry.ResumeFailed == 1, "the mark kept by a resume");
    CHECK(LockTakes == 0 && LockFaults == 0, "no lock of its own");
}

static void caseRelease(void)
{
    Case = "the proved invalidation";
    reset();
    Ext.Retry.ReleaseState = 0x15;
    Ext.Retry.Burst = 1;
    HcdRetryReleaseProved(&Ext);
    CHECK(Ext.Retry.ReleaseProved == 1, "the word set");
    CHECK(Ext.Retry.ReleaseState == 0x15 && Ext.Retry.Burst == 1, "nothing else changed");
    CHECK(LockTakes == 1 && LockHeld == 0 && LockFaults == 0, "the lock taken once and let go");
}

static void caseLockedEntries(void)
{
    Case = "the ...Locked entries under a lock held";
    reset();
    LockHeld = 1;
    Ext.HcInfoStatus = XHCI_HC_BAD_RTSOFF;
    (void)hcdRetryRevalLocked(&Ext);
    (void)HcdRetryDefersLocked(&Ext);
    HcdRetryAttemptLocked(&Ext);
    HcdRetryPowerLocked(&Ext, 1);
    HcdRetryPowerLocked(&Ext, 0);
    CHECK(LockFaults == 0 && LockTakes == 0 && LockHeld == 1,
          "none takes the lock the caller holds");
}

int main(void)
{
    caseReval();
    caseBurst();
    caseStop();
    caseLeave();
    casePower();
    caseRelease();
    caseLockedEntries();
    printf("test_xhci_retryctl: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails ? 1 : 0;
}
