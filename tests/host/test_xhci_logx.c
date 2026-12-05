/*
 * test_xhci_logx.c - host test of the xHCI core's part of the log's export
 * (src/xhci/xhci_logx.c; design record 0060, section 5, step 2b; record
 * 0037, section 7), which it includes (XHCI_LOGX_SRC names an altered copy
 * in its place), with src/xhci/xhci_log.c's ring and the export's helpers
 * (src/common/usblogw.c). The controller lock is a stub that counts its
 * holds and fails a nested one.
 *
 * Every record appended is also kept by a model: the stream of every byte
 * appended this start, where each record starts, how many bytes are held
 * and whether the last bytes to leave the ring were drained or
 * overwritten. From it the model says which records the export must serve
 * whole, and with what flags; the part's answer is compared with it byte
 * for byte.
 *
 * - the ring filled to 16,382 bytes, one byte drained, three records
 *   appended; drains that end on and off a record's end;
 * - Untouched cleared by a drain and by a drop; a drain that takes
 *   nothing moves nothing; DroppedSinceDrain and a front back at DrainEnd
 *   by a lap; the front at 0 again after 2^32 bytes drained;
 * - the host's flush in 256-byte chunks with an export between two
 *   chunks: the oldest record taken as cut;
 * - a start between two looks: the state reset, the clears kept,
 *   RESTARTED for an old cursor;
 * - the ladder at each level; the counters word for word; the log state's
 *   41 words; the identity, its started word after a failed start and
 *   after a stop;
 * - a clear between two exports (CLEARED, Lost exact, Clears counted); a
 *   clear, a start, then an export (Clears kept, no clear live);
 * - every max for one state; a walk by cursors across many appends,
 *   drains and exports, every record read once or counted lost.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#if defined(XHCI_LOGX_SRC)
#include XHCI_LOGX_SRC
#else
#include "../../src/xhci/xhci_logx.c"
#endif

static ULONG SinkOn, SinkBytes, SinkCalls, ProbeCalls, Recurse, HostPositions, HostOrder, TimerCopies;
static PXHCI_CORE Flushing;
RDCU_U32 HcdLogEmit(struct _HCD_CONTROLLER *host, const RDCU_U8 *bytes, RDCU_U32 count);
void HcdLogHostWordsLocked(struct _HCD_CONTROLLER *host, struct _XHCI_LOG *log, RDCU_U32 position);

static int Fails;
static long Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- the lock ------------------------------------------------------------ */

static int Locked;
static int LockTakes;
static int LockNested;

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (VOID)ext;
    *oldIrql = 0;
    if (Locked) {
        LockNested++;
    }
    Locked = 1;
    LockTakes++;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (VOID)ext;
    (VOID)oldIrql;
    if (!Locked) {
        LockNested++;
    }
    Locked = 0;
}

/* Work-only fakes: expose accidental lock nesting and callbacks under locks. */
RDCU_U32 HcdLogEmit(struct _HCD_CONTROLLER *host, const RDCU_U8 *bytes, RDCU_U32 count)
{
    (void)host;
    CHECK(!Locked, "sink unlocked");
    if (bytes == NULL) {
        CHECK(count == 0, "valid probe");
        ProbeCalls++;
        if (Recurse) {
            XHCI_LOG_FLUSH_RESULT nested;
            Recurse = 0;
            nested = XhciLogFlushRun(Flushing, XHCI_LOG_REASON_STOP, 1);
            CHECK(nested.State == XHCI_LOG_RUN_BUSY, "recursive probe BUSY");
        }
        return SinkOn;
    }
    CHECK(count > 0 && count <= 256, "bounded chunk");
    SinkBytes += count; SinkCalls++;
    return count;
}
void HcdLogHostWordsLocked(struct _HCD_CONTROLLER *host, struct _XHCI_LOG *log, RDCU_U32 position)
{
    (void)host;
    CHECK(Locked, "host publication locked");
    CHECK(position >= 1 && position <= 6, "valid host position");
    CHECK(TimerCopies != 0, "timer copy precedes host publication");
    HostPositions |= 1UL << position;
    HostOrder = HostOrder * 8 + position;
    XhciLogAppend(log, "host.word", position, 1);
}
VOID XhciTimersPublish(PXHCI_TIMERS t, PULONG max, PULONG bins)
{
    (void)t; (void)max; (void)bins;
    CHECK(Locked, "timer copy inside controller");
    TimerCopies++;
}

/* ---- the core and the model ------------------------------------------------ */

static PXHCI_CORE Core;
static PXHCI_LOG Log;

#define STREAM_MAX  (4L * 1024L * 1024L)
#define RECS_MAX    80000L

static unsigned char *Stream;       /* every byte appended this start */
static ULONG Total;                 /* its length */
static ULONG RecStart[RECS_MAX];    /* each record's first byte */
static ULONG Recs;                  /* records appended this start */
static ULONG MUsed;                 /* bytes held */
static int LastLeave;               /* 0 nothing left, 1 drained, 2 overwritten */
static ULONG MClearAt;
static int MClearLive;

/* A start: the extension zeroed and a new epoch, as XhciCtlStartReset and
   XhciCommandInit leave it; the model empty. */
static void Start(ULONG epoch, ULONG level)
{
    memset(&Core->Hc, 0, sizeof(Core->Hc));
    Core->Hc.StartEpoch = epoch;
    Core->Hc.Flags = XHCI_EXT_FLAG_STARTED;
    (VOID)XhciLogApplySwitches(Log, level, 0);
    Total = 0;
    Recs = 0;
    MUsed = 0;
    LastLeave = 0;
    MClearLive = 0;
}

static void Append(const char *label, ULONG value)
{
    ULONG before = Log->Appends;
    ULONG n, i;
    char text[128];

    XhciLogAppend(Log, label, value, 1);
    CHECK(Log->Appends == before + 1, "appended");
    sprintf(text, "%s=%08lX\r\n", label, (unsigned long)value);
    n = (ULONG)strlen(text);
    if (Total + n > (ULONG)STREAM_MAX || Recs >= (ULONG)RECS_MAX) {
        printf("FAIL the model is full\n");
        exit(2);
    }
    RecStart[Recs++] = Total;
    for (i = 0; i < n; i++) {
        Stream[Total++] = (unsigned char)text[i];
    }
    MUsed += n;
    if (MUsed > XHCI_LOG_RING_BYTES) {
        MUsed = XHCI_LOG_RING_BYTES;
        LastLeave = 2;
    }
}

/* A record of len bytes in all (label, '=', eight digits, CR LF). */
static void AppendLen(ULONG len, ULONG seed)
{
    char label[100];
    ULONG i;

    for (i = 0; i + 11 < len; i++) {
        label[i] = (char)('a' + (seed + i) % 26);
    }
    label[i] = 0;
    Append(label, seed);
}

static ULONG Drain(ULONG cap)
{
    static UCHAR out[XHCI_LOG_RING_BYTES];
    XHCI_LOCK_WORD q;
    ULONG took, i, front = Total - MUsed;

    XhciControllerLockAcquire(&Core->Hc, &q);
    took = XhciLogxDrain(Core, out, cap);
    XhciControllerLockRelease(&Core->Hc, q);
    CHECK(took == (cap < MUsed ? cap : MUsed), "the drain takes what XhciLogDrain takes");
    for (i = 0; i < took; i++) {
        if (out[i] != Stream[front + i]) {
            CHECK(0, "the drain's bytes the oldest held");
            break;
        }
    }
    MUsed -= took;
    if (took != 0) {
        LastLeave = 1;
    }
    return took;
}

/* The record holding stream byte p. */
static ULONG RecOf(ULONG p)
{
    ULONG lo = 0, hi = Recs;

    while (hi - lo > 1) {
        ULONG mid = (lo + hi) / 2;
        if (RecStart[mid] <= p) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static ULONG RecEnd(ULONG r)
{
    return r + 1 < Recs ? RecStart[r + 1] : Total;
}

/* The model's first whole record held, and whether the oldest held bytes
   were a record's tail skipped (record 0037, section 3.3). */
static ULONG ModelFirst(int *cut)
{
    ULONG front = Total - MUsed, r;
    int begins;

    *cut = 0;
    if (MUsed == 0) {
        return Recs;
    }
    r = RecOf(front);
    if (LastLeave == 0 || LastLeave == 1) {
        begins = RecStart[r] == front;
    } else {
        begins = MUsed < XHCI_LOG_RING_BYTES && RecStart[r] == front;
    }
    if (begins) {
        return r;
    }
    *cut = 1;
    return r + 1;
}

/* ---- the part ------------------------------------------------------------- */

static unsigned char Img[40000];

static ULONG Rd(ULONG off)
{
    return (ULONG)Img[off] | ((ULONG)Img[off + 1] << 8) | ((ULONG)Img[off + 2] << 16) | ((ULONG)Img[off + 3] << 24);
}

/* Entry k's word w. */
static ULONG En(ULONG k, ULONG w)
{
    return Rd(48 * k + 4 * w);
}

static RDCU_PCI_ID Id;

static RDCU_LOG_PART Part(ULONG mode, int hasCur, ULONG curEpoch, ULONG curNext, ULONG max)
{
    RDCU_LOG_PART p;
    int takes = LockTakes;

    memset(&p, 0, sizeof(p));
    memset(Img, 0xCC, sizeof(Img));
    p.Mode = mode;
    p.Instance = 6;
    p.HasCursor = (RDCU_U32)hasCur;
    p.CurEpoch = curEpoch;
    p.CurNext = curNext;
    p.Image = Img;
    p.Max = max;
    p.EntryAt = 0;
    p.At = 192;
    CHECK(XhciLogxPart(Core, &Id, &p) == RDCU_OK, "the part answers");
    CHECK(LockTakes == takes + 1 && !Locked && LockNested == 0, "one hold of the controller lock");
    return p;
}

/* The notes' entry and bytes against the model: served from the cursor's
   record (or as the mode says) in a whole room. Returns the entry's Next. */
static ULONG CheckNotes(const RDCU_LOG_PART *p, ULONG mode, int hasCur, ULONG curEpoch, ULONG curNext, ULONG room)
{
    int cut;
    ULONG f = ModelFirst(&cut), r = Recs, start = f, lost = 0, flags = 0, n = 0, bytes = 0, i, k, off, d;

    if (cut) {
        flags |= RDCU_LOGS_CUT;
    }
    if (mode == RDCU_LOG_NEWEST) {
        k = r;
        while (k > f && bytes + (RecEnd(k - 1) - RecStart[k - 1]) <= room) {
            bytes += RecEnd(k - 1) - RecStart[k - 1];
            k--;
            n++;
        }
        start = k;
        if (k > f) {
            flags |= RDCU_LOGS_CUT_BY_MAX;
        }
    } else {
        if (hasCur) {
            if (curEpoch != Core->Hc.StartEpoch) {
                flags |= RDCU_LOGS_RESTARTED;
            } else {
                d = r - curNext;
                if (d <= r - f) {
                    start = curNext;
                } else if (d < 0x80000000UL) {
                    lost = f - curNext;
                    if (MClearLive && curNext < MClearAt) {
                        flags |= RDCU_LOGS_CLEARED;
                    }
                } else {
                    flags |= RDCU_LOGS_FUTURE;
                }
            }
        }
        k = start;
        while (k < r && bytes + (RecEnd(k) - RecStart[k]) <= room) {
            bytes += RecEnd(k) - RecStart[k];
            k++;
            n++;
        }
        if (k < r) {
            flags |= RDCU_LOGS_CUT_BY_MAX;
        }
    }
    if (Log->DebugViewEnabled) {
        flags |= RDCU_LOGS_EMITTED;
    }
    CHECK(En(3, RDCU_LOGE_KIND) == RDCU_LOG_KIND_XHCI_NOTES && En(3, RDCU_LOGE_INSTANCE) == 6, "the notes' entry");
    CHECK(En(3, RDCU_LOGE_FLAGS) == flags, "the notes' flags");
    CHECK(En(3, RDCU_LOGE_FIRST) == start && En(3, RDCU_LOGE_NEXT) == start + n, "First and Next");
    CHECK(En(3, RDCU_LOGE_UNITS) == n && En(3, RDCU_LOGE_BYTES) == bytes, "the records and bytes served");
    CHECK(En(3, RDCU_LOGE_LOST) == lost, "Lost");
    CHECK(En(3, RDCU_LOGE_EPOCH) == Core->Hc.StartEpoch, "the start epoch");
    off = En(3, RDCU_LOGE_OFFSET);
    if (bytes != 0) {
        CHECK(memcmp(Img + off, Stream + RecStart[start], bytes) == 0, "the records, byte for byte");
        for (i = bytes; i < ((bytes + 3) & ~3UL); i++) {
            CHECK(Img[off + i] == 0, "the padding zero");
        }
        CHECK(p->End == off + ((bytes + 3) & ~3UL), "the part's end past the padding");
    }
    return start + n;
}

/* An export of the whole state, its notes checked. */
static ULONG Look(ULONG mode, int hasCur, ULONG curEpoch, ULONG curNext)
{
    RDCU_LOG_PART p = Part(mode, hasCur, curEpoch, curNext, sizeof(Img));

    return CheckNotes(&p, mode, hasCur, curEpoch, curNext, (sizeof(Img) - 1864) & ~3UL);
}

/* ---- the cases -------------------------------------------------------------- */

static void Fresh(const char *name, ULONG level)
{
    Case = name;
    memset(Core, 0, sizeof(*Core));
    Start(7, level);
}

static void CaseFull(void)
{
    ULONG k;

    Fresh("the ring at 16,382 bytes", XHCI_LOG_VERBOSITY_RING);
    /* 16,382 bytes: 153 records of 107 and one of 11 (an empty label) */
    for (k = 0; k < 153; k++) {
        AppendLen(107, k);
    }
    AppendLen(11, 3);
    CHECK(Log->Used == 16382 && Log->BytesDropped == 0, "16,382 bytes held, none dropped");
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(Drain(1) == 1, "one byte drained");
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    AppendLen(20, 5);
    AppendLen(20, 6);
    AppendLen(20, 7);
    CHECK(Log->BytesDropped != 0, "the wrap overwrote");
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    Look(RDCU_LOG_NEWEST, 0, 0, 0);
}

static void CaseDrains(void)
{
    ULONG k;

    Fresh("drains on and off a record's end", XHCI_LOG_VERBOSITY_FULL);
    for (k = 0; k < 10; k++) {
        AppendLen(30, k);
    }
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(Core->Logx.Untouched == 1, "untouched: nothing has left");
    CHECK(Drain(0) == 0 && Core->Logx.Untouched == 1 && Core->Logx.Drained == 0, "a drain of 0 takes nothing");
    CHECK(Drain(30) == 30, "one record drained");
    CHECK(Core->Logx.Untouched == 0 && Core->Logx.Drained == 30 && Core->Logx.DrainEnd == 30 &&
          Core->Logx.LastByte == 10, "Untouched cleared by a drain, its end kept");
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(Drain(7) == 7, "into a record");
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(En(3, RDCU_LOGE_FLAGS) & RDCU_LOGS_CUT, "the tail skipped, CUT");
    CHECK(Drain(23) == 23, "to its end");
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK((En(3, RDCU_LOGE_FLAGS) & RDCU_LOGS_CUT) == 0, "a record's start again");
    while (Drain(1000) != 0) {
    }
    CHECK(Drain(64) == 0 && Core->Logx.Drained == 300 && Core->Logx.DrainEnd == 300, "an empty ring: nothing moves");
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(En(3, RDCU_LOGE_FIRST) == 10 && En(3, RDCU_LOGE_NEXT) == 10, "empty: First and Next at R");

    Fresh("Untouched cleared by a drop", XHCI_LOG_VERBOSITY_RING);
    for (k = 0; Log->BytesDropped == 0; k++) {
        AppendLen(40 + k % 50, k);
    }
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(Core->Logx.Untouched == 0 && Core->Logx.DroppedSinceDrain == 1 &&
          Core->Logx.DroppedSeen == Log->BytesDropped, "a look saw the drop");
    Look(RDCU_LOG_NEWEST, 0, 0, 0);

    Fresh("the front back at DrainEnd by a lap", XHCI_LOG_VERBOSITY_RING);
    for (k = 0; k < 20; k++) {
        AppendLen(50, k);
    }
    CHECK(Drain(25) == 25, "into a record");
    /* overwrites since the drain, as a look sees them: the flag stands
       even when the front's position comes back to DrainEnd modulo 2^32 */
    Log->BytesDropped = 0;
    Core->Logx.DroppedSeen = 5;
    Core->Logx.DroppedSinceDrain = 0;
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(Core->Logx.DroppedSinceDrain == 1, "a change of BytesDropped since the drain seen");

    Fresh("the front at 0 again after 2^32 bytes drained", XHCI_LOG_VERBOSITY_RING);
    Core->Logx.Valid = 1;
    Core->Logx.Epoch = 7;
    Core->Logx.Untouched = 0;
    Core->Logx.Drained = 0xFFFFFFE2UL;      /* 2^32 - 30 */
    Core->Logx.DrainEnd = 0xFFFFFFE2UL;
    Core->Logx.LastByte = 10;
    LastLeave = 1;
    for (k = 0; k < 4; k++) {
        AppendLen(30, k);
    }
    CHECK(Drain(30) == 30 && Core->Logx.Drained == 0 && Core->Logx.DrainEnd == 0, "the position wraps to 0");
    Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK((En(3, RDCU_LOGE_FLAGS) & RDCU_LOGS_CUT) == 0 && En(3, RDCU_LOGE_FIRST) == 1,
          "begins: the drain's LF, not Untouched");
}

/* Bytes that left by a drain the export did not see (XhciLogDrain called
   directly, as a host's flush before its pin takes XhciLogxDrain), after an
   overwrite: the third rule, the byte before the oldest held still the one
   written before it. */
static void CaseUnseenDrain(void)
{
    static UCHAR out[XHCI_LOG_RING_BYTES];
    ULONG k, cap;

    for (cap = 1; cap < 140; cap += 23) {
        Fresh("a drain the export did not see, after an overwrite", XHCI_LOG_VERBOSITY_RING);
        for (k = 0; Log->BytesDropped == 0; k++) {
            AppendLen(20 + (k * 13) % 80, k);
        }
        Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
        CHECK(XhciLogDrain(Log, out, cap) == cap, "drained unseen");
        MUsed -= cap;
        LastLeave = 1;
        Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
        CHECK(Core->Logx.DroppedSinceDrain == 1 && Log->Used < XHCI_LOG_RING_BYTES, "the third rule's case");
        Look(RDCU_LOG_NEWEST, 0, 0, 0);
    }
}

static void CaseFlush(void)
{
    ULONG k, cursor = 0, got = 0, lost = 0, next;

    Fresh("the flush in chunks of 256 with exports between", XHCI_LOG_VERBOSITY_RING);
    for (k = 0; k < 120; k++) {
        AppendLen(20 + (k * 7) % 80, k);
    }
    while (MUsed > 0) {
        Drain(256);
        next = Look(RDCU_LOG_FROM_CURSORS, 1, 7, cursor);
        lost += En(3, RDCU_LOGE_LOST);
        got += En(3, RDCU_LOGE_UNITS);
        if (MUsed != 0 && RecStart[RecOf(Total - MUsed)] != Total - MUsed) {
            CHECK(En(3, RDCU_LOGE_FLAGS) & RDCU_LOGS_CUT, "a chunk inside a record: the oldest taken as cut");
        }
        cursor = next;
    }
    CHECK(cursor == 120 && got + lost == 120, "the cursor at the end, each record read or lost");
}

static void CaseStart(void)
{
    ULONG k, next;

    Fresh("a start between two looks", XHCI_LOG_VERBOSITY_RING);
    for (k = 0; k < 10; k++) {
        AppendLen(30, k);
    }
    CHECK(Drain(45) == 45, "a drain");
    next = Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(XhciLogxClear(Core) == RDCU_OK && Core->Logx.Clears == 1, "a clear counted");
    MUsed = 0;
    LastLeave = 1;
    MClearAt = Recs;
    MClearLive = 1;
    Start(8, XHCI_LOG_VERBOSITY_RING);
    for (k = 0; k < 4; k++) {
        AppendLen(30, k);
    }
    Look(RDCU_LOG_FROM_CURSORS, 1, 7, next);
    CHECK(En(3, RDCU_LOGE_FLAGS) == RDCU_LOGS_RESTARTED && En(3, RDCU_LOGE_FIRST) == 0 &&
          En(3, RDCU_LOGE_LOST) == 0, "an old cursor: RESTARTED from the first held, nothing counted");
    CHECK(Core->Logx.Epoch == 8 && Core->Logx.Untouched == 1 && Core->Logx.Drained == 0 &&
          Core->Logx.Clears == 1 && Core->Logx.ClearLive == 0, "the state reset, the clears kept, no clear live");
    CHECK(Rd(192 + 36 + 4 * 39) == 1 && Rd(192 + 36 + 4 * 40) == 0xFFFFFFFFUL, "Clears 1, ClearAt none");
}

static void CaseLadder(void)
{
    ULONG level, k, i;
    RDCU_LOG_PART p;

    for (level = 0; level <= 4; level++) {
        Fresh("the ladder", level);
        /* recorded from level 2 alone, so the ring itself, not the model */
        for (k = 0; k < 5; k++) {
            XhciLogAppend(Log, "a.record", k, 1);
        }
        XhciLogAppendAddress(Log, "an.address", 0x1234);
        p = Part(RDCU_LOG_FROM_OLDEST, 0, 0, 0, sizeof(Img));
        CHECK(En(0, RDCU_LOGE_KIND) == RDCU_LOG_KIND_CTL_IDENT && En(0, RDCU_LOGE_BYTES) == 36,
              "the identity at every level");
        CHECK(Rd(192 + 24) == level, "the level applied in the identity");
        for (i = 1; i < 4; i++) {
            ULONG on = (i < 3) ? (level >= 1) : (level >= 2);
            CHECK(((En(i, RDCU_LOGE_FLAGS) & RDCU_LOGS_OFF) != 0) == !on, "OFF below its level");
            if (!on) {
                CHECK(En(i, RDCU_LOGE_BYTES) == 0 && En(i, RDCU_LOGE_OFFSET) == 0, "nothing served");
            }
        }
        CHECK(p.Needed == 36 + (level >= 1 ? 164 + 1472 : 0) +
              (level >= 2 ? (ULONG)((Log->Used + 3) & ~3UL) : 0), "Needed: what the level serves");
        if (level >= 2) {
            CHECK(En(3, RDCU_LOGE_UNITS) == (level == 4 ? 6UL : 5UL), "the address record only at level 4");
        }
    }
}

static void CaseWords(void)
{
    RDCU_LOG_PART p;
    ULONG i, *c = (ULONG *)&Core->Counters, *run;

    Fresh("the words sections", XHCI_LOG_VERBOSITY_RING);
    Id.Vendor = 0x1912;
    Id.Device = 0x0015;
    Id.Revision = 0x2;
    Id.Class = RDCU_PCI_CLASS_XHCI;
    for (i = 0; i < sizeof(Core->Counters) / 4; i++) {
        c[i] = 0xC0000000UL + i;
    }
    for (i = 0; i < 64; i++) {
        Log->ErrorRecords[i] = (UCHAR)(i + 1);
    }
    AppendLen(30, 1);
    Log->DebugViewEnabled = 1;
    Log->FlushFailures = 0x5151;
    p = Part(RDCU_LOG_NEWEST, 0, 0, 0, sizeof(Img));
    /* the identity */
    CHECK(Rd(192) == RDCU_LOG_CORE_XHCI && Rd(196) == 0xFFFFFFFFUL, "kind 1, no location");
    CHECK(Rd(200) == 0x00151912UL && Rd(204) == ((RDCU_PCI_CLASS_XHCI << 8) | 2), "the identity given");
    CHECK(Rd(208) == 1 && Rd(212) == 0, "started, not failed");
    CHECK(Rd(216) == 2 && Rd(220) == 2 && Rd(224) == 0, "the ladder's words");
    CHECK(En(0, RDCU_LOGE_UNITS) == 9 && En(0, RDCU_LOGE_EPOCH) == 7 && En(0, RDCU_LOGE_OFFSET) == 192,
          "the identity's entry");
    /* the log state */
    run = &Log->Enabled;
    CHECK(En(1, RDCU_LOGE_UNITS) == 41 && En(1, RDCU_LOGE_BYTES) == 164 && En(1, RDCU_LOGE_OFFSET) == 228,
          "41 words");
    for (i = 0; i < 22; i++) {
        CHECK(Rd(228 + 4 * i) == run[i], "XHCI_LOG's words in order");
    }
    CHECK(Rd(228 + 4 * 21) == 0x5151, "FlushFailures the 22nd");
    for (i = 0; i < 16; i++) {
        CHECK(Rd(228 + 88 + 4 * i) == ((4 * i + 1) | ((4 * i + 2) << 8) | ((4 * i + 3) << 16) | ((ULONG)(4 * i + 4) << 24)),
              "ErrorRecords as words");
    }
    CHECK(Rd(228 + 152) == 0 && Rd(228 + 156) == 0 && Rd(228 + 160) == 0xFFFFFFFFUL, "Drained, Clears, ClearAt");
    /* the counters */
    CHECK(En(2, RDCU_LOGE_UNITS) == 368 && En(2, RDCU_LOGE_BYTES) == 1472 && En(2, RDCU_LOGE_OFFSET) == 392,
          "368 words");
    for (i = 0; i < 326; i++) {
        CHECK(Rd(392 + 4 * i) == 0xC0000000UL + i, "the first 326, a reader of 326's");
    }
    for (i = 326; i < 367; i++) {
        CHECK(Rd(392 + 4 * i) == 0xC0000000UL + i, "the rest, a reader of 367's");
    }
    CHECK(Rd(392 + 4 * 367) == 0xC000016FUL, "USB 2 guard engagements appended");
    CHECK(En(3, RDCU_LOGE_OFFSET) == 1864 && (En(3, RDCU_LOGE_FLAGS) & RDCU_LOGS_EMITTED), "the notes after, EMITTED");
    (void)p;
    /* the started word after a stop, and after a failed start */
    Core->Hc.Flags &= ~XHCI_EXT_FLAG_STARTED;
    Part(RDCU_LOG_NEWEST, 0, 0, 0, sizeof(Img));
    CHECK(Rd(208) == 0 && Core->Hc.StartEpoch != 0, "stopped: 0, though StartEpoch is not");
    Start(9, XHCI_LOG_VERBOSITY_RING);
    Core->Hc.Flags = 0;
    Core->Hc.ControllerFailed = 1;
    Part(RDCU_LOG_NEWEST, 0, 0, 0, sizeof(Img));
    CHECK(Rd(208) == 0 && Rd(212) == 1, "a failed start: not started, failed");
    Part(RDCU_LOG_NEWEST, 0, 0, 0, sizeof(Img));
    Id.Vendor = Id.Device = Id.Revision = Id.Class = 0;
}

static void CaseClear(void)
{
    ULONG k, next, n2;

    Fresh("a clear between two exports", XHCI_LOG_VERBOSITY_RING);
    for (k = 0; k < 8; k++) {
        AppendLen(30, k);
    }
    next = Look(RDCU_LOG_FROM_OLDEST, 0, 0, 0);
    CHECK(next == 8, "eight read");
    AppendLen(30, 8);
    AppendLen(30, 9);
    CHECK(XhciLogxClear(Core) == RDCU_OK, "cleared");
    CHECK(Log->Used == 0 && Core->Logx.Clears == 1 && Core->Logx.ClearAt == 10, "the notes drained, ClearAt 10");
    MUsed = 0;
    LastLeave = 1;
    MClearAt = 10;
    MClearLive = 1;
    AppendLen(30, 10);
    n2 = Look(RDCU_LOG_FROM_CURSORS, 1, 7, next);
    CHECK(En(3, RDCU_LOGE_FLAGS) == RDCU_LOGS_CLEARED && En(3, RDCU_LOGE_LOST) == 2 && En(3, RDCU_LOGE_FIRST) == 10,
          "CLEARED, the two cleared counted lost");
    CHECK(n2 == 11, "the record after the clear served");
    Look(RDCU_LOG_FROM_CURSORS, 1, 7, 10);
    CHECK(En(3, RDCU_LOGE_FLAGS) == 0 && En(3, RDCU_LOGE_LOST) == 0, "a cursor at ClearAt: nothing lost");
    CHECK(Rd(192 + 36 + 4 * 39) == 1 && Rd(192 + 36 + 4 * 40) == 10, "Clears and ClearAt served");
    /* a cursor at ClearAt, its records since drained: lost, not cleared */
    AppendLen(30, 11);
    AppendLen(30, 12);
    CHECK(Drain(60) == 60, "two drained");
    Look(RDCU_LOG_FROM_CURSORS, 1, 7, 10);
    CHECK(En(3, RDCU_LOGE_FLAGS) == 0 && En(3, RDCU_LOGE_LOST) == 2 && En(3, RDCU_LOGE_FIRST) == 12,
          "at ClearAt: Lost 2, no CLEARED");
    Look(RDCU_LOG_FROM_CURSORS, 1, 7, 9);
    CHECK(En(3, RDCU_LOGE_FLAGS) == RDCU_LOGS_CLEARED && En(3, RDCU_LOGE_LOST) == 3, "one below ClearAt: CLEARED");
    CHECK(XhciLogxClear(Core) == RDCU_OK && Core->Logx.Clears == 2, "a second clear counted");
}

/* Every max for one state: what fits and what is left out. */
static void CaseMax(void)
{
    ULONG k, max, whole, at;
    RDCU_LOG_PART p;

    Fresh("every max", XHCI_LOG_VERBOSITY_RING);
    for (k = 0; k < 30; k++) {
        AppendLen(13 + k, k);
    }
    p = Part(RDCU_LOG_FROM_OLDEST, 0, 0, 0, sizeof(Img));
    whole = p.End;
    CHECK(whole == 192 + p.Needed && p.Cut == 0, "whole: Needed exact");
    for (max = 192; max <= whole; max++) {
        p = Part(RDCU_LOG_FROM_OLDEST, 0, 0, 0, max);
        CHECK(p.End <= max && p.Needed == whole - 192, "within max, Needed the whole's");
        CHECK((p.Cut != 0) == (p.End < whole), "Cut when short");
        /* the words sections in order, each whole or left out; the notes
           in what room is left, rounded down to 4 */
        at = 192;
        CHECK(((En(0, RDCU_LOGE_FLAGS) & RDCU_LOGS_CUT_BY_MAX) != 0) == (max < at + 36), "the identity");
        if (max >= at + 36) {
            at += 36;
        }
        CHECK(((En(1, RDCU_LOGE_FLAGS) & RDCU_LOGS_CUT_BY_MAX) != 0) == (max < at + 164), "the log state");
        if (max >= at + 164) {
            at += 164;
        }
        CHECK(((En(2, RDCU_LOGE_FLAGS) & RDCU_LOGS_CUT_BY_MAX) != 0) == (max < at + 1472), "the counters");
        if (max >= at + 1472) {
            at += 1472;
        }
        CheckNotes(&p, RDCU_LOG_FROM_OLDEST, 0, 0, 0, (max - at) & ~3UL);
    }
    /* mode 0: the newest whole records in what room is left */
    for (max = 192 + 36 + 164 + 1472; max <= whole; max++) {
        p = Part(RDCU_LOG_NEWEST, 0, 0, 0, max);
        CheckNotes(&p, RDCU_LOG_NEWEST, 0, 0, 0, (max - (192 + 36 + 164 + 1472)) & ~3UL);
    }
    /* no room: nothing written, the need answered */
    {
        RDCU_LOG_PART q;
        memset(&q, 0, sizeof(q));
        memset(Img, 0xCC, sizeof(Img));
        q.Mode = RDCU_LOG_FROM_OLDEST;
        CHECK(XhciLogxPart(Core, &Id, &q) == RDCU_OK && q.Needed == whole - 192 && Img[0] == 0xCC,
              "no room: nothing written, Needed");
    }
}

/* Many appends, drains and exports walked by cursors: each record read
   once or counted lost. */
static void CaseWalk(void)
{
    ULONG step, k, cursor = 0, next, read = 0, lost = 0, room;
    static unsigned long seed = 99;
    RDCU_LOG_PART p;

    Fresh("a walk by cursors", XHCI_LOG_VERBOSITY_RING);
    for (step = 0; step < 4000; step++) {
        seed = seed * 1103515245UL + 12345UL;
        k = (seed >> 8) % 16;
        if (k < 9) {
            AppendLen(12 + (seed >> 12) % 96, step);
        } else if (k < 12) {
            Drain(1 + (seed >> 14) % 300);
        } else {
            room = 64 + (seed >> 10) % 3000;
            p = Part(RDCU_LOG_FROM_CURSORS, 1, 7, cursor, 192 + 36 + 164 + 1472 + room);
            next = CheckNotes(&p, RDCU_LOG_FROM_CURSORS, 1, 7, cursor, room & ~3UL);
            lost += En(3, RDCU_LOGE_LOST);
            read += En(3, RDCU_LOGE_UNITS);
            CHECK(En(3, RDCU_LOGE_FIRST) == cursor + En(3, RDCU_LOGE_LOST), "First the cursor plus Lost");
            cursor = next;
        }
    }
    while (cursor != Recs) {
        p = Part(RDCU_LOG_FROM_CURSORS, 1, 7, cursor, sizeof(Img));
        next = CheckNotes(&p, RDCU_LOG_FROM_CURSORS, 1, 7, cursor, (sizeof(Img) - 1864) & ~3UL);
        lost += En(3, RDCU_LOGE_LOST);
        read += En(3, RDCU_LOGE_UNITS);
        cursor = next;
    }
    CHECK(read + lost == Recs, "every record read once or counted lost");
    CHECK(read > Recs / 4 && lost > 0, "both kinds met");
}

static void caseFlushRun(void)
{
    static XHCI_CORE core;
    XHCI_LOG_FLUSH_RESULT r;
    ULONG before;
    Case = "flush run";
    memset(&core, 0, sizeof(core));
    Flushing = &core;
    r = XhciLogFlushRun(&core, XHCI_LOG_REASON_STOP, 1);
    CHECK(r.State == XHCI_LOG_RUN_INVALID && !ProbeCalls, "invalid no callback");
    core.Hc.Signature = XHCI_EXTENSION_SIGNATURE;
    r = XhciLogFlushRun(&core, XHCI_LOG_REASON_STOP, 1);
    CHECK(r.State == XHCI_LOG_RUN_DISABLED && !ProbeCalls && !core.FlushBusy, "disabled no probe");
    core.Hc.Log.Enabled = 1;
    core.Hc.Log.DebugViewEnabled = 1;
    XhciLogAppend(&core.Hc.Log, "retained", 19, 1);
    before = core.Hc.Log.Used;
    r = XhciLogFlushRun(&core, XHCI_LOG_REASON_STOP, 1);
    CHECK(r.State == XHCI_LOG_RUN_SINK_OFF && !core.FlushBusy, "sink off releases busy");
    CHECK(core.Hc.Log.Used == before && core.Logx.Drained == 0 && !HostPositions, "refused probe preserves publication and cursors");
    SinkOn = 1; Recurse = 1;
    r = XhciLogFlushRun(&core, XHCI_LOG_REASON_STOP, 1);
    CHECK(r.State == XHCI_LOG_RUN_DONE && !core.FlushBusy, "run done and guard clear");
    CHECK(HostPositions == 126, "all six publication positions");
    CHECK(HostOrder == 42798, "host positions retain byte order");
    CHECK(SinkCalls > 1 && SinkBytes == r.AcceptedBytes, "multiple chunks accepted");
    CHECK(core.Hc.Log.DebugViewBytes == SinkBytes && core.Hc.Log.DebugViewEmits == 1, "run accounting once");
    CHECK(core.Logx.Drained == SinkBytes && !core.Hc.Log.Used && !core.Hc.Log.Publishing, "drain cursors exactly once");
    r = XhciLogFlushRun(&core, XHCI_LOG_REASON_PERIODIC, 0);
    CHECK(r.State == XHCI_LOG_RUN_NO_GO && r.AcceptedBytes == 0 && !core.FlushBusy, "empty releases busy");
    core.FlushBusy = 1; before = ProbeCalls;
    r = XhciLogFlushRun(&core, XHCI_LOG_REASON_STOP, 1);
    CHECK(r.State == XHCI_LOG_RUN_BUSY && before == ProbeCalls && core.FlushBusy, "overlap no callback or foreign clear");
    core.FlushBusy = 0;
}

int main(void)
{
    caseFlushRun();
    Core = (PXHCI_CORE)calloc(1, sizeof(XHCI_CORE));
    Stream = (unsigned char *)malloc(STREAM_MAX);
    if (Core == NULL || Stream == NULL) {
        printf("FAIL no memory\n");
        return 2;
    }
    Log = &Core->Hc.Log;
    CaseFull();
    CaseDrains();
    CaseUnseenDrain();
    CaseFlush();
    CaseStart();
    CaseLadder();
    CaseWords();
    CaseClear();
    CaseMax();
    CaseWalk();
    CHECK(LockNested == 0 && !Locked, "never two holds, none left");
    free(Stream);
    free(Core);
    if (Fails) {
        printf("test_xhci_logx: %d of %ld checks failed\n", Fails, Checks);
        return 1;
    }
    printf("test_xhci_logx: all %ld checks passed\n", Checks);
    return 0;
}
