/*
 * usblogx.c - the log's text ring and export (design record 0037, step 1;
 * the entries, their contexts and the image's words in rdcuhost.h, 0.9).
 *
 * The ring. One per image, in the host's memory, of whole LF-ended
 * records. Its state is changed only under its own lock word, taken by
 * RdcuSvcAtomicXchg(&Lock, 1) answering 0 and given back by
 * RdcuSvcAtomicXchg(&Lock, 0), each a full barrier (record 0006, G1); a
 * writer tries once and refuses its text when the word is taken, a
 * reader tries at most LOGX_TRIES times in a row, so nobody spins on it.
 * No controller's lock can be used: a line can come with one held. W, the absolute position of the next byte to write, and T, that
 * of the oldest whole record held, are 64-bit counts kept as two words, so
 * that no lap between a reader's two looks goes unseen however far apart
 * they are (record 0037, section 3.4, "Why 64-bit positions"); byte p
 * lives at p modulo the ring's size. R counts the records accepted and F
 * is the number of the record at T, both modulo 2^32.
 *
 * A read (record 0037, section 3.4, with question 988): (1) a look under
 * the lock (W1, T1, R1, F1, the clears); (2) without it, the record to
 * start from found by walking the LFs back from W1, which reads no byte
 * below the LF before it, and the whole records from there that fit,
 * copied; (3) a second look (W2, T2, F2, the clears); (4) a clear between
 * the looks, or a walked byte below W2 less the size, discards the copy;
 * (5) bytes from T2 on are intact, T2 being at least W2 less the size, so
 * a copy whose front fell below T2 keeps the records from T2 on, the
 * first numbered F2, and one that ended there is discarded. A discarded
 * read starts again at most LOGX_DISCARDS times; then it is answered busy.
 *
 * The controllers' sections (design record 0060, step 2a): the export
 * calls, for each controller the ask names, its core's part through the
 * controller's head (rdcucore.h, LogEntries, LogPart, LogClear; question
 * 1177), each part taking its own controller's lock, one at a time. The
 * word writer, the entry writer and the cursor's cases are usblogw.c's,
 * which the parts call too.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "usblogx.h"
#include "usblogw.h"
#include "rdcucore.h"

#define LOGX_LF         10
#define LOGX_TRIES      64          /* a reader's tries of the lock in a row */
#define LOGX_DISCARDS   2           /* copies discarded before a busy answer */
#define LOGX_SIZE_MIN   4096UL
#define LOGX_SIZE_MAX   65536UL
#define LOGX_NONE       0xFFFFFFFFUL
#define LOGX_HALF       RDCU_LOGW_HALF
#define LOGX_COUNTS     (RDCU_LOGC_WORDS * 4UL)
#define LOGX_PAD4(n)    RDCU_LOGW_PAD4(n)

typedef struct LogxPos {
    RDCU_U32 Lo;
    RDCU_U32 Hi;
} LOGX_POS;

/* What a look under the lock reads. */
typedef struct LogxLook {
    LOGX_POS W;
    LOGX_POS T;
    RDCU_U32 R;
    RDCU_U32 F;
    RDCU_U32 Clears;
    RDCU_U32 ClearAt;
    RDCU_U32 ClearLive;
} LOGX_LOOK;

static struct {
    volatile RDCU_U32 Lock;
    volatile char *Buf;
    RDCU_U32 Size;                  /* 0: not set up */
    LOGX_POS W;
    LOGX_POS T;
    RDCU_U32 R;
    RDCU_U32 F;
    RDCU_U32 ClearAt;
    RDCU_U32 Clears;
    RDCU_U32 ClearLive;             /* ClearAt within 2^31 records of R: a cursor can
                                       be told apart from it (section 3.3's horizon) */
    RDCU_U32 Wrapped;
    volatile RDCU_U32 RefLong;      /* changed by RdcuSvcAtomicAdd: a refused */
    volatile RDCU_U32 RefBusy;      /* writer holds no lock */
    volatile RDCU_U32 RefNone;
} Lx;

/* One text section's ask and answer. */
typedef struct LogxText {
    RDCU_U32 Mode;
    int HasCursor;
    RDCU_U32 CurEpoch;
    RDCU_U32 CurNext;
    RDCU_U32 Flags;
    RDCU_U32 Bytes;
    RDCU_U32 First;
    RDCU_U32 Next;
    RDCU_U32 Lost;
    RDCU_U32 Units;
    RDCU_U32 Whole;                 /* the bytes a whole answer from its start takes */
} LOGX_TEXT;

static void PosAdd(LOGX_POS *p, RDCU_U32 n)
{
    RDCU_U32 lo = p->Lo + n;

    if (lo < p->Lo) {
        p->Hi++;
    }
    p->Lo = lo;
}

/* b - a into *d; RDCU_TRUE when it is below 2^32 (b is never below a
   here: W and T only grow). */
static RDCU_BOOL PosSub(const LOGX_POS *b, const LOGX_POS *a, RDCU_U32 *d)
{
    RDCU_U32 hi = b->Hi - a->Hi - (b->Lo < a->Lo ? 1UL : 0UL);

    *d = b->Lo - a->Lo;
    return hi == 0 ? RDCU_TRUE : RDCU_FALSE;
}

/* The byte at offset off from a look's T. */
static char LxByte(const LOGX_LOOK *l, RDCU_U32 off)
{
    return Lx.Buf[(l->T.Lo + off) & (Lx.Size - 1UL)];
}

/* The lock taken within LOGX_TRIES tries. Context: any. */
static RDCU_BOOL LxTake(void)
{
    int i;

    for (i = 0; i < LOGX_TRIES; i++) {
        if (RdcuSvcAtomicXchg(&Lx.Lock, 1UL) == 0) {
            return RDCU_TRUE;
        }
    }
    return RDCU_FALSE;
}

static void LxGive(void)
{
    (void)RdcuSvcAtomicXchg(&Lx.Lock, 0UL);
}

/* A look: a few words read under the lock. RDCU_FALSE when every try
   found it taken. */
static RDCU_BOOL LxLook(LOGX_LOOK *l)
{
    if (!LxTake()) {
        return RDCU_FALSE;
    }
    l->W = Lx.W;
    l->T = Lx.T;
    l->R = Lx.R;
    l->F = Lx.F;
    l->Clears = Lx.Clears;
    l->ClearAt = Lx.ClearAt;
    l->ClearLive = Lx.ClearLive;
    LxGive();
    return RDCU_TRUE;
}

RDCU_STATUS RdcuLogSetup(void *ring, RDCU_SIZE bytes)
{
    if (ring == RDCU_NULL || bytes < LOGX_SIZE_MIN || bytes > LOGX_SIZE_MAX ||
        (bytes & (bytes - 1)) != 0) {
        return RDCU_E_PARAM;
    }
    if (Lx.Size != 0) {
        return RDCU_E_BUSY;
    }
    Lx.Buf = (volatile char *)ring;
    Lx.W.Lo = Lx.W.Hi = 0;
    Lx.T.Lo = Lx.T.Hi = 0;
    Lx.R = Lx.F = 0;
    Lx.ClearAt = Lx.Clears = Lx.Wrapped = 0;
    Lx.ClearLive = 0;
    Lx.Lock = 0;
    /* Size last: a put reads it with no lock, and the setup comes before
       the first line in any case. */
    Lx.Size = (RDCU_U32)bytes;
    return RDCU_OK;
}

void RdcuLogxForget(void)
{
    Lx.Size = 0;
    Lx.Buf = (volatile char *)RDCU_NULL;
    Lx.W.Lo = Lx.W.Hi = 0;
    Lx.T.Lo = Lx.T.Hi = 0;
    Lx.R = Lx.F = 0;
    Lx.ClearAt = Lx.Clears = Lx.Wrapped = 0;
    Lx.ClearLive = 0;
    Lx.RefLong = Lx.RefBusy = Lx.RefNone = 0;
    Lx.Lock = 0;
}

void RdcuLogPut(const char *text)
{
    RDCU_U32 size = Lx.Size;
    RDCU_U32 quarter, len, recs, add, i, mask;

    if (size == 0) {
        (void)RdcuSvcAtomicAdd(&Lx.RefNone, 1);
        return;
    }
    if (text == RDCU_NULL) {
        text = "";
    }
    quarter = size / 4UL;
    len = 0;
    recs = 0;
    /* bounded: a text longer than the ring may take is not read to its end */
    while (text[len] != 0) {
        if (text[len] == LOGX_LF) {
            recs++;
        }
        len++;
        if (len > quarter) {
            (void)RdcuSvcAtomicAdd(&Lx.RefLong, 1);
            return;
        }
    }
    add = (len == 0 || text[len - 1] != LOGX_LF) ? 1UL : 0UL;
    if (len + add > quarter) {
        (void)RdcuSvcAtomicAdd(&Lx.RefLong, 1);
        return;
    }
    if (RdcuSvcAtomicXchg(&Lx.Lock, 1UL) != 0) {
        (void)RdcuSvcAtomicAdd(&Lx.RefBusy, 1);
        return;
    }
    mask = size - 1UL;
    /* W - T is at most the size, so its low word is the distance; the
       oldest whole records are given up until the text fits (rdc-usb-dos's
       question 191 (a)), so the oldest held byte always begins a record */
    while ((Lx.W.Lo - Lx.T.Lo) + len + add > size) {
        i = 0;
        while (Lx.Buf[(Lx.T.Lo + i) & mask] != LOGX_LF) {
            i++;
        }
        PosAdd(&Lx.T, i + 1UL);
        Lx.F++;
        Lx.Wrapped++;
    }
    for (i = 0; i < len; i++) {
        Lx.Buf[(Lx.W.Lo + i) & mask] = text[i];
    }
    if (add) {
        Lx.Buf[(Lx.W.Lo + len) & mask] = LOGX_LF;
    }
    PosAdd(&Lx.W, len + add);
    Lx.R += recs + add;
    if (Lx.ClearLive && Lx.R - Lx.ClearAt >= LOGX_HALF) {
        Lx.ClearLive = 0;           /* a put takes at most a quarter of the ring's records */
    }
    /* the exchange is a full barrier: the bytes are published with the words */
    LxGive();
}

/* One text section into out, at most room bytes (record 0037, sections
   3.3 and 3.4). Context: work, deferred; no contract lock held. */
static void LxText(LOGX_TEXT *t, char *out, RDCU_U32 room)
{
    int discards = 0;
    LOGX_LOOK l1, l2;
    RDCU_U32 h, held, start, lost, flags, a, b, n, lo, s, p, c, k, q, dw, dt, i;
    RDCU_BOOL atOnce;

    t->Whole = 0;
    for (;;) {
        if (!LxLook(&l1)) {
            break;
        }
        h = l1.W.Lo - l1.T.Lo;
        held = l1.R - l1.F;
        flags = 0;
        lost = 0;
        lo = LOGX_NONE;
        if (t->Mode == RDCU_LOG_NEWEST) {
            /* the newest records that fit, found walking back from W1 */
            t->Whole = h;
            a = h;
            n = 0;
            while (a > 0) {
                s = a - 1;          /* the LF that ends this record, not read */
                while (s > 0 && h - s <= room) {
                    p = s - 1;
                    if (p < lo) {
                        lo = p;
                    }
                    if (LxByte(&l1, p) == LOGX_LF) {
                        break;
                    }
                    s--;
                }
                if (h - s > room) {
                    break;
                }
                a = s;
                n++;
            }
            b = h;
            start = l1.R - n;
            if (n < held) {
                flags |= RDCU_LOGS_CUT_BY_MAX;
            }
            atOnce = (a == b) ? RDCU_TRUE : RDCU_FALSE;
        } else {
            start = l1.F;
            if (t->HasCursor) {
                /* the text ring's one epoch is 0 */
                flags |= RdcuLogwCursor(l1.R, l1.F, l1.ClearLive, l1.ClearAt, 0, t->CurEpoch, t->CurNext,
                                        &start, &lost);
            }
            k = start - l1.F;
            if (k == 0) {
                a = 0;
            } else if (k == held) {
                a = h;
            } else {
                /* back from W1: the LF that ends record start - 1 is the
                   (held - k + 1)th */
                a = 0;
                c = 0;
                p = h;
                while (p > 0) {
                    p--;
                    lo = p;
                    if (LxByte(&l1, p) == LOGX_LF) {
                        c++;
                        if (c == held - k + 1UL) {
                            a = p + 1UL;
                            break;
                        }
                    }
                }
            }
            t->Whole = h - a;
            b = a;
            n = 0;
            while (b < h) {
                q = b;
                while (q < h && q + 1UL - a <= room && LxByte(&l1, q) != LOGX_LF) {
                    q++;
                }
                if (q >= h || q + 1UL - a > room) {
                    break;
                }
                b = q + 1UL;
                n++;
            }
            if (b < h) {
                flags |= RDCU_LOGS_CUT_BY_MAX;
            }
            atOnce = (a == b && lo == LOGX_NONE) ? RDCU_TRUE : RDCU_FALSE;
        }
        if (atOnce) {
            t->Flags = flags;
            t->Bytes = 0;
            t->Units = 0;
            t->First = t->Next = start;
            t->Lost = lost;
            return;
        }
        for (i = a; i < b; i++) {
            out[i - a] = LxByte(&l1, i);
        }
        if (!LxLook(&l2)) {
            break;
        }
        if (l2.Clears != l1.Clears || !PosSub(&l2.W, &l1.T, &dw) ||
            (lo != LOGX_NONE && lo + Lx.Size < dw)) {
            if (++discards > LOGX_DISCARDS) {
                break;
            }
            continue;
        }
        if (a == b) {
            /* an empty selection reached by a walk, checked as a copy is */
            t->Flags = flags;
            t->Bytes = 0;
            t->Units = 0;
            t->First = t->Next = start;
            t->Lost = lost;
            return;
        }
        if (!PosSub(&l2.T, &l1.T, &dt) || dt >= b) {
            if (++discards > LOGX_DISCARDS) {
                break;
            }
            continue;
        }
        if (dt > a) {
            /* the front fell below T2: the records from T2 on are whole
               and intact, the first numbered F2 */
            for (i = dt; i < b; i++) {
                out[i - dt] = out[i - a];
            }
            n = 0;
            for (i = 0; i < b - dt; i++) {
                if (out[i] == LOGX_LF) {
                    n++;
                }
            }
            /* counted only against a cursor this answer stands on: none
               given, another epoch's or one ahead of the log loses nothing
               (section 3.3) */
            if (t->HasCursor && t->CurEpoch == 0 && (flags & RDCU_LOGS_FUTURE) == 0) {
                lost += l2.F - start;
            }
            start = l2.F;
            a = dt;
        }
        t->Flags = flags;
        t->Bytes = b - a;
        t->Units = n;
        t->First = start;
        t->Next = start + n;
        t->Lost = lost;
        return;
    }
    t->Flags = RDCU_LOGS_BUSY;
    t->Bytes = 0;
    t->Units = 0;
    t->Lost = 0;
    t->First = t->Next = t->HasCursor ? t->CurNext : 0;
}

/* The newest max bytes held, oldest first (RDCU_LOG_TEXT_NEWEST_BYTES),
   validated as a copy is; the front below W2 less the size dropped. */
static RDCU_U32 LxNewestBytes(char *out, RDCU_U32 max)
{
    int discards = 0;
    LOGX_LOOK l1, l2;
    RDCU_U32 h, a, i, dw, cut;

    for (;;) {
        if (!LxLook(&l1)) {
            return 0;
        }
        h = l1.W.Lo - l1.T.Lo;
        if (h == 0) {
            return 0;           /* nothing held: no copy to check */
        }
        a = h > max ? h - max : 0;
        for (i = a; i < h; i++) {
            out[i - a] = LxByte(&l1, i);
        }
        if (!LxLook(&l2)) {
            return 0;
        }
        if (l2.Clears == l1.Clears && PosSub(&l2.W, &l1.T, &dw)) {
            cut = dw > Lx.Size ? dw - Lx.Size : 0;
            if (cut < h) {
                if (cut > a) {
                    for (i = cut; i < h; i++) {
                        out[i - cut] = out[i - a];
                    }
                    a = cut;
                }
                return h - a;
            }
        }
        if (++discards > LOGX_DISCARDS) {
            return 0;
        }
    }
}

RDCU_SIZE RdcuLogRead(char *buffer, RDCU_SIZE max, RDCU_U32 form)
{
    LOGX_TEXT t;
    RDCU_U32 mx = (RDCU_U32)max;

    if ((RDCU_SIZE)mx != max) {
        mx = 0xFFFFFFFFUL;
    }
    if (buffer == RDCU_NULL || mx == 0 || Lx.Size == 0) {
        return 0;
    }
    if (form == RDCU_LOG_TEXT_NEWEST_BYTES) {
        return (RDCU_SIZE)LxNewestBytes(buffer, mx);
    }
    if (form != RDCU_LOG_TEXT_OLDEST) {
        return 0;
    }
    t.Mode = RDCU_LOG_FROM_OLDEST;
    t.HasCursor = 0;
    t.CurEpoch = t.CurNext = 0;
    LxText(&t, buffer, mx);
    return (RDCU_SIZE)t.Bytes;
}

/* The ask's controllers and cursors checked (design record 0060, section
   3): RDCU_E_PARAM for a controller list or index list missing, a
   controller named twice or two with one index, and in mode 1 a cursor
   that names no text section of the answer (the text ring's, or the notes
   of a named controller whose core has notes) or names one twice; then
   RDCU_E_NOT_SUPPLIED when a named controller's core has no part. The
   text ring's cursor into *t; the directory entries the controllers take
   into *ctlEntries. Reads the cores' tables alone: no lock. */
static RDCU_STATUS LxCheckAsk(const RDCU_LOG_ASK *ask, RDCU_BOOL ring, LOGX_TEXT *t, RDCU_U32 *ctlEntries)
{
    const RDCU_LOG_CURSOR *c;
    const RDCU_CORE *core;
    RDCU_U32 i, j, k, found;
    RDCU_BOOL none = RDCU_FALSE;

    *ctlEntries = 0;
    if (ask->CtlCount > 0 && (ask->Ctls == RDCU_NULL || ask->Instances == RDCU_NULL)) {
        return RDCU_E_PARAM;
    }
    for (i = 0; i < ask->CtlCount; i++) {
        if (ask->Ctls[i] == RDCU_NULL) {
            return RDCU_E_PARAM;
        }
        for (j = 0; j < i; j++) {
            if (ask->Ctls[j] == ask->Ctls[i] || ask->Instances[j] == ask->Instances[i]) {
                return RDCU_E_PARAM;
            }
        }
    }
    if (ask->Mode == RDCU_LOG_FROM_CURSORS && ask->CursorCount > 0) {
        if (ask->Cursors == RDCU_NULL || ask->CursorCount > 1UL + ask->CtlCount) {
            return RDCU_E_PARAM;
        }
        for (k = 0; k < ask->CursorCount; k++) {
            c = &ask->Cursors[k];
            for (j = 0; j < k; j++) {
                if (ask->Cursors[j].Kind == c->Kind && ask->Cursors[j].Instance == c->Instance) {
                    return RDCU_E_PARAM;
                }
            }
            if (c->Kind == RDCU_LOG_KIND_TEXT) {
                if (!ring || c->Instance != 0) {
                    return RDCU_E_PARAM;
                }
                t->HasCursor = 1;
                t->CurEpoch = c->Epoch;
                t->CurNext = c->Next;
                continue;
            }
            found = 0;
            if (c->Kind == RDCU_LOG_KIND_XHCI_NOTES) {
                for (i = 0; i < ask->CtlCount; i++) {
                    core = RDCU_CTL_CORE(ask->Ctls[i]);
                    /* the notes are the xHCI core's part's alone; a core
                       with a part and no notes may still give a LogClear
                       (record 0072, section 4) */
                    if (ask->Instances[i] == c->Instance && core->LogEntries != 0 &&
                        core->Class == RDCU_PCI_CLASS_XHCI) {
                        found = 1;
                    }
                }
            }
            if (!found) {
                return RDCU_E_PARAM;
            }
        }
    }
    for (i = 0; i < ask->CtlCount; i++) {
        core = RDCU_CTL_CORE(ask->Ctls[i]);
        if (core->LogEntries == 0) {
            none = RDCU_TRUE;
        }
        *ctlEntries += core->LogEntries;
    }
    /* a reader is not told that a controller has no sections when it may
       have some (question 987) */
    return none ? RDCU_E_NOT_SUPPLIED : RDCU_OK;
}

/* Controller i's part asked: its notes' cursor found in the ask, the
   image given (RDCU_NULL with no room), its answer in *p. */
static RDCU_STATUS LxPart(const RDCU_LOG_ASK *ask, RDCU_U32 i, unsigned char *img, RDCU_U32 mx,
                          RDCU_U32 entryAt, RDCU_U32 at, RDCU_LOG_PART *p)
{
    RDCU_U32 k;

    p->Mode = ask->Mode;
    p->Instance = ask->Instances[i];
    p->HasCursor = 0;
    p->CurEpoch = p->CurNext = 0;
    if (ask->Mode == RDCU_LOG_FROM_CURSORS) {
        for (k = 0; k < ask->CursorCount; k++) {
            if (ask->Cursors[k].Kind == RDCU_LOG_KIND_XHCI_NOTES && ask->Cursors[k].Instance == p->Instance) {
                p->HasCursor = 1;
                p->CurEpoch = ask->Cursors[k].Epoch;
                p->CurNext = ask->Cursors[k].Next;
            }
        }
    }
    p->Image = img;
    p->Max = mx;
    p->EntryAt = entryAt;
    p->At = at;
    p->End = at;
    p->Needed = 0;
    p->Cut = 0;
    return RDCU_CTL_CORE(ask->Ctls[i])->LogPart(ask->Ctls[i], p);
}

RDCU_STATUS RdcuLogExport(const RDCU_LOG_ASK *ask, void *buffer,
                          RDCU_SIZE max, RDCU_SIZE *bytes)
{
    unsigned char *img = (unsigned char *)buffer;
    LOGX_TEXT t;
    RDCU_LOGW_ENTRY en;
    RDCU_U32 mx = (RDCU_U32)max;
    RDCU_U32 entries, ctlEntries, dirEnd, needed, total, hflags, coff, e, i;
    RDCU_BOOL ring = Lx.Size != 0 ? RDCU_TRUE : RDCU_FALSE;
    RDCU_LOG_PART part;
    RDCU_STATUS st;

    if (bytes != RDCU_NULL) {
        *bytes = 0;
    }
    if ((RDCU_SIZE)mx != max) {
        mx = 0xFFFFFFFFUL;
    }
    if (ask == RDCU_NULL || buffer == RDCU_NULL || bytes == RDCU_NULL || mx < RDCU_LOG_HEADER_BYTES ||
        ask->Size != (RDCU_U32)sizeof(RDCU_LOG_ASK) || ask->Version != RDCU_LOG_ASK_VERSION ||
        ask->Mode > RDCU_LOG_FROM_OLDEST || ask->CtlCount > RDCU_LOG_CTL_MAX) {
        return RDCU_E_PARAM;
    }
    t.Mode = ask->Mode;
    t.HasCursor = 0;
    t.CurEpoch = t.CurNext = 0;
    st = LxCheckAsk(ask, ring, &t, &ctlEntries);
    if (st != RDCU_OK) {
        return st;
    }
    entries = (ring ? 2UL : 1UL) + ctlEntries;
    dirEnd = RDCU_LOG_HEADER_BYTES + RDCU_LOG_ENTRY_BYTES * entries;
    hflags = ring ? 0 : RDCU_LOGF_NO_TEXT_RING;
    t.Flags = t.Bytes = t.First = t.Next = t.Lost = t.Units = t.Whole = 0;
    if (ring) {
        /* room rounded down to 4 so that the text's padding fits too */
        /* no pointer past a buffer too short for the directory is formed */
        LxText(&t, (char *)(img + (mx >= dirEnd ? dirEnd : 0)), mx >= dirEnd ? ((mx - dirEnd) & ~3UL) : 0);
    }
    if (t.Flags & RDCU_LOGS_BUSY) {
        t.Whole = Lx.Size;          /* not known: the most the text can need */
    }
    needed = dirEnd + LOGX_PAD4(t.Whole) + LOGX_COUNTS;
    for (i = 0; i < RDCU_LOG_HEADER_BYTES; i++) {
        img[i] = 0;
    }
    if (mx < dirEnd) {
        hflags |= RDCU_LOGF_HEADER_ONLY;
        total = RDCU_LOG_HEADER_BYTES;
        /* each part asked with no room writes nothing and answers its need */
        for (i = 0; i < ask->CtlCount; i++) {
            st = LxPart(ask, i, (unsigned char *)RDCU_NULL, 0, 0, 0, &part);
            if (st != RDCU_OK) {
                return st;
            }
            needed += part.Needed;
        }
    } else {
        for (i = RDCU_LOG_HEADER_BYTES; i < dirEnd; i++) {
            img[i] = 0;
        }
        e = RDCU_LOG_HEADER_BYTES;
        coff = dirEnd;
        if (ring) {
            for (i = t.Bytes; i < LOGX_PAD4(t.Bytes); i++) {
                img[dirEnd + i] = 0;
            }
            if (t.Flags & RDCU_LOGS_CUT_BY_MAX) {
                hflags |= RDCU_LOGF_CUT_BY_MAX;
            }
            en.Kind = RDCU_LOG_KIND_TEXT;
            en.Instance = 0;
            en.Version = 1UL;
            en.Flags = t.Flags;
            en.Offset = dirEnd;
            en.Bytes = t.Bytes;
            en.Epoch = 0;
            en.First = t.First;
            en.Next = t.Next;
            en.Lost = t.Lost;
            en.Units = t.Units;
            RdcuLogwEntry(img, e, &en);
            e += RDCU_LOG_ENTRY_BYTES;
            coff = dirEnd + LOGX_PAD4(t.Bytes);
        }
        en.Kind = RDCU_LOG_KIND_EXPORT_COUNTS;
        en.Instance = 0;
        en.Version = 1UL;
        en.Flags = 0;
        en.Offset = en.Bytes = en.Epoch = en.First = en.Next = en.Lost = en.Units = 0;
        if (coff <= mx && mx - coff >= LOGX_COUNTS) {
            /* each word read plainly: word-exact, not coherent across words */
            RdcuLogwPut32(img, coff + 4 * RDCU_LOGC_RING_BYTES, Lx.Size);
            RdcuLogwPut32(img, coff + 4 * RDCU_LOGC_RECORDS, Lx.R);
            RdcuLogwPut32(img, coff + 4 * RDCU_LOGC_REFUSED_LONG, Lx.RefLong);
            RdcuLogwPut32(img, coff + 4 * RDCU_LOGC_REFUSED_BUSY, Lx.RefBusy);
            RdcuLogwPut32(img, coff + 4 * RDCU_LOGC_REFUSED_NO_RING, Lx.RefNone);
            RdcuLogwPut32(img, coff + 4 * RDCU_LOGC_WRAPPED, Lx.Wrapped);
            RdcuLogwPut32(img, coff + 4 * RDCU_LOGC_CLEARS, Lx.Clears);
            en.Offset = coff;
            en.Bytes = LOGX_COUNTS;
            en.Units = RDCU_LOGC_WORDS;
            total = coff + LOGX_COUNTS;
        } else {
            en.Flags = RDCU_LOGS_CUT_BY_MAX;
            hflags |= RDCU_LOGF_CUT_BY_MAX;
            total = coff;
        }
        RdcuLogwEntry(img, e, &en);
        e += RDCU_LOG_ENTRY_BYTES;
        /* each controller's sections after those before it, in the ask's
           order, its part taking its own lock: never two at once */
        for (i = 0; i < ask->CtlCount; i++) {
            st = LxPart(ask, i, img, mx, e, total, &part);
            if (st != RDCU_OK) {
                return st;
            }
            if (part.Cut) {
                hflags |= RDCU_LOGF_CUT_BY_MAX;
            }
            needed += part.Needed;
            total = part.End;
            e += RDCU_LOG_ENTRY_BYTES * RDCU_CTL_CORE(ask->Ctls[i])->LogEntries;
        }
    }
    RdcuLogwPut32(img, 4 * RDCU_LOGH_MAGIC, RDCU_LOG_MAGIC);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_VERSION, RDCU_LOG_VERSION);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_HEADER_BYTES, RDCU_LOG_HEADER_BYTES);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_TOTAL_BYTES, total);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_FLAGS, hflags);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_ENTRY_BYTES, RDCU_LOG_ENTRY_BYTES);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_ENTRIES, entries);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_ENTRIES_AT, RDCU_LOG_HEADER_BYTES);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_CONTRACT, RDCU_CONTRACT_VERSION);
    /* RdcuCoreVersion answers RDCU_CONTRACT_VERSION (rdcuhost.h); the front
       that defines it is record 0056's step 5, so the value is written here */
    RdcuLogwPut32(img, 4 * RDCU_LOGH_CORE, RDCU_CONTRACT_VERSION);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_CLOCK_MS, RdcuSvcClockMs());
    RdcuLogwPut32(img, 4 * RDCU_LOGH_NEEDED_BYTES, needed);
    RdcuLogwPut32(img, 4 * RDCU_LOGH_MODE, ask->Mode);
    *bytes = (RDCU_SIZE)total;
    return RDCU_OK;
}

RDCU_STATUS RdcuLogClear(RDCU_CTL *const *ctls, RDCU_U32 count, RDCU_U32 what)
{
    const RDCU_CORE *core;
    RDCU_STATUS st;
    RDCU_U32 i;

    if (count > RDCU_LOG_CTL_MAX || (what & ~(RDCU_LOG_CLEAR_TEXT | RDCU_LOG_CLEAR_NOTES)) != 0) {
        return RDCU_E_PARAM;
    }
    if ((what & RDCU_LOG_CLEAR_NOTES) && count > 0) {
        if (ctls == RDCU_NULL) {
            return RDCU_E_PARAM;
        }
        for (i = 0; i < count; i++) {
            if (ctls[i] == RDCU_NULL) {
                return RDCU_E_PARAM;
            }
        }
        /* a controller whose core gives no part refused before any is
           cleared */
        for (i = 0; i < count; i++) {
            if (RDCU_CTL_CORE(ctls[i])->LogEntries == 0) {
                return RDCU_E_NOT_SUPPLIED;
            }
        }
    }
    if ((what & RDCU_LOG_CLEAR_TEXT) && Lx.Size != 0) {
        if (!LxTake()) {
            return RDCU_E_BUSY;
        }
        Lx.T = Lx.W;
        Lx.F = Lx.R;
        Lx.ClearAt = Lx.R;
        Lx.ClearLive = 1;
        Lx.Clears++;
        LxGive();
    }
    /* each named controller's notes, one at a time, its clear taking its
       own lock; a core with a part but no notes has nothing to clear */
    if (what & RDCU_LOG_CLEAR_NOTES) {
        for (i = 0; i < count; i++) {
            core = RDCU_CTL_CORE(ctls[i]);
            if (core->LogClear != RDCU_NULL) {
                st = core->LogClear(ctls[i]);
                if (st != RDCU_OK) {
                    return st;
                }
            }
        }
    }
    return RDCU_OK;
}

#ifdef RDCU_LOGX_TEST
volatile RDCU_U32 *RdcuLogxLockWord(void)
{
    return &Lx.Lock;
}

/* On an empty ring only: W and T at the position, R and F at the count. */
void RdcuLogxSetPositions(RDCU_U32 wLo, RDCU_U32 wHi, RDCU_U32 records)
{
    Lx.W.Lo = Lx.T.Lo = wLo;
    Lx.W.Hi = Lx.T.Hi = wHi;
    Lx.R = Lx.F = records;
    Lx.ClearAt = records;
}

/* On an empty ring only: n more records accepted and given up, the clear
   left where it was (a put then reads its horizon). */
void RdcuLogxSkipRecords(RDCU_U32 n)
{
    Lx.R += n;
    Lx.F += n;
}

void RdcuLogxAddLap(void)
{
    Lx.W.Hi++;
    Lx.T.Hi++;
}
#endif
