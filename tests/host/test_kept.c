/*
 * test_kept.c - host test of the kept transfers of a core on the host
 * contract (src/common/rdcukept.c; design record 0038, sections 3, 4 and
 * 7), on the fake host of the contract (fakehost.c), which records each
 * notice in its order with the transfer, its Status and Actual, the
 * place of RdcuSvcKeptDone among them and the deferred runs asked, and
 * checks every service against the context and the locks the contract
 * allows it in. Each case states the context it calls the code in: a
 * hold in work or deferred context with the controller lock taken
 * through the fake, RdcuKeptTell in deferred, RdcuKeptEnd and
 * RdcuKeptReset in work. Every case ends with no violation recorded and
 * the controller lock not held.
 *
 * - nothing held: no notice, RdcuSvcKeptDone once, a second end silent;
 * - three held, from work and deferred context: a deferred run asked
 *   once, at the first hold; told once each, in the order held, never
 *   with the lock held, each link cleared, each Status RDCU_E_KEPT and
 *   Actual 0 as the notice reads them;
 * - a tell with nothing queued: no notice;
 * - holds between tells: each told by the next tell, once;
 * - a hold made while a notice runs, as another processor's deferred run
 *   would make it: told by the next tell, or by the end before
 *   RdcuSvcKeptDone;
 * - a hold after the end: refused, counted, not told, no second
 *   RdcuSvcKeptDone;
 * - a reset and a second start: its own RdcuSvcKeptDone;
 * - a run of notices that does not end stops the test as a failure.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/common/rdcukept.h"
#include "fakehost.h"

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static struct RdcuHost Host;

/* Whether the controller lock was held at each notice, as the hook saw it. */
static int ToldLocked[FH_KEPT_MAX];

/* A hold to make from inside the next notice, as another context would. */
static RDCU_KEPT *HoldInNotice;
static RDCU_XFER *HoldInNoticeX;
static RDCU_BOOL HoldInNoticeResult;

/* The fake's hook, run by RdcuSvcXferKept after it has recorded the
   notice. */
static void OnNotice(RDCU_HOST *host, RDCU_XFER *xfer, void *context)
{
    int n = host->KeptCount - 1;
    (void)xfer;
    (void)context;
    if (n >= 0 && n < FH_KEPT_MAX)
        ToldLocked[n] = FhCtlHeld();
    if (host->KeptCount > 4 * FH_KEPT_MAX) {
        /* A transfer told again and again: stop rather than run on. */
        printf("FAIL %s: notices run away (line %d)\n", Case, __LINE__);
        exit(1);
    }
    if (HoldInNotice != (RDCU_KEPT *)RDCU_NULL) {
        RDCU_KEPT *k = HoldInNotice;
        RDCU_TOKEN t;
        int saved = FhContext();
        HoldInNotice = (RDCU_KEPT *)RDCU_NULL;
        /* Another processor's deferred run. */
        FhSetContext(FH_CTX_DEFERRED);
        t = RdcuSvcCtlLock(host);
        HoldInNoticeResult = RdcuKeptHold(k, host, HoldInNoticeX);
        RdcuSvcCtlUnlock(host, t);
        FhSetContext(saved);
    }
}

static void Fresh(const char *name)
{
    Case = name;
    FhReset();
    FhHostInit(&Host);
    Host.KeptHook = OnNotice;
    memset(ToldLocked, 0, sizeof(ToldLocked));
    HoldInNotice = (RDCU_KEPT *)RDCU_NULL;
    HoldInNoticeX = (RDCU_XFER *)RDCU_NULL;
    HoldInNoticeResult = RDCU_FALSE;
    FhSetContext(FH_CTX_WORK);
}

static void NewXfer(RDCU_XFER *x, RDCU_UPTR context)
{
    memset(x, 0, sizeof(*x));
    x->Context = (void *)context;
    x->Status = RDCU_OK;
    x->Actual = 100;
    x->Core[RDCU_KEPT_LINK] = 0xDEAD;   /* the core's earlier use of the word */
}

/* A hold in context ctx, the controller lock taken around it. */
static RDCU_BOOL HoldIn(int ctx, RDCU_KEPT *k, RDCU_XFER *x)
{
    RDCU_TOKEN t;
    RDCU_BOOL r;
    int saved = FhContext();
    FhSetContext(ctx);
    t = RdcuSvcCtlLock(&Host);
    r = RdcuKeptHold(k, &Host, x);
    RdcuSvcCtlUnlock(&Host, t);
    FhSetContext(saved);
    return r;
}

static RDCU_BOOL Hold(RDCU_KEPT *k, RDCU_XFER *x)
{
    return HoldIn(FH_CTX_WORK, k, x);
}

/* RdcuKeptTell from a deferred run. */
static void Tell(RDCU_KEPT *k)
{
    FhSetContext(FH_CTX_DEFERRED);
    RdcuKeptTell(k, &Host);
    FhSetContext(FH_CTX_WORK);
}

/* RdcuKeptEnd from RdcuCtlRelease, in work context. */
static void End(RDCU_KEPT *k)
{
    FhSetContext(FH_CTX_WORK);
    RdcuKeptEnd(k, &Host);
}

/* The end of every case: no call the contract forbids, the lock let go. */
static void Clean(void)
{
    int svc, why;
    if (FhViolations() != 0 && FhViolationAt(0, &svc, &why))
        printf("   first violation: %s, %s\n", FhServiceName(svc), FhWhyName(why));
    CHECK(FhViolations() == 0, "a call the contract forbids (a notice or RdcuSvcKeptDone with the lock held among them)");
    CHECK(FhCtlHeld() == 0, "lock left held");
    FhSetContext(FH_CTX_NONE);
}

/* ---- The cases ------------------------------------------------------ */

static void CaseNothingHeld(void)
{
    RDCU_KEPT k;
    Fresh("nothing held");
    RdcuKeptReset(&k);
    End(&k);
    CHECK(Host.KeptCount == 0, "a notice with nothing held");
    CHECK(Host.KeptDoneCount == 1, "RdcuSvcKeptDone not made once");
    CHECK(FhViolations() == 0 && FhCtlHeld() == 0, "RdcuSvcKeptDone made with the lock held");
    CHECK(k.Ended == 1, "end not marked");
    End(&k);
    CHECK(Host.KeptDoneCount == 1, "a second end made RdcuSvcKeptDone again");
    CHECK(k.Held == 0 && k.Told == 0, "counts moved");
    Clean();
}

static void CaseThreeHeld(void)
{
    static const int ctx[3] = { FH_CTX_WORK, FH_CTX_DEFERRED, FH_CTX_WORK };
    RDCU_KEPT k;
    RDCU_XFER x[3];
    int i;
    Fresh("three held");
    RdcuKeptReset(&k);
    for (i = 0; i < 3; i++) {
        NewXfer(&x[i], (RDCU_UPTR)(0x100 + i));
        CHECK(HoldIn(ctx[i], &k, &x[i]) == RDCU_TRUE, "hold refused");
        CHECK(Host.Kicks == 1, "a deferred run not asked once, at the first hold");
        CHECK(x[i].Status == RDCU_E_KEPT, "Status not RDCU_E_KEPT at the hold");
        CHECK(x[i].Actual == 0, "Actual not 0 at the hold");
    }
    CHECK(Host.KeptCount == 0, "told at the hold, under the lock");
    CHECK(k.Held == 3, "held count");
    Tell(&k);
    CHECK(Host.KeptCount == 3, "not told three times");
    for (i = 0; i < 3 && i < Host.KeptCount; i++) {
        CHECK(Host.KeptXfer[i] == &x[i], "told out of the order held");
        CHECK(ToldLocked[i] == 0, "told with the lock held");
        CHECK(Host.KeptContext[i] == (void *)(RDCU_UPTR)(0x100 + i), "Context changed");
        CHECK(x[i].Core[RDCU_KEPT_LINK] == 0, "link left set");
        CHECK(Host.KeptStatus[i] == RDCU_E_KEPT && Host.KeptActual[i] == 0, "status as the notice read it");
    }
    CHECK(k.Told == 3, "told count");
    Tell(&k);
    CHECK(Host.KeptCount == 3, "told again by a second tell");
    CHECK(Host.KeptDoneCount == 0, "RdcuSvcKeptDone before the end");
    End(&k);
    CHECK(Host.KeptCount == 3, "told again by the end");
    CHECK(Host.KeptDoneCount == 1 && Host.KeptDoneAt == 3, "RdcuSvcKeptDone not once after the last notice");
    Clean();
}

static void CaseEmptyTell(void)
{
    RDCU_KEPT k;
    Fresh("empty tell");
    RdcuKeptReset(&k);
    Tell(&k);
    CHECK(Host.KeptCount == 0 && Host.KeptDoneCount == 0, "a call with nothing queued");
    Clean();
}

static void CaseBetweenTells(void)
{
    RDCU_KEPT k;
    RDCU_XFER a, b, c;
    Fresh("holds between tells");
    RdcuKeptReset(&k);
    NewXfer(&a, 1);
    NewXfer(&b, 2);
    NewXfer(&c, 3);
    Hold(&k, &a);
    Tell(&k);
    CHECK(Host.KeptCount == 1 && Host.KeptXfer[0] == &a, "first tell");
    CHECK(Host.Kicks == 1, "first hold's deferred run");
    Hold(&k, &b);
    Hold(&k, &c);
    CHECK(Host.Kicks == 2, "a deferred run not asked again once the queue was emptied");
    Tell(&k);
    CHECK(Host.KeptCount == 3 && Host.KeptXfer[1] == &b && Host.KeptXfer[2] == &c, "second tell");
    End(&k);
    CHECK(Host.KeptCount == 3 && Host.KeptDoneCount == 1 && Host.KeptDoneAt == 3, "end");
    CHECK(k.Held == 3 && k.Told == 3, "counts");
    Clean();
}

static void CaseHoldDuringTell(void)
{
    RDCU_KEPT k;
    RDCU_XFER a, b;
    Fresh("a hold during a tell's notice");
    RdcuKeptReset(&k);
    NewXfer(&a, 1);
    NewXfer(&b, 2);
    Hold(&k, &a);
    HoldInNotice = &k;
    HoldInNoticeX = &b;
    Tell(&k);
    CHECK(HoldInNoticeResult == RDCU_TRUE, "the hold during the notice refused");
    CHECK(Host.KeptCount == 1 && Host.KeptXfer[0] == &a, "the first not told alone");
    Tell(&k);
    CHECK(Host.KeptCount == 2 && Host.KeptXfer[1] == &b, "the one held during the notice not told by the next tell");
    End(&k);
    CHECK(Host.KeptDoneCount == 1 && Host.KeptDoneAt == 2, "end");
    Clean();
}

static void CaseHoldDuringEnd(void)
{
    RDCU_KEPT k;
    RDCU_XFER a, b;
    Fresh("a hold during the end's notice");
    RdcuKeptReset(&k);
    NewXfer(&a, 1);
    NewXfer(&b, 2);
    Hold(&k, &a);
    HoldInNotice = &k;
    HoldInNoticeX = &b;
    End(&k);
    CHECK(HoldInNoticeResult == RDCU_TRUE, "the hold during the end's notice refused");
    CHECK(Host.KeptCount == 2 && Host.KeptXfer[0] == &a && Host.KeptXfer[1] == &b, "not both told");
    CHECK(Host.KeptDoneCount == 1, "RdcuSvcKeptDone not once");
    CHECK(Host.KeptDoneAt == 2, "RdcuSvcKeptDone before the last notice");
    CHECK(ToldLocked[0] == 0 && ToldLocked[1] == 0, "a notice with the lock held");
    Clean();
}

static void CaseHoldAfterEnd(void)
{
    RDCU_KEPT k;
    RDCU_XFER a;
    Fresh("a hold after the end");
    RdcuKeptReset(&k);
    End(&k);
    NewXfer(&a, 1);
    CHECK(Hold(&k, &a) == RDCU_FALSE, "a hold after the end accepted");
    CHECK(k.Refused == 1, "refusal not counted");
    CHECK(Host.Kicks == 0, "a refused hold asked a deferred run");
    CHECK(k.Held == 0, "refused hold counted held");
    Tell(&k);
    End(&k);
    CHECK(Host.KeptCount == 0, "a refused hold told");
    CHECK(Host.KeptDoneCount == 1, "a second RdcuSvcKeptDone");
    Clean();
}

static void CaseSecondStart(void)
{
    RDCU_KEPT k;
    RDCU_XFER a, b;
    Fresh("a second start");
    RdcuKeptReset(&k);
    NewXfer(&a, 1);
    Hold(&k, &a);
    End(&k);
    CHECK(Host.KeptCount == 1 && Host.KeptDoneCount == 1, "first start");
    RdcuKeptReset(&k);
    CHECK(k.Held == 0 && k.Told == 0 && k.Ended == 0 && k.Refused == 0, "reset");
    NewXfer(&b, 2);
    CHECK(Hold(&k, &b) == RDCU_TRUE, "hold of the second start refused");
    End(&k);
    CHECK(Host.KeptCount == 2 && Host.KeptXfer[1] == &b, "second start's transfer");
    CHECK(Host.KeptDoneCount == 2 && Host.KeptDoneAt == 2, "second start's RdcuSvcKeptDone");
    Clean();
}

int main(void)
{
    CaseNothingHeld();
    CaseThreeHeld();
    CaseEmptyTell();
    CaseBetweenTells();
    CaseHoldDuringTell();
    CaseHoldDuringEnd();
    CaseHoldAfterEnd();
    CaseSecondStart();
    FhReset();
    if (Fails) {
        printf("test_kept: %d of %d checks failed\n", Fails, Checks);
        return 1;
    }
    printf("test_kept: all %d checks passed\n", Checks);
    return 0;
}
