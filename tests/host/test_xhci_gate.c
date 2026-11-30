/*
 * test_xhci_gate.c - the stop's entry and the power gate on a model of the
 * WDM host's thread and gate (design record 0039, sections 3.2 and 10):
 * every interleaving of three actors, explored to the end, on the build
 * host.
 *
 *   the work thread  has committed to a pass: it waits for the gate, holds
 *                    it across the pre-pass and the pass, lets it go, and
 *                    leaves when the cancel word is set, else passes again;
 *   a power request  waits for the gate, reads ControllerStarted under it
 *                    (rdcu_hcd_power.c) and touches the hardware only when
 *                    it reads started;
 *   the stop         in its order: the cancel word set, the thread joined,
 *                    the gate entered, the halt, ControllerStarted cleared
 *                    at RDCU_STEP_HALTED, the gate let go.
 *
 * The stop's order as built must end in every interleaving, and no power
 * request may find the controller started after its halt. Two altered
 * orders are explored as well and each must be caught: the gate taken
 * before the join (a wait that never ends: the thread waits for the gate
 * the stop holds while the stop waits for the thread), and
 * ControllerStarted cleared after the gate is let go (a power request that
 * got the gate between finds a halted controller started).
 *
 * A second model: the WDM host's gate between its completion passes and
 * its kept notices (rdc-usb-windows's rdcu_hcd_io.c; its own comment
 * below). Two altered gates are explored as well and each must be caught:
 * owed passes never made (a request left unserved), and a nested entry
 * that waits while a tell is owed (the wait that never ends: the entry
 * waits for a tell that waits for the slot the entry's own pass holds).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

static int Fails;

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); Fails++; } } while (0)

/* The stop's steps. */
#define S_CANCEL    1
#define S_JOIN      2
#define S_GATE      3
#define S_HALT      4
#define S_UNSTART   5
#define S_UNGATE    6
#define S_STEPS     6

#define GATE_FREE   0
#define GATE_WORK   1
#define GATE_POWER  2
#define GATE_STOP   3

#define WORK_PASSES 2

typedef struct Model {
    int Gate;
    int Cancel;
    int Started;
    int Halted;
    int WorkPc;         /* 0 wants the gate, 1 holds it, 2 left */
    int WorkPasses;
    int PowerPc;        /* 0 wants the gate, 1 holds it, 2 done */
    int StopPc;         /* index into the stop's order; S_STEPS done */
    int Touched;        /* a power request touched a halted controller */
} MODEL;

static const int *Order;
static long Paths, Deadlocks, Violations, Unbounded;

/* One step of an actor, when it can make one; 0 when it is blocked or
 * done. */
static int stepWork(MODEL *m)
{
    switch (m->WorkPc) {
    case 0:
        if (m->Gate != GATE_FREE)
            return 0;
        m->Gate = GATE_WORK;
        m->WorkPc = 1;
        return 1;
    case 1:
        /* the pass, run to idle when the cancel word is set; the gate let
         * go at its end */
        m->Gate = GATE_FREE;
        m->WorkPasses++;
        m->WorkPc = (m->Cancel || m->WorkPasses >= WORK_PASSES) ? 2 : 0;
        return 1;
    default:
        return 0;
    }
}

static int stepPower(MODEL *m)
{
    switch (m->PowerPc) {
    case 0:
        if (m->Gate != GATE_FREE)
            return 0;
        m->Gate = GATE_POWER;
        m->PowerPc = 1;
        return 1;
    case 1:
        if (m->Started && m->Halted)
            m->Touched = 1;
        m->Gate = GATE_FREE;
        m->PowerPc = 2;
        return 1;
    default:
        return 0;
    }
}

static int stepStop(MODEL *m)
{
    if (m->StopPc >= S_STEPS)
        return 0;
    switch (Order[m->StopPc]) {
    case S_CANCEL:
        m->Cancel = 1;
        break;
    case S_JOIN:
        if (m->WorkPc != 2)
            return 0;
        break;
    case S_GATE:
        if (m->Gate != GATE_FREE)
            return 0;
        m->Gate = GATE_STOP;
        break;
    case S_HALT:
        m->Halted = 1;
        break;
    case S_UNSTART:
        m->Started = 0;
        break;
    case S_UNGATE:
        m->Gate = GATE_FREE;
        break;
    }
    m->StopPc++;
    return 1;
}

static void explore(const MODEL *at, int depth)
{
    MODEL n;
    int moved;

    if (depth > 64) {
        Unbounded++;
        return;
    }
    moved = 0;
    n = *at;
    if (stepWork(&n)) {
        moved = 1;
        explore(&n, depth + 1);
    }
    n = *at;
    if (stepPower(&n)) {
        moved = 1;
        explore(&n, depth + 1);
    }
    n = *at;
    if (stepStop(&n)) {
        moved = 1;
        explore(&n, depth + 1);
    }
    if (moved)
        return;
    Paths++;
    if (at->Touched)
        Violations++;
    if (at->WorkPc != 2 || at->PowerPc != 2 || at->StopPc != S_STEPS)
        Deadlocks++;
}

static void run(const int *order)
{
    MODEL m;

    memset(&m, 0, sizeof(m));
    m.Started = 1;
    Order = order;
    Paths = Deadlocks = Violations = Unbounded = 0;
    explore(&m, 0);
}

/* As built (rdc-usb-windows's hcdStopBody with the core's stop and its
 * halted step). */
static const int AsBuilt[S_STEPS] = { S_CANCEL, S_JOIN, S_GATE, S_HALT, S_UNSTART, S_UNGATE };
/* Altered: the gate taken before the join. */
static const int GateFirst[S_STEPS] = { S_CANCEL, S_GATE, S_JOIN, S_HALT, S_UNSTART, S_UNGATE };
/* Altered: ControllerStarted cleared after the gate is let go. */
static const int LateUnstart[S_STEPS] = { S_CANCEL, S_JOIN, S_GATE, S_HALT, S_UNGATE, S_UNSTART };

/* ---- The completion passes and the tell ----------------------------- */

/*
 * The gate of rdc-usb-windows's rdcu_hcd_io.c: completion passes share it
 * (Gate counting them), a tell or the kept queue's end holds it alone
 * (Gate -1). A tell is owed when it finds a pass in; while a tell is owed
 * or runs, an entry is owed instead (Pend counting the requests so owed)
 * and never waits; whoever gives the gate back, or leaves it last, makes an
 * owed tell and then each owed pass. Every step below is one atomic step
 * under the gate's lock, or one stretch of work outside it.
 *
 * The actors: two contexts at DISPATCH_LEVEL making passes; one at
 * PASSIVE_LEVEL whose pass launches a request and so enters again, nested,
 * from inside its own slot (hcdGo's completion pass); a DPC asking a tell,
 * at any step; the release making the kept queue's end. An owed
 * pass is made in steps too, and launches a request of its own, entering
 * again from inside its slot. Every interleaving is explored. At each end:
 * every actor finished (no wait that never ends), every owed request
 * served by exactly one owed pass, the end made.
 *
 * What the model shows is that no wait never ends and no owed pass is lost
 * or made twice. It does not bound how long a completion waits behind
 * tells asked one after another without end: each tell defers the passes
 * that meet it. Tells come only from transfers the core holds, at a stop or
 * a containment, once per such transfer, so they are few and finite.
 */

#define K_ACTORS    5
#define K_SCRIPT    8

#define OP_END      0
#define OP_ENTER    1   /* an entry: let in, or owed */
#define OP_WORK     2   /* the pass's work, when let in */
#define OP_LEAVE    3   /* let out, when let in */
#define OP_ASK      4   /* a tell asked */
#define OP_XWAIT    5   /* the end: waits for the gate free, then holds it */
#define OP_XWORK    6   /* the end's work */
#define OP_XGIVE    7   /* the end gives the gate back */

/* the drain after a give or a last leave */
#define D_NONE      0
#define D_CHECK     1
#define D_TELL      2   /* holding the gate alone for a tell */
#define D_PASS      3   /* in for an owed pass: its work */
#define D_PNEST     4   /* the owed pass launches a request and enters again */
#define D_PDONE     5   /* the owed pass let out */

typedef struct Kactor {
    int Pc;
    int Depth;              /* entries let in and not yet out */
    int In[2];              /* each entry let in, by depth */
    int Drain;
    int Serving;            /* requests the owed pass in hand serves */
    int NestIn;             /* the owed pass's nested entry let in */
} KACTOR;

typedef struct Kmodel {
    int Gate;
    int TellOwed;
    int TellDone;
    int EndDone;
    int Pend;               /* requests owed, not yet taken by a pass */
    int Requests;           /* requests ever owed */
    int Served;             /* requests served by an owed pass */
    int ServedTwice;
    KACTOR A[K_ACTORS];
} KMODEL;

static const int Scripts[K_ACTORS][K_SCRIPT] = {
    { OP_ENTER, OP_WORK, OP_LEAVE, OP_ENTER, OP_WORK, OP_LEAVE, OP_END },     /* DISPATCH */
    { OP_ENTER, OP_WORK, OP_LEAVE, OP_END },                                  /* DISPATCH */
    { OP_ENTER, OP_ENTER, OP_WORK, OP_LEAVE, OP_LEAVE, OP_END },              /* PASSIVE, nested */
    { OP_ASK, OP_END },                                                       /* the DPC's tell */
    { OP_XWAIT, OP_XWORK, OP_XGIVE, OP_END }                                  /* the end */
};

/* The states already explored, by two hashes of the state's bytes: the
 * interleavings meet in the same states, which are explored once. */
#define K_SEEN      (1UL << 20)
static unsigned long KSeenA[K_SEEN];
static unsigned long KSeenB[K_SEEN];
static unsigned long KSeenCount;

static int kSeen(const KMODEL *m)
{
    const unsigned char *p = (const unsigned char *)m;
    unsigned long a = 2166136261UL, b = 5381UL, i, k;

    for (i = 0; i < sizeof(*m); i++) {
        a = (a ^ p[i]) * 16777619UL;
        b = b * 33UL + p[i];
    }
    a |= 1UL;
    if (KSeenCount >= K_SEEN - K_SEEN / 4)
        return 0;   /* full: explored again rather than lost */
    for (k = a & (K_SEEN - 1); KSeenA[k] != 0; k = (k + 1) & (K_SEEN - 1)) {
        if (KSeenA[k] == a && KSeenB[k] == b)
            return 1;
    }
    KSeenA[k] = a;
    KSeenB[k] = b;
    KSeenCount++;
    return 0;
}

static int NoDrain;         /* altered: owed passes never made */
static int NestedWaits;     /* altered: a PASSIVE entry waits while a tell is owed */
static long KPaths, KDeadlocks, KUnserved, KUnbounded;

/* One step of the drain an actor is in; 0 when it has nothing to do. */
static int kDrain(KMODEL *m, KACTOR *c)
{
    switch (c->Drain) {
    case D_CHECK:
        if (m->TellOwed && m->Gate == 0) {
            m->Gate = -1;
            m->TellOwed = 0;
            c->Drain = D_TELL;
        } else if (!NoDrain && m->Pend > 0 && m->Gate >= 0 && !m->TellOwed) {
            m->Gate++;
            c->Serving = m->Pend;
            m->Pend = 0;
            c->Drain = D_PASS;
        } else {
            c->Drain = D_NONE;
        }
        return 1;
    case D_TELL:
        m->TellDone = 1;
        m->Gate = 0;
        c->Drain = D_CHECK;
        return 1;
    case D_PASS:
        /* the owed pass's work launches a request: an entry from inside its
         * own slot, let in or owed as any entry, never waiting unless
         * altered */
        if (m->Gate >= 0 && !m->TellOwed) {
            m->Gate++;
            c->NestIn = 1;
        } else if (NestedWaits) {
            return 0;       /* waits */
        } else {
            m->Pend++;
            m->Requests++;
            c->NestIn = 0;
        }
        c->Drain = D_PNEST;
        return 1;
    case D_PNEST:
        if (c->NestIn) {
            m->Gate--;      /* the slot around it is still held */
            c->NestIn = 0;
        }
        c->Drain = D_PDONE;
        return 1;
    case D_PDONE:
        m->Served += c->Serving;
        c->Serving = 0;
        m->Gate--;
        c->Drain = D_CHECK;
        return 1;
    default:
        return 0;
    }
}

static int kStep(KMODEL *m, int i)
{
    KACTOR *c = &m->A[i];
    int op;

    if (c->Drain != D_NONE)
        return kDrain(m, c);
    op = Scripts[i][c->Pc];
    switch (op) {
    case OP_END:
        return 0;
    case OP_ENTER:
        if (m->Gate >= 0 && !m->TellOwed) {
            m->Gate++;
            c->In[c->Depth] = 1;
        } else if (NestedWaits && i == 2) {
            return 0;       /* waits */
        } else {
            m->Pend++;
            m->Requests++;
            c->In[c->Depth] = 0;
        }
        c->Depth++;
        break;
    case OP_WORK:
        break;
    case OP_LEAVE:
        c->Depth--;
        if (c->In[c->Depth]) {
            m->Gate--;
            if (m->Gate == 0)
                c->Drain = D_CHECK;
        }
        break;
    case OP_ASK:
        m->TellOwed = 1;
        if (m->Gate == 0)
            c->Drain = D_CHECK;
        break;
    case OP_XWAIT:
        if (m->Gate != 0)
            return 0;
        m->Gate = -1;
        m->TellOwed = 0;    /* the end tells what is queued */
        break;
    case OP_XWORK:
        m->EndDone = 1;
        break;
    case OP_XGIVE:
        m->Gate = 0;
        c->Drain = D_CHECK;
        break;
    }
    c->Pc++;
    return 1;
}

static void kExplore(const KMODEL *at, int depth)
{
    KMODEL n;
    int moved = 0, i, done;

    if (depth > 120) {
        KUnbounded++;
        return;
    }
    if (kSeen(at))
        return;
    for (i = 0; i < K_ACTORS; i++) {
        n = *at;
        if (kStep(&n, i)) {
            moved = 1;
            kExplore(&n, depth + 1);
        }
    }
    if (moved)
        return;
    KPaths++;
    done = 1;
    for (i = 0; i < K_ACTORS; i++)
        if (Scripts[i][at->A[i].Pc] != OP_END || at->A[i].Drain != D_NONE)
            done = 0;
    if (!done)
        KDeadlocks++;
    if (at->Pend != 0 || at->Served != at->Requests || !at->EndDone)
        KUnserved++;
}

static void kRun(int noDrain, int nestedWaits)
{
    KMODEL m;

    memset(&m, 0, sizeof(m));
    memset(KSeenA, 0, sizeof(KSeenA));
    memset(KSeenB, 0, sizeof(KSeenB));
    KSeenCount = 0;
    NoDrain = noDrain;
    NestedWaits = nestedWaits;
    KPaths = KDeadlocks = KUnserved = KUnbounded = 0;
    kExplore(&m, 0);
    printf("  (%lu states, %ld past the bound)\n", KSeenCount, KUnbounded);
}

int main(void)
{
    run(AsBuilt);
    printf("as built: %ld interleavings, %ld waits never ending, %ld started after the halt\n",
           Paths, Deadlocks, Violations);
    CHECK(Paths > 0 && Unbounded == 0, "as built: every interleaving explored to its end");
    CHECK(Deadlocks == 0, "as built: the stop and the thread both finish in every interleaving");
    CHECK(Violations == 0, "as built: no power request finds a halted controller started");

    run(GateFirst);
    printf("the gate before the join: %ld interleavings, %ld waits never ending\n", Paths, Deadlocks);
    CHECK(Unbounded == 0, "the gate before the join: explored to its end");
    CHECK(Deadlocks > 0, "the gate before the join: the wait that never ends caught");

    run(LateUnstart);
    printf("ControllerStarted after the gate: %ld interleavings, %ld started after the halt\n",
           Paths, Violations);
    CHECK(Unbounded == 0, "ControllerStarted after the gate: explored to its end");
    CHECK(Violations > 0, "ControllerStarted after the gate: a power request finding it started caught");

    kRun(0, 0);
    printf("passes, tells and the end, as built: %ld end states, %ld never ending, %ld leaving an owed pass unmade\n",
           KPaths, KDeadlocks, KUnserved);
    CHECK(KPaths > 0 && KUnbounded == 0, "passes and the tell: every interleaving explored to its end");
    CHECK(KDeadlocks == 0, "passes and the tell: no wait that never ends, the nested entry included");
    CHECK(KUnserved == 0, "passes and the tell: every owed request served once, the end made");

    kRun(1, 0);
    printf("owed passes never made: %ld end states, %ld leaving an owed pass unmade\n", KPaths, KUnserved);
    CHECK(KUnbounded == 0, "owed passes never made: explored to its end");
    CHECK(KUnserved > 0, "owed passes never made: caught");

    kRun(0, 1);
    printf("a nested entry that waits: %ld end states, %ld never ending\n", KPaths, KDeadlocks);
    CHECK(KUnbounded == 0, "a nested entry that waits: explored to its end");
    CHECK(KDeadlocks > 0, "a nested entry that waits: the wait that never ends caught");

    printf("test_xhci_gate: %d failure(s)\n", Fails);
    return Fails ? 1 : 0;
}
