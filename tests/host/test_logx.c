/*
 * test_logx.c - host test of the log's text ring and export
 * (src/common/usblogx.c; design record 0037, step 1, sections 3.2 to 3.5
 * and 7; questions 985 to 988), on the fake host of the contract
 * (fakehost.c), with the shared layer's formatter (src/common/usbutil.c)
 * for its feed. It includes usblogx.c with RDCU_LOGX_TEST defined, which
 * gives the test the ring's lock word and the positions near the 2^32
 * carries.
 *
 * Every line put is also kept by a model (its number, its text), and the
 * model gives up its oldest whole records as the ring must; what the ring
 * serves is compared with it byte for byte.
 *
 * - the set-up's sizes, a second set-up, a put and an export before it;
 * - a golden image, byte for byte;
 * - the put's limits: a quarter of the ring with its LF, a text without LF
 *   given one, LFs inside a text each ending a record, the empty text;
 * - a long run of puts of every length up to the limit against the model:
 *   the oldest whole records given up and counted, the bytes held at
 *   least the ring's size less the longest line, both forms of
 *   RdcuLogRead;
 * - the positions and record numbers across their 2^32 carries;
 * - mode 0, the newest records that fit, at every room;
 * - a whole log walked in pieces, mode 2 then mode 1 with each answer's
 *   Next, with puts between the exports and buffers of many sizes: every
 *   record read once or counted lost;
 * - the cursor's cases: behind (Lost), at Next, ahead by one and by 2^31
 *   (FUTURE), behind by 2^31 - 1, another epoch (RESTARTED), a clear in
 *   the gap (CLEARED);
 * - writers injected at the reader's second look through the fake's
 *   exchange hook: overwriting nothing, the copy's front, all of it, the
 *   walked bytes; a clear; a lap of 2^32 bytes; the same on every try
 *   (BUSY, First and Next); a put while the reader holds the ring
 *   (refused, counted); the ring held through every try;
 * - every max from 64 to the whole answer: a valid image, HEADER_ONLY and
 *   CUT_BY_MAX where they belong, NeededBytes exact;
 * - the asks refused, the clears;
 * - the feed: UsbLog's and UsbHexDump's lines in the ring and at the sink.
 * Each case ends with no violation recorded by the fake.
 *
 * In the contract build (RDCU_ON_CONTRACT; tests/host/test_logx_ct.c),
 * the controllers' sections of design record 0060, step 2a, with model
 * cores: a golden image; 1, 2 and 32 controllers, with and without the
 * text ring, at every max; the asks refused and the cursors routed; the
 * clear; no part entered with a controller lock held. The ask of step 1
 * that names a controller names a model whose core gives no part.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"
#include "../../src/common/usblogw.h"
/* the ring itself, with its test words (RDCU_LOGX_TEST) */
#define RDCU_LOGX_TEST
#include "../../src/common/usblogx.c"

static int Fails;
static long Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- the sink of the shared layer's formatter ----------------------- */

/* the contract build's sink is the host's line service (usbhsvc.h) */
#define SinkLast    FhLogLast
#define SinkLines   FhLogLines

/* ---- the ring's memory and the model ---------------------------------- */

#define RING_MAX    65536
#define MODEL_MAX   40000
#define POOL_MAX    (8L * 1024L * 1024L)

static char Ring[RING_MAX];
static RDCU_U32 RingSize;

static char *Pool;
static long PoolUsed;
static long RecAt[MODEL_MAX];       /* each record's text in Pool, by index */
static RDCU_U32 RecLen[MODEL_MAX];
static long ModelCount;             /* records put since the base */
static RDCU_U32 ModelBase;          /* the number of record index 0 */
static long ModelFirst;             /* the index of the oldest held */
static RDCU_U32 ModelHeld;          /* bytes held */
static RDCU_U32 ModelWrapped;

static void ModelReset(RDCU_U32 base)
{
    PoolUsed = 0;
    ModelCount = 0;
    ModelBase = base;
    ModelFirst = 0;
    ModelHeld = 0;
    ModelWrapped = 0;
}

static void ModelAddRecord(const char *text, RDCU_U32 len)
{
    if (ModelCount >= MODEL_MAX || PoolUsed + (long)len > POOL_MAX) {
        printf("FAIL the model is full\n");
        exit(2);
    }
    RecAt[ModelCount] = PoolUsed;
    RecLen[ModelCount] = len;
    memcpy(Pool + PoolUsed, text, len);
    PoolUsed += (long)len;
    ModelCount++;
}

/* What a put of text does to the model, as the record says it must. */
static void ModelPut(const char *text)
{
    RDCU_U32 len = (RDCU_U32)strlen(text);
    RDCU_U32 add = (len == 0 || text[len - 1] != '\n') ? 1 : 0;
    RDCU_U32 i, from;
    char tmp[RING_MAX / 4 + 2];

    if (len + add > RingSize / 4) {
        return;
    }
    memcpy(tmp, text, len);
    if (add) {
        tmp[len] = '\n';
    }
    while (ModelHeld + len + add > RingSize) {
        ModelHeld -= RecLen[ModelFirst];
        ModelFirst++;
        ModelWrapped++;
    }
    from = 0;
    for (i = 0; i < len + add; i++) {
        if (tmp[i] == '\n') {
            ModelAddRecord(tmp + from, i + 1 - from);
            from = i + 1;
        }
    }
    ModelHeld += len + add;
}

static void Put(const char *text)
{
    ModelPut(text);
    RdcuLogPut(text);
}

/* The records of numbers first to next - 1 concatenated into out. */
static RDCU_U32 ModelText(RDCU_U32 first, RDCU_U32 next, char *out)
{
    RDCU_U32 n = 0;
    long i = (long)(RDCU_U32)(first - ModelBase);
    long e = (long)(RDCU_U32)(next - ModelBase);

    for (; i < e; i++) {
        memcpy(out + n, Pool + RecAt[i], RecLen[i]);
        n += RecLen[i];
    }
    return n;
}

static RDCU_U32 ModelF(void) { return ModelBase + (RDCU_U32)ModelFirst; }
static RDCU_U32 ModelR(void) { return ModelBase + (RDCU_U32)ModelCount; }

/* ---- the image ---------------------------------------------------------- */

static unsigned char Img[200000];

static RDCU_U32 Rd32(const unsigned char *b, RDCU_U32 off)
{
    return (RDCU_U32)b[off] | ((RDCU_U32)b[off + 1] << 8) | ((RDCU_U32)b[off + 2] << 16) |
        ((RDCU_U32)b[off + 3] << 24);
}

static RDCU_U32 H(int word) { return Rd32(Img, (RDCU_U32)(4 * word)); }
static RDCU_U32 E(int entry, int word) { return Rd32(Img, (RDCU_U32)(64 + 48 * entry + 4 * word)); }

static RDCU_STATUS Export(RDCU_U32 mode, const RDCU_LOG_CURSOR *cur, RDCU_SIZE max, RDCU_SIZE *got)
{
    RDCU_LOG_ASK ask;

    memset(&ask, 0, sizeof(ask));
    ask.Size = sizeof(ask);
    ask.Version = RDCU_LOG_ASK_VERSION;
    ask.Mode = mode;
    ask.Cursors = cur;
    ask.CursorCount = cur != NULL ? 1 : 0;
    memset(Img, 0xCC, sizeof(Img));
    return RdcuLogExport(&ask, Img, max, got);
}

/* The rules every image keeps (record 0037, section 3.2). */
static void CheckImage(RDCU_SIZE got, RDCU_SIZE max)
{
    RDCU_U32 total = H(RDCU_LOGH_TOTAL_BYTES), entries = H(RDCU_LOGH_ENTRIES), i, j;

    CHECK(H(RDCU_LOGH_MAGIC) == RDCU_LOG_MAGIC && memcmp(Img, "RDLX", 4) == 0, "the magic, as bytes RDLX");
    CHECK(H(RDCU_LOGH_VERSION) == 1 && H(RDCU_LOGH_HEADER_BYTES) == 64 && H(RDCU_LOGH_ENTRY_BYTES) == 48 &&
          H(RDCU_LOGH_ENTRIES_AT) == 64, "the header's fixed words");
    CHECK(H(RDCU_LOGH_CONTRACT) == RDCU_CONTRACT_VERSION && H(RDCU_LOGH_CORE) == RDCU_CONTRACT_VERSION,
          "the versions");
    CHECK(H(13) == 0 && H(14) == 0 && H(15) == 0, "the header's last words 0");
    CHECK((RDCU_SIZE)total == got && total <= max, "TotalBytes the count written, within max");
    CHECK(total % 4 == 0, "TotalBytes a multiple of 4");
    if (H(RDCU_LOGH_FLAGS) & RDCU_LOGF_HEADER_ONLY) {
        CHECK(total == 64, "a header alone is 64 bytes");
        return;
    }
    CHECK(total >= 64 + 48 * entries, "the directory inside the image");
    for (i = 0; i < entries; i++) {
        RDCU_U32 off = E((int)i, RDCU_LOGE_OFFSET), n = E((int)i, RDCU_LOGE_BYTES);
        CHECK(off % 4 == 0, "a section 4-aligned");
        CHECK(n == 0 || (off >= 64 + 48 * entries && off + n <= total), "a section inside TotalBytes");
        CHECK(E((int)i, 11) == 0, "an entry's last word 0");
        if (E((int)i, RDCU_LOGE_KIND) == RDCU_LOG_KIND_TEXT) {
            for (j = n; j < ((n + 3) & ~3UL); j++) {
                CHECK(Img[off + j] == 0, "the text's padding zero");
            }
            CHECK(n == 0 || Img[off + n - 1] == '\n', "the text ends a record");
        }
    }
}

static void Setup(RDCU_U32 size)
{
    RdcuLogxForget();
    RingSize = size;
    memset(Ring, 0x55, sizeof(Ring));
    CHECK(RdcuLogSetup(Ring, size) == RDCU_OK, "the set-up");
    ModelReset(0);
}

static RDCU_U32 Rand(void)
{
    static RDCU_U32 s = 12345;
    s = s * 1103515245UL + 12345UL;
    return (s >> 8) & 0xFFFFFFUL;
}

/* A line of len bytes, its LF included, of letters from seed. */
static void MakeLine(char *b, RDCU_U32 len, RDCU_U32 seed)
{
    RDCU_U32 i;

    for (i = 0; i + 1 < len; i++) {
        b[i] = (char)('a' + (seed + i) % 26);
    }
    b[len - 1] = '\n';
    b[len] = 0;
}

static char Want[RING_MAX * 2];
static char Got[RING_MAX * 2];

/* RdcuLogRead's oldest form against the model, with room for all. */
static void CheckHeld(void)
{
    RDCU_U32 n = ModelText(ModelF(), ModelR(), Want);
    RDCU_SIZE g = RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_OLDEST);

    CHECK(g == n && memcmp(Got, Want, n) == 0, "the ring holds the model's records");
}

/* ---- the cases ------------------------------------------------------------ */

static void CaseSetup(void)
{
    RDCU_SIZE got;
    static char small[8192];

    Case = "set-up";
    RdcuLogxForget();
    RdcuLogPut("before\n");
    CHECK(Export(RDCU_LOG_NEWEST, NULL, 4096, &got) == RDCU_OK, "an export with no ring");
    CheckImage(got, 4096);
    CHECK(H(RDCU_LOGH_FLAGS) == RDCU_LOGF_NO_TEXT_RING && H(RDCU_LOGH_ENTRIES) == 1, "no text section");
    CHECK(E(0, RDCU_LOGE_KIND) == RDCU_LOG_KIND_EXPORT_COUNTS && E(0, RDCU_LOGE_OFFSET) == 112 &&
          E(0, RDCU_LOGE_BYTES) == 28 && E(0, RDCU_LOGE_UNITS) == 7, "the counts' entry");
    CHECK(Rd32(Img, 112 + 4 * RDCU_LOGC_RING_BYTES) == 0 && Rd32(Img, 112 + 4 * RDCU_LOGC_REFUSED_NO_RING) == 1,
          "the put before the set-up counted");
    CHECK(got == 140 && H(RDCU_LOGH_NEEDED_BYTES) == 140, "its size");
    CHECK(RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_OLDEST) == 0, "nothing to read");
    CHECK(RdcuLogClear(NULL, 0, RDCU_LOG_CLEAR_TEXT) == RDCU_OK, "a clear with no ring");
    CHECK(RdcuLogSetup(NULL, 4096) == RDCU_E_PARAM, "no memory");
    CHECK(RdcuLogSetup(small, 2048) == RDCU_E_PARAM, "2,048 bytes");
    CHECK(RdcuLogSetup(small, 6144) == RDCU_E_PARAM, "not a power of two");
    CHECK(RdcuLogSetup(small, 131072) == RDCU_E_PARAM, "128 KB");
    CHECK(RdcuLogSetup(Ring, 65536) == RDCU_OK, "64 KB");
    CHECK(RdcuLogSetup(small, 4096) == RDCU_E_BUSY, "a second set-up");
    RdcuLogxForget();
    CHECK(RdcuLogSetup(small, 4096) == RDCU_OK, "4 KB, after the ring is forgotten");
    RdcuLogxForget();
}

static void CaseGolden(void)
{
    RDCU_SIZE got;
    static unsigned char want[196];
    RDCU_U32 i;

    Case = "golden image";
    Setup(4096);
    FhSetClock(1234);
    Put("ab\n");
    Put("c");
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, 4096, &got) == RDCU_OK, "the export");
    memset(want, 0, sizeof(want));
#define W32(off, v) do { want[(off)] = (unsigned char)((v) & 0xFF); want[(off) + 1] = (unsigned char)(((v) >> 8) & 0xFF); \
    want[(off) + 2] = (unsigned char)(((v) >> 16) & 0xFF); want[(off) + 3] = (unsigned char)(((v) >> 24) & 0xFF); } while (0)
    W32(0, 0x584C4452UL); W32(4, 1); W32(8, 64); W32(12, 196); W32(16, 0); W32(20, 48); W32(24, 2); W32(28, 64);
    W32(32, RDCU_CONTRACT_VERSION); W32(36, RDCU_CONTRACT_VERSION); W32(40, 1234); W32(44, 196); W32(48, 2);
    /* the text's entry */
    W32(64, 1); W32(72, 1); W32(80, 160); W32(84, 5); W32(92, 0); W32(96, 2); W32(104, 2);
    /* the counts' entry */
    W32(112, 2); W32(120, 1); W32(128, 168); W32(132, 28); W32(152, 7);
    memcpy(want + 160, "ab\nc\n", 5);
    W32(168, 4096); W32(172, 2);
#undef W32
    CHECK(got == 196, "196 bytes");
    for (i = 0; i < 196; i++) {
        if (Img[i] != want[i]) {
            printf("  byte %lu: %02x, wanted %02x\n", (unsigned long)i, Img[i], want[i]);
            break;
        }
    }
    CHECK(memcmp(Img, want, 196) == 0, "byte for byte");
    CHECK(Img[196] == 0xCC, "nothing written past TotalBytes");
    CheckImage(got, 4096);
    CHECK(FhViolations() == 0, "no violation");
}

static void CaseLimits(void)
{
    static char line[2000];
    RDCU_SIZE got;

    Case = "put limits";
    Setup(4096);
    memset(line, 'x', 1023);
    line[1023] = 0;
    Put(line);                      /* 1,023 and its LF: a quarter */
    memset(line, 'y', 1024);
    line[1024] = 0;
    Put(line);                      /* 1,024 and its LF: refused */
    line[1023] = '\n';
    Put(line);                      /* 1,024 with its LF: a quarter */
    memset(line, 'z', 1025);
    line[1024] = '\n';
    line[1025] = 0;
    Put(line);                      /* 1,025: refused */
    Put("p\nq");
    Put("");
    Put("\n");
    CheckHeld();
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    CHECK(Rd32(Img, E(1, RDCU_LOGE_OFFSET) + 4 * RDCU_LOGC_REFUSED_LONG) == 2, "two refused as too long");
    CHECK(Rd32(Img, E(1, RDCU_LOGE_OFFSET) + 4 * RDCU_LOGC_RECORDS) == 6 && ModelR() == 6, "six records");
    CHECK(E(0, RDCU_LOGE_UNITS) == 6 && E(0, RDCU_LOGE_BYTES) == 1024 + 1024 + 4 + 1 + 1, "the records and bytes served");
    FhSetContext(FH_CTX_INTERRUPT);
    Put("from the interrupt\n");
    FhSetContext(FH_CTX_WORK);
    CheckHeld();
    CHECK(FhViolations() == 0, "no violation");
}

static void CaseRun(RDCU_U32 size, RDCU_U32 base, RDCU_U32 wLo, RDCU_U32 wHi)
{
    static char line[RING_MAX / 4 + 1];
    RDCU_U32 maxLen = size / 4, longest = 0, i, len, n, cut;
    RDCU_SIZE got;
    long k;

    Case = "a long run";
    Setup(size);
    RdcuLogxSetPositions(wLo, wHi, base);
    ModelReset(base);
    for (k = 0; k < 3000; k++) {
        len = 1 + Rand() % (k % 7 == 0 ? maxLen : 200);
        if (len > longest) {
            longest = len;
        }
        MakeLine(line, len, (RDCU_U32)k);
        Put(line);
        if (k % 97 == 0) {
            CheckHeld();
            /* the newest bytes, against the model's concatenation */
            n = ModelText(ModelF(), ModelR(), Want);
            cut = 1 + Rand() % (n + 10);
            got = RdcuLogRead(Got, cut, RDCU_LOG_TEXT_NEWEST_BYTES);
            i = cut < n ? cut : n;
            CHECK(got == i && memcmp(Got, Want + (n - i), i) == 0, "the newest bytes");
            CHECK(n <= size && (ModelWrapped == 0 || n + longest > size), "held more than the size less the longest line");
        }
    }
    CheckHeld();
    CHECK(ModelWrapped > 0, "the run wrapped");
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    CheckImage(got, sizeof(Img));
    CHECK(E(0, RDCU_LOGE_FIRST) == ModelF() && E(0, RDCU_LOGE_NEXT) == ModelR(), "First and Next");
    CHECK(Rd32(Img, E(1, RDCU_LOGE_OFFSET) + 4 * RDCU_LOGC_WRAPPED) == ModelWrapped, "the records given up, counted");
    CHECK(Rd32(Img, E(1, RDCU_LOGE_OFFSET) + 4 * RDCU_LOGC_RECORDS) == ModelR(), "the records, counted");
    /* the oldest form with a small buffer: the oldest whole lines that fit */
    n = ModelText(ModelF(), ModelR(), Want);
    for (cut = 1; cut < 3000; cut += 13) {
        RDCU_U32 w = 0;
        long r = ModelFirst;
        while (r < ModelCount && w + RecLen[r] <= cut) {
            w += RecLen[r];
            r++;
        }
        got = RdcuLogRead(Got, cut, RDCU_LOG_TEXT_OLDEST);
        CHECK(got == w && memcmp(Got, Want, w) == 0, "the oldest whole lines that fit");
    }
    CHECK(FhViolations() == 0, "no violation");
}

static void CaseNewest(void)
{
    static char line[300];
    RDCU_SIZE got;
    RDCU_U32 room, w, nrec, t;
    long k, r;

    Case = "mode 0";
    Setup(4096);
    for (k = 0; k < 200; k++) {
        MakeLine(line, 1 + Rand() % 120, (RDCU_U32)k);
        Put(line);
    }
    for (room = 0; room < 4200; room += 3) {
        CHECK(Export(RDCU_LOG_NEWEST, NULL, 160 + 28 + room, &got) == RDCU_OK, "the export");
        CheckImage(got, 160 + 28 + room);
        w = 0;
        nrec = 0;
        r = ModelCount;
        while (r > ModelFirst && w + RecLen[r - 1] <= ((28UL + room) & ~3UL)) {
            w += RecLen[r - 1];
            r--;
            nrec++;
        }
        t = ModelText(ModelR() - nrec, ModelR(), Want);
        CHECK(E(0, RDCU_LOGE_BYTES) == t && memcmp(Img + 160, Want, t) == 0, "the newest records that fit");
        CHECK(E(0, RDCU_LOGE_FIRST) == ModelR() - nrec && E(0, RDCU_LOGE_NEXT) == ModelR() &&
              E(0, RDCU_LOGE_UNITS) == nrec, "their numbers");
        CHECK(((E(0, RDCU_LOGE_FLAGS) & RDCU_LOGS_CUT_BY_MAX) != 0) == (r > ModelFirst), "CUT_BY_MAX when cut");
        CHECK(H(RDCU_LOGH_NEEDED_BYTES) == 160 + ((ModelHeld + 3) & ~3UL) + 28, "NeededBytes");
    }
    CHECK(FhViolations() == 0, "no violation");
}

static void CaseWalk(void)
{
    static char line[300];
    RDCU_LOG_CURSOR cur;
    RDCU_SIZE got;
    RDCU_U32 max, served = 0, lost = 0, expect, t, total = 0;
    long k;
    int first = 1;

    Case = "walked in pieces";
    Setup(4096);
    cur.Kind = RDCU_LOG_KIND_TEXT;
    cur.Instance = 0;
    cur.Epoch = 0;
    cur.Next = 0;
    for (max = 160 + 4; max < 160 + 3000; max += 37) {
        for (k = 0; k < (long)(Rand() % 12); k++) {
            MakeLine(line, 1 + Rand() % 250, (RDCU_U32)total);
            Put(line);
            total++;
        }
        expect = cur.Next;
        CHECK(Export(first ? RDCU_LOG_FROM_OLDEST : RDCU_LOG_FROM_CURSORS, first ? NULL : &cur, max, &got) == RDCU_OK,
              "the export");
        CheckImage(got, max);
        if (first) {
            expect = ModelF();
            first = 0;
        }
        CHECK(E(0, RDCU_LOGE_FIRST) == expect + E(0, RDCU_LOGE_LOST), "First the cursor plus what was lost");
        t = ModelText(E(0, RDCU_LOGE_FIRST), E(0, RDCU_LOGE_NEXT), Want);
        CHECK(E(0, RDCU_LOGE_BYTES) == t && memcmp(Img + 160, Want, t) == 0, "the records from the cursor");
        CHECK(E(0, RDCU_LOGE_UNITS) == E(0, RDCU_LOGE_NEXT) - E(0, RDCU_LOGE_FIRST), "Units");
        served += E(0, RDCU_LOGE_UNITS);
        lost += E(0, RDCU_LOGE_LOST);
        cur.Next = E(0, RDCU_LOGE_NEXT);
    }
    /* drain the rest */
    for (k = 0; k < 1000 && cur.Next != ModelR(); k++) {
        CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, 600, &got) == RDCU_OK, "the export");
        served += E(0, RDCU_LOGE_UNITS);
        lost += E(0, RDCU_LOGE_LOST);
        cur.Next = E(0, RDCU_LOGE_NEXT);
    }
    CHECK(served + lost == ModelR(), "every record read once or counted lost");
    CHECK(lost > 0 && served > 0, "both seen");
    CHECK(FhViolations() == 0, "no violation");
}

static void ExportCursor(RDCU_U32 epoch, RDCU_U32 next)
{
    RDCU_LOG_CURSOR cur;
    RDCU_SIZE got;

    cur.Kind = RDCU_LOG_KIND_TEXT;
    cur.Instance = 0;
    cur.Epoch = epoch;
    cur.Next = next;
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, sizeof(Img), &got) == RDCU_OK, "the export");
    CheckImage(got, sizeof(Img));
}

static void CaseCursors(void)
{
    static char line[1100];
    RDCU_U32 f, r;
    long k;

    Case = "cursors";
    Setup(4096);
    RdcuLogxSetPositions(0xFFFFF000UL, 7, 0xFFFFFFF0UL);
    ModelReset(0xFFFFFFF0UL);
    for (k = 0; k < 100; k++) {
        MakeLine(line, 100, (RDCU_U32)k);
        Put(line);
    }
    f = ModelF();
    r = ModelR();
    CHECK(f != ModelBase && r == 0x54UL, "wrapped, the numbers across 2^32");
    CheckHeld();
    ExportCursor(0, f + 3);
    CHECK(E(0, RDCU_LOGE_FIRST) == f + 3 && E(0, RDCU_LOGE_LOST) == 0 && E(0, RDCU_LOGE_FLAGS) == 0, "a cursor held");
    ExportCursor(0, f - 5);
    CHECK(E(0, RDCU_LOGE_FIRST) == f && E(0, RDCU_LOGE_LOST) == 5 && E(0, RDCU_LOGE_FLAGS) == 0, "behind: Lost 5");
    ExportCursor(0, r);
    CHECK(E(0, RDCU_LOGE_FIRST) == r && E(0, RDCU_LOGE_NEXT) == r && E(0, RDCU_LOGE_BYTES) == 0 &&
          E(0, RDCU_LOGE_LOST) == 0 && E(0, RDCU_LOGE_FLAGS) == 0, "at Next: empty");
    ExportCursor(0, r + 1);
    CHECK(E(0, RDCU_LOGE_FIRST) == f && E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_FUTURE && E(0, RDCU_LOGE_LOST) == 0,
          "one ahead: FUTURE");
    ExportCursor(0, (RDCU_U32)(r + 0x80000000UL));
    CHECK(E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_FUTURE, "2^31 ahead: FUTURE");
    ExportCursor(0, (RDCU_U32)(r - 0x7FFFFFFFUL));
    CHECK(E(0, RDCU_LOGE_FLAGS) == 0 && E(0, RDCU_LOGE_LOST) == (RDCU_U32)(f - (RDCU_U32)(r - 0x7FFFFFFFUL)), "2^31 - 1 behind: lost");
    ExportCursor(1, f + 3);
    CHECK(E(0, RDCU_LOGE_FIRST) == f && E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_RESTARTED && E(0, RDCU_LOGE_LOST) == 0,
          "another epoch: RESTARTED");
    CHECK(E(0, RDCU_LOGE_NEXT) == r, "served whole");
    /* a clear in the gap */
    CHECK(RdcuLogClear(NULL, 0, RDCU_LOG_CLEAR_TEXT) == RDCU_OK, "the clear");
    ModelFirst = ModelCount;
    ModelHeld = 0;
    Put("after\n");
    ExportCursor(0, f + 3);
    CHECK(E(0, RDCU_LOGE_FIRST) == r && E(0, RDCU_LOGE_LOST) == r - (f + 3) &&
          E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_CLEARED && E(0, RDCU_LOGE_UNITS) == 1, "a clear in the gap: CLEARED");
    ExportCursor(0, r);
    CHECK(E(0, RDCU_LOGE_FLAGS) == 0 && E(0, RDCU_LOGE_UNITS) == 1, "a cursor at the clear: no flag");
    CHECK(Rd32(Img, E(1, RDCU_LOGE_OFFSET) + 4 * RDCU_LOGC_CLEARS) == 1, "the clear counted");
    /* a clear 2^31 records back or more is past the horizon: a cursor
       behind the oldest held, but after the clear, is not told CLEARED */
    Setup(4096);
    CHECK(RdcuLogClear(NULL, 0, RDCU_LOG_CLEAR_TEXT) == RDCU_OK, "a clear at record 0");
    RdcuLogxSkipRecords(0x90000000UL - 1);
    Put("z\n");
    ExportCursor(0, 0x8FFFFFD3UL);
    CHECK(E(0, RDCU_LOGE_FLAGS) == 0 && E(0, RDCU_LOGE_LOST) == 0x8FFFFFFFUL - 0x8FFFFFD3UL,
          "a cursor 45 behind, the clear long before it: no CLEARED");
    CheckHeld();
    CHECK(FhViolations() == 0, "no violation");
}

/* ---- writers injected through the fake's exchange hook ---------------- */

static int HookAcquires;        /* the reader's takes of the lock seen */
static int HookAt;              /* inject before this take (counted from 1) */
static int HookEvery;           /* and at every take after it that is a second look */
static int HookWhat;
static int HookRuns;
static int InHook;
static volatile RDCU_U32 *LockWord;

#define INJ_SMALL       1       /* one short line: overwrites nothing */
#define INJ_FRONT       2       /* lines enough to give up the oldest few */
#define INJ_ALL         3       /* more than the ring */
#define INJ_CLEAR       4
#define INJ_LAP         5       /* 2^32 bytes: the same positions, the letters changed */
#define INJ_PUT_HELD    6       /* a put while the reader holds the ring */

static void Inject(void)
{
    static char line[300];
    int i;

    HookRuns++;
    switch (HookWhat) {
    case INJ_SMALL:
        Put("s\n");
        break;
    case INJ_FRONT:
        for (i = 0; i < 3; i++) {
            MakeLine(line, 100, 77);
            Put(line);
        }
        break;
    case INJ_ALL:
        for (i = 0; i < 50; i++) {
            MakeLine(line, 120, 1000 + (RDCU_U32)i);
            Put(line);
        }
        break;
    case INJ_CLEAR:
        (void)RdcuLogClear(NULL, 0, RDCU_LOG_CLEAR_TEXT);
        ModelFirst = ModelCount;
        ModelHeld = 0;
        break;
    case INJ_LAP: {
        RDCU_U32 j;
        long r;
        RdcuLogxAddLap();
        for (j = 0; j < RingSize; j++) {
            if (Ring[j] >= 'a' && Ring[j] <= 'z') {
                Ring[j] = (char)(Ring[j] - 'a' + 'A');
            }
        }
        for (r = 0; r < (long)PoolUsed; r++) {
            if (Pool[r] >= 'a' && Pool[r] <= 'z') {
                Pool[r] = (char)(Pool[r] - 'a' + 'A');
            }
        }
        break;
    }
    case INJ_PUT_HELD:
        RdcuLogPut("refused\n");
        break;
    }
}

static void Hook(volatile RDCU_U32 *p, RDCU_U32 value, void *context)
{
    (void)context;
    if (InHook || p != LockWord) {
        return;
    }
    InHook = 1;
    if (HookWhat == INJ_PUT_HELD) {
        if (value == 0 && HookRuns == 0) {
            Inject();           /* the reader holds the ring here */
        }
    } else if (value == 1) {
        HookAcquires++;
        if (HookAcquires == HookAt || (HookEvery && HookAcquires > HookAt && HookAcquires % 2 == 0)) {
            Inject();
        }
    }
    InHook = 0;
}

static void Arm(int what, int at, int every)
{
    HookAcquires = 0;
    HookAt = at;
    HookEvery = every;
    HookWhat = what;
    HookRuns = 0;
    InHook = 0;
    LockWord = RdcuLogxLockWord();
    FhXchgHook = Hook;
    FhXchgHookContext = NULL;
}

static void Disarm(void)
{
    FhXchgHook = NULL;
}

static void Fill(int lines)
{
    static char line[300];
    int k;

    for (k = 0; k < lines; k++) {
        MakeLine(line, 100, (RDCU_U32)k);
        Put(line);
    }
}

static void CaseInjected(void)
{
    RDCU_SIZE got;
    RDCU_U32 f1, r1, t;
    RDCU_LOG_CURSOR cur;

    Case = "writers between the looks";
    /* nothing overwritten: the answer is the first look's */
    Setup(4096);
    Fill(10);
    r1 = ModelR();
    Arm(INJ_SMALL, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 1 && E(0, RDCU_LOGE_FIRST) == 0 && E(0, RDCU_LOGE_NEXT) == r1 &&
          E(0, RDCU_LOGE_LOST) == 0 && E(0, RDCU_LOGE_FLAGS) == 0, "a writer that overwrote nothing");
    t = ModelText(0, r1, Want);
    CHECK(E(0, RDCU_LOGE_BYTES) == t && memcmp(Img + 160, Want, t) == 0, "the first look's records");

    /* the copy's front overwritten: kept from T2, numbered from F2 */
    Setup(4096);
    Fill(40);
    f1 = ModelF();
    r1 = ModelR();
    Arm(INJ_FRONT, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 1 && ModelF() > f1, "the writer gave up records");
    CHECK(E(0, RDCU_LOGE_FIRST) == ModelF() && E(0, RDCU_LOGE_NEXT) == r1 &&
          E(0, RDCU_LOGE_LOST) == 0, "the front dropped; no cursor, nothing counted lost");
    t = ModelText(ModelF(), r1, Want);
    CHECK(E(0, RDCU_LOGE_BYTES) == t && memcmp(Img + 160, Want, t) == 0, "the records from T2");
    CheckImage(got, sizeof(Img));

    /* the same against cursors: one held counts the records dropped, one
       of another epoch and one ahead of the log count none */
    cur.Kind = RDCU_LOG_KIND_TEXT;
    cur.Instance = 0;
    cur.Epoch = 0;
    Setup(4096);
    Fill(40);
    f1 = ModelF();
    cur.Next = f1;
    Arm(INJ_FRONT, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(E(0, RDCU_LOGE_FIRST) == ModelF() && E(0, RDCU_LOGE_LOST) == ModelF() - f1 && E(0, RDCU_LOGE_FLAGS) == 0,
          "a cursor held: the records dropped counted lost");
    Setup(4096);
    Fill(40);
    cur.Epoch = 1;
    Arm(INJ_FRONT, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(E(0, RDCU_LOGE_FIRST) == ModelF() && E(0, RDCU_LOGE_LOST) == 0 && E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_RESTARTED,
          "another epoch: nothing counted lost");
    Setup(4096);
    Fill(40);
    cur.Epoch = 0;
    cur.Next = ModelR() + 1;
    Arm(INJ_FRONT, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(E(0, RDCU_LOGE_FIRST) == ModelF() && E(0, RDCU_LOGE_LOST) == 0 && E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_FUTURE,
          "ahead of the log: nothing counted lost");

    /* the newest bytes of a ring empty at the first look: answered 0 at
       once, whatever is written after it */
    Setup(4096);
    Arm(INJ_ALL, 2, 0);
    CHECK(RdcuLogRead(Got, 100, RDCU_LOG_TEXT_NEWEST_BYTES) == 0 && HookAcquires == 1 && HookRuns == 0,
          "an empty ring: 0, no second look");
    Disarm();

    /* the whole copy overwritten: discarded, read again */
    Setup(4096);
    Fill(40);
    Arm(INJ_ALL, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 1 && HookAcquires == 4, "read again once");
    CHECK(E(0, RDCU_LOGE_FIRST) == ModelF() && E(0, RDCU_LOGE_NEXT) == ModelR() && E(0, RDCU_LOGE_FLAGS) == 0,
          "the answer of the second read");
    t = ModelText(ModelF(), ModelR(), Want);
    CHECK(E(0, RDCU_LOGE_BYTES) == t && memcmp(Img + 160, Want, t) == 0, "its records");

    /* the walk's bytes overwritten: a cursor inside, the walk below W2 - S */
    Setup(4096);
    Fill(40);
    cur.Kind = RDCU_LOG_KIND_TEXT;
    cur.Instance = 0;
    cur.Epoch = 0;
    cur.Next = ModelF() + 2;
    Arm(INJ_FRONT, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, 160 + 28 + 400, &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 1 && HookAcquires == 4, "the walk's bytes overwritten: read again");
    CHECK(E(0, RDCU_LOGE_FIRST) == ModelF() && E(0, RDCU_LOGE_LOST) == ModelF() - (cur.Next),
          "served from the oldest held, the gap lost");
    t = ModelText(E(0, RDCU_LOGE_FIRST), E(0, RDCU_LOGE_NEXT), Want);
    CHECK(E(0, RDCU_LOGE_BYTES) == t && memcmp(Img + 160, Want, t) == 0 && E(0, RDCU_LOGE_UNITS) == 4,
          "four records in the room");

    /* an empty selection reached by a walk: no room for the cursor's record */
    Setup(4096);
    Fill(10);
    cur.Next = 5;
    Arm(INJ_SMALL, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, 160 + 28 + 40, &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 1 && HookAcquires == 2, "checked by a second look");
    CHECK(E(0, RDCU_LOGE_BYTES) == 0 && E(0, RDCU_LOGE_FIRST) == 5 && E(0, RDCU_LOGE_NEXT) == 5 &&
          E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_CUT_BY_MAX, "empty, CUT_BY_MAX");
    /* the same at the oldest held: answered at once, one look */
    cur.Next = 0;
    Arm(INJ_SMALL, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, 160 + 28 + 40, &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 0 && HookAcquires == 1, "no room at the oldest: no second look");
    CHECK(E(0, RDCU_LOGE_BYTES) == 0 && E(0, RDCU_LOGE_FIRST) == 0 && E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_CUT_BY_MAX,
          "empty, CUT_BY_MAX");

    /* a clear between the looks */
    Setup(4096);
    Fill(10);
    cur.Next = 2;
    Arm(INJ_CLEAR, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 1 && HookAcquires == 3, "read again after the clear");
    CHECK(E(0, RDCU_LOGE_BYTES) == 0 && E(0, RDCU_LOGE_FIRST) == 10 && E(0, RDCU_LOGE_LOST) == 8 &&
          E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_CLEARED, "the clear's answer");

    /* a clear between the looks of an empty selection reached by a walk */
    Setup(4096);
    Fill(10);
    cur.Next = 5;
    Arm(INJ_CLEAR, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, 160 + 28 + 40, &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 1 && HookAcquires == 3, "the empty selection read again after the clear");
    CHECK(E(0, RDCU_LOGE_BYTES) == 0 && E(0, RDCU_LOGE_FIRST) == 10 && E(0, RDCU_LOGE_LOST) == 5 &&
          E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_CLEARED, "the clear's answer");
    /* and of the newest bytes */
    Fill(10);
    Arm(INJ_CLEAR, 2, 0);
    CHECK(RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_NEWEST_BYTES) == 0 && HookAcquires == 3,
          "the newest bytes read again after a clear: nothing held");
    Disarm();

    /* the newest bytes with their front overwritten between the looks */
    Setup(4096);
    Fill(40);
    t = ModelText(ModelF(), ModelR(), Want);
    Arm(INJ_FRONT, 2, 0);
    got = RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_NEWEST_BYTES);
    Disarm();
    CHECK(t == 4000 && HookRuns == 1, "a full ring, a writer of 300 bytes");
    CHECK(got == 4000 - 204 && memcmp(Got, Want + 204, got) == 0, "the bytes below W2 less the size dropped");

    /* a lap of exactly 2^32 bytes between the looks */
    Setup(4096);
    Fill(40);
    Arm(INJ_LAP, 2, 0);
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    t = ModelText(ModelF(), ModelR(), Want);
    CHECK(HookRuns == 1 && HookAcquires == 4, "the lap seen: read again");
    CHECK(E(0, RDCU_LOGE_BYTES) == t && memcmp(Img + 160, Want, t) == 0, "the bytes after the lap");
    got = RdcuLogRead(Got, 500, RDCU_LOG_TEXT_NEWEST_BYTES);
    CHECK(got == 500 && memcmp(Got, Want + t - 500, 500) == 0, "the newest bytes after it");

    /* a writer at every second look: BUSY after two discards */
    Setup(4096);
    Fill(40);
    cur.Next = ModelF() + 1;
    Arm(INJ_ALL, 2, 1);
    CHECK(Export(RDCU_LOG_FROM_CURSORS, &cur, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 3, "three tries");
    CHECK(E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_BUSY && E(0, RDCU_LOGE_BYTES) == 0 && E(0, RDCU_LOGE_UNITS) == 0 &&
          E(0, RDCU_LOGE_LOST) == 0 && E(0, RDCU_LOGE_FIRST) == cur.Next && E(0, RDCU_LOGE_NEXT) == cur.Next,
          "BUSY with the cursor given back");
    CHECK(H(RDCU_LOGH_NEEDED_BYTES) == 160 + 4096 + 28, "BUSY after the discards: NeededBytes the bound");
    CheckImage(got, sizeof(Img));
    Arm(INJ_ALL, 2, 1);
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_BUSY && E(0, RDCU_LOGE_FIRST) == 0 && E(0, RDCU_LOGE_NEXT) == 0,
          "BUSY with no cursor: First and Next 0");
    Arm(INJ_ALL, 2, 1);
    CHECK(RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_NEWEST_BYTES) == 0, "the newest bytes busy: 0");
    Disarm();

    /* a put while the reader holds the ring */
    Setup(4096);
    Fill(3);
    Arm(INJ_PUT_HELD, 0, 0);
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    Disarm();
    CHECK(HookRuns == 1, "the put made");
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    CHECK(Rd32(Img, E(1, RDCU_LOGE_OFFSET) + 4 * RDCU_LOGC_REFUSED_BUSY) == 1 && E(0, RDCU_LOGE_UNITS) == 3,
          "refused and counted, not in the ring");

    /* the ring held through every try */
    *RdcuLogxLockWord() = 1;
    RdcuLogPut("held\n");
    CHECK(Export(RDCU_LOG_NEWEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    CHECK(E(0, RDCU_LOGE_FLAGS) == RDCU_LOGS_BUSY && E(0, RDCU_LOGE_BYTES) == 0, "BUSY");
    CHECK(H(RDCU_LOGH_NEEDED_BYTES) == 160 + 4096 + 28, "BUSY: NeededBytes the bound of a whole ring");
    CHECK(Export(RDCU_LOG_NEWEST, NULL, 100, &got) == RDCU_OK && H(RDCU_LOGH_FLAGS) == RDCU_LOGF_HEADER_ONLY &&
          H(RDCU_LOGH_NEEDED_BYTES) == 160 + 4096 + 28, "BUSY, the header alone: the same bound");
    CHECK(RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_OLDEST) == 0, "the oldest lines busy: 0");
    CHECK(RdcuLogClear(NULL, 0, RDCU_LOG_CLEAR_TEXT) == RDCU_E_BUSY, "the clear busy");
    *RdcuLogxLockWord() = 0;
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the export");
    CHECK(Rd32(Img, E(1, RDCU_LOGE_OFFSET) + 4 * RDCU_LOGC_REFUSED_BUSY) == 2 && E(0, RDCU_LOGE_UNITS) == 3,
          "the put refused and counted");
    CHECK(FhViolations() == 0, "no violation");
}

static void CaseSizes(void)
{
    RDCU_SIZE got, max;
    RDCU_U32 needed;
    static char line[300];
    long k;

    Case = "every max";
    Setup(4096);
    for (k = 0; k < 30; k++) {
        MakeLine(line, 1 + Rand() % 60, (RDCU_U32)k);
        Put(line);
    }
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, 63, &got) == RDCU_E_PARAM && got == 0, "below 64: refused");
    CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &got) == RDCU_OK, "the whole");
    needed = H(RDCU_LOGH_NEEDED_BYTES);
    CHECK(got == needed && needed == 160 + ((ModelHeld + 3) & ~3UL) + 28, "NeededBytes the whole");
    for (max = 64; max <= needed + 8; max++) {
        RDCU_U32 hf;
        CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, max, &got) == RDCU_OK, "the export");
        CheckImage(got, max);
        hf = H(RDCU_LOGH_FLAGS);
        CHECK(H(RDCU_LOGH_NEEDED_BYTES) == needed && H(RDCU_LOGH_ENTRIES) == 2, "NeededBytes and Entries");
        if (max < 160) {
            CHECK(hf == RDCU_LOGF_HEADER_ONLY && got == 64, "the header alone");
        } else if (max < needed) {
            CHECK(hf == RDCU_LOGF_CUT_BY_MAX, "CUT_BY_MAX");
            CHECK(E(0, RDCU_LOGE_FIRST) == ModelF(), "from the oldest");
            if (E(1, RDCU_LOGE_FLAGS) == RDCU_LOGS_CUT_BY_MAX) {
                CHECK(E(1, RDCU_LOGE_OFFSET) == 0 && E(1, RDCU_LOGE_BYTES) == 0 && E(1, RDCU_LOGE_UNITS) == 0,
                      "the counts left out whole");
            }
        } else {
            CHECK(hf == 0 && got == needed, "whole");
        }
    }
    {
        /* a buffer of exactly 64 bytes: the header alone, nothing past it */
        RDCU_LOG_ASK ask;
        unsigned char *small = (unsigned char *)malloc(64);
        memset(&ask, 0, sizeof(ask));
        ask.Size = sizeof(ask);
        ask.Version = RDCU_LOG_ASK_VERSION;
        ask.Mode = RDCU_LOG_NEWEST;
        CHECK(small != NULL && RdcuLogExport(&ask, small, 64, &got) == RDCU_OK && got == 64 &&
              Rd32(small, 4 * RDCU_LOGH_FLAGS) == RDCU_LOGF_HEADER_ONLY &&
              Rd32(small, 4 * RDCU_LOGH_NEEDED_BYTES) == needed, "a 64-byte buffer");
        free(small);
    }
    CHECK(FhViolations() == 0, "no violation");
}

/* ---- the controllers' sections (design record 0060, step 2a) --------- */

/* A model controller: its head first, a fake host of its own (its lock),
   a seed its words are made from, what its part and clear saw. The model
   cores: none with no part, one with a part of one entry and no notes,
   four with a part of four entries and notes. Entry k of a part is a
   words section of 2 + k words, word w of it seed * 1000 + k * 100 + w,
   left out whole when it does not fit, of kind 100 + k, its epoch the
   seed. */
#define MC_MAX 40

typedef struct ModelCtl {
    RDCU_CTL_HEAD   Head;
    struct RdcuHost Host;
    RDCU_U32        Seed;
    int             Parts;
    int             Clears;
    RDCU_LOG_PART   Last;
} MODEL_CTL;

static MODEL_CTL Mc[MC_MAX];
static RDCU_CTL *McCtl[MC_MAX];
static RDCU_U32 McIdx[MC_MAX];
static RDCU_CORE CoreNone, CoreOne, CoreFour;
static int PartBad;             /* a part or clear entered with a lock held */
static int PartUnbalanced;      /* a part or clear that left a lock held */

static RDCU_U32 MWords(RDCU_U32 k)
{
    return 2UL + k;
}

static RDCU_U32 MWord(RDCU_U32 seed, RDCU_U32 k, RDCU_U32 w)
{
    return seed * 1000UL + k * 100UL + w;
}

static RDCU_STATUS MPart(RDCU_CTL *ctl, RDCU_LOG_PART *p)
{
    MODEL_CTL *m = (MODEL_CTL *)(void *)ctl;
    RDCU_U32 n = RDCU_CTL_CORE(ctl)->LogEntries;
    RDCU_LOGW_ENTRY en;
    RDCU_TOKEN tok;
    RDCU_U32 k, w, need, at = p->At;

    m->Parts++;
    m->Last = *p;
    if (FhCtlHeld() != 0) {
        PartBad++;
    }
    tok = RdcuSvcCtlLock(&m->Host);
    p->Needed = 0;
    p->Cut = 0;
    for (k = 0; k < n; k++) {
        p->Needed += MWords(k) * 4UL;
    }
    if (p->Image != RDCU_NULL) {
        for (k = 0; k < n; k++) {
            need = MWords(k) * 4UL;
            en.Kind = 100UL + k;
            en.Instance = p->Instance;
            en.Version = 1;
            en.Flags = 0;
            en.Offset = en.Bytes = en.First = en.Next = en.Lost = en.Units = 0;
            en.Epoch = m->Seed;
            if (at <= p->Max && p->Max - at >= need) {
                for (w = 0; w < MWords(k); w++) {
                    RdcuLogwPut32(p->Image, at + 4 * w, MWord(m->Seed, k, w));
                }
                en.Offset = at;
                en.Bytes = need;
                en.Units = MWords(k);
                at += need;
            } else {
                en.Flags = RDCU_LOGS_CUT_BY_MAX;
                p->Cut = 1;
            }
            RdcuLogwEntry(p->Image, p->EntryAt + 48 * k, &en);
        }
    }
    p->End = at;
    RdcuSvcCtlUnlock(&m->Host, tok);
    if (FhCtlHeld() != 0) {
        PartUnbalanced++;
    }
    return RDCU_OK;
}

static RDCU_STATUS MClear(RDCU_CTL *ctl)
{
    MODEL_CTL *m = (MODEL_CTL *)(void *)ctl;
    RDCU_TOKEN tok;

    if (FhCtlHeld() != 0) {
        PartBad++;
    }
    tok = RdcuSvcCtlLock(&m->Host);
    m->Clears++;
    RdcuSvcCtlUnlock(&m->Host, tok);
    return RDCU_OK;
}

static void McInit(void)
{
    int i;

    memset(&CoreNone, 0, sizeof(CoreNone));
    memset(&CoreOne, 0, sizeof(CoreOne));
    memset(&CoreFour, 0, sizeof(CoreFour));
    CoreOne.LogEntries = 1;
    CoreOne.LogPart = MPart;
    CoreFour.LogEntries = 4;
    CoreFour.LogPart = MPart;
    CoreFour.LogClear = MClear;
    /* the notes are the xHCI core's part's (record 0072, section 4) */
    CoreFour.Class = RDCU_PCI_CLASS_XHCI;
    CoreOne.Class = RDCU_PCI_CLASS_UHCI;
    for (i = 0; i < MC_MAX; i++) {
        memset(&Mc[i], 0, sizeof(Mc[i]));
        FhHostInit(&Mc[i].Host);
        Mc[i].Head.Core = (i % 3 == 1) ? &CoreFour : &CoreOne;
        Mc[i].Seed = 11UL + (RDCU_U32)i;
        McCtl[i] = (RDCU_CTL *)(void *)&Mc[i].Head;
        McIdx[i] = 40UL + 3UL * (RDCU_U32)i;
    }
    PartBad = PartUnbalanced = 0;
}

static RDCU_STATUS ExportCtl(RDCU_U32 mode, RDCU_U32 n, RDCU_CTL **ctls, const RDCU_U32 *idx,
                             const RDCU_LOG_CURSOR *cur, RDCU_U32 ncur, RDCU_SIZE max, RDCU_SIZE *got)
{
    RDCU_LOG_ASK ask;

    memset(&ask, 0, sizeof(ask));
    ask.Size = sizeof(ask);
    ask.Version = RDCU_LOG_ASK_VERSION;
    ask.Mode = mode;
    ask.CtlCount = n;
    ask.Ctls = (RDCU_CTL *const *)ctls;
    ask.Instances = idx;
    ask.Cursors = cur;
    ask.CursorCount = ncur;
    return RdcuLogExport(&ask, Img, max, got);
}

/* What the controllers' sections of an answer must be, composed apart:
   the n controllers from McCtl's first, their sections from at, their
   entries from e, room max. Returns the offset past them; *needed their
   bytes whole; *cut whether one was left out. */
static unsigned char Ref[200000];

static RDCU_U32 RefCtls(RDCU_U32 n, RDCU_U32 e, RDCU_U32 at, RDCU_U32 max, RDCU_U32 *needed, int *cut)
{
    RDCU_U32 i, k, w, need;

    *needed = 0;
    *cut = 0;
    for (i = 0; i < n; i++) {
        for (k = 0; k < RDCU_CTL_CORE(McCtl[i])->LogEntries; k++) {
            need = MWords(k) * 4UL;
            *needed += need;
            memset(Ref + e, 0, 48);
            RdcuLogwPut32(Ref, e, 100UL + k);
            RdcuLogwPut32(Ref, e + 4, McIdx[i]);
            RdcuLogwPut32(Ref, e + 8, 1);
            RdcuLogwPut32(Ref, e + 24, Mc[i].Seed);
            if (at <= max && max - at >= need) {
                for (w = 0; w < MWords(k); w++) {
                    RdcuLogwPut32(Ref, at + 4 * w, MWord(Mc[i].Seed, k, w));
                }
                RdcuLogwPut32(Ref, e + 16, at);
                RdcuLogwPut32(Ref, e + 20, need);
                RdcuLogwPut32(Ref, e + 40, MWords(k));
                at += need;
            } else {
                RdcuLogwPut32(Ref, e + 12, RDCU_LOGS_CUT_BY_MAX);
                *cut = 1;
            }
            e += 48;
        }
    }
    return at;
}

/* A hand-made image: no text ring, one controller of one entry. */
static void CaseCtlGolden(void)
{
    static const RDCU_U32 golden[49] = {
        0x584C4452UL, 1, 64, 196, RDCU_LOGF_NO_TEXT_RING, 48, 2, 64,
        RDCU_CONTRACT_VERSION, RDCU_CONTRACT_VERSION, 1234, 196, 0, 0, 0, 0,
        /* the export's counts' entry, then the controller's */
        2, 0, 1, 0, 160, 28, 0, 0, 0, 0, 7, 0,
        100, 9, 1, 0, 188, 8, 7, 0, 0, 0, 2, 0,
        /* the counts: no ring, nothing put */
        0, 0, 0, 0, 0, 0, 0,
        /* the controller's one section */
        7000, 7001
    };
    RDCU_SIZE got = 0;
    RDCU_U32 idx = 9;
    RDCU_CTL *one;
    int i;

    Case = "controllers: a golden image";
    RdcuLogxForget();
    McInit();
    Mc[0].Head.Core = &CoreOne;
    Mc[0].Seed = 7;
    one = McCtl[0];
    FhSetClock(1234);
    memset(Img, 0xCC, 400);
    CHECK(ExportCtl(RDCU_LOG_NEWEST, 1, &one, &idx, NULL, 0, 4096, &got) == RDCU_OK && got == 196, "196 bytes");
    for (i = 0; i < 49; i++) {
        CHECK(Rd32(Img, (RDCU_U32)(4 * i)) == golden[i], "word by word");
    }
    CHECK(Img[196] == 0xCC, "nothing past the answer");
    CHECK(Mc[0].Parts == 1 && PartBad == 0 && PartUnbalanced == 0 && FhCtlHeld() == 0, "one part call, its own lock");
    FhSetClock(0);
    CHECK(FhViolations() == 0, "no violation");
}

/* 1, 2 and 32 controllers of both model cores, with no ring and with one:
   every max from 64 to the whole answer. */
static void CaseCtlMany(RDCU_U32 n, int ring)
{
    RDCU_SIZE got, whole, gotText;
    RDCU_U32 entries, dirEnd, need, ctlNeed, end, mx, i, textBytes, textOff, at, k;
    int cut;
    static unsigned char text[8192];

    Case = ring ? "controllers with the text ring" : "controllers, no text ring";
    McInit();
    RdcuLogxForget();
    if (ring) {
        Setup(4096);
        Fill(40);
    }
    entries = (ring ? 2UL : 1UL);
    for (i = 0; i < n; i++) {
        entries += RDCU_CTL_CORE(McCtl[i])->LogEntries;
    }
    dirEnd = 64UL + 48UL * entries;
    /* the text alone, as step 1 serves it whole */
    textBytes = 0;
    if (ring) {
        CHECK(Export(RDCU_LOG_FROM_OLDEST, NULL, sizeof(Img), &gotText) == RDCU_OK, "the text alone");
        textBytes = E(0, RDCU_LOGE_BYTES);
        memcpy(text, Img + E(0, RDCU_LOGE_OFFSET), textBytes);
    }
    CHECK(ExportCtl(RDCU_LOG_FROM_OLDEST, n, McCtl, McIdx, NULL, 0, sizeof(Img), &whole) == RDCU_OK, "whole");
    CHECK(H(RDCU_LOGH_ENTRIES) == entries && H(RDCU_LOGH_TOTAL_BYTES) == whole &&
          H(RDCU_LOGH_NEEDED_BYTES) == whole, "the whole answer's size and entries");
    CHECK((H(RDCU_LOGH_FLAGS) & (RDCU_LOGF_HEADER_ONLY | RDCU_LOGF_CUT_BY_MAX)) == 0, "nothing cut");
    textOff = dirEnd;
    at = dirEnd + ((textBytes + 3UL) & ~3UL) + 28UL;
    end = RefCtls(n, 64UL + 48UL * (ring ? 2UL : 1UL), at, 0xFFFFFFFFUL, &ctlNeed, &cut);
    CHECK(end == whole && cut == 0, "the controllers' sections after the counts");
    CHECK(memcmp(Img + 64 + 48 * (ring ? 2 : 1), Ref + 64 + 48 * (ring ? 2 : 1), 48 * (entries - (ring ? 2 : 1))) == 0,
          "the controllers' entries");
    CHECK(memcmp(Img + at, Ref + at, end - at) == 0, "the controllers' sections, byte for byte");
    if (ring) {
        CHECK(E(0, RDCU_LOGE_OFFSET) == textOff && E(0, RDCU_LOGE_BYTES) == textBytes &&
              memcmp(Img + textOff, text, textBytes) == 0, "the text section as step 1 serves it");
    }
    for (i = 0; i < n; i++) {
        CHECK(Mc[i].Parts == 1, "each part called once");
    }
    for (mx = 64; mx <= (RDCU_U32)whole; mx++) {
        for (i = 0; i < n; i++) {
            Mc[i].Parts = 0;
        }
        memset(Img, 0xCC, (size_t)whole + 8);
        CHECK(ExportCtl(RDCU_LOG_FROM_OLDEST, n, McCtl, McIdx, NULL, 0, mx, &got) == RDCU_OK, "answered");
        CHECK(got <= mx && H(RDCU_LOGH_TOTAL_BYTES) == got && H(RDCU_LOGH_NEEDED_BYTES) == whole,
              "within max, NeededBytes exact");
        CHECK(Img[got] == 0xCC, "nothing past the answer");
        CHECK(H(RDCU_LOGH_ENTRIES) == entries, "Entries a whole answer's");
        for (i = 0; i < n; i++) {
            CHECK(Mc[i].Parts == 1 && Mc[i].Last.Mode == RDCU_LOG_FROM_OLDEST && Mc[i].Last.Instance == McIdx[i],
                  "each part asked once, its mode and index given");
        }
        if (mx < dirEnd) {
            CHECK(got == 64 && (H(RDCU_LOGH_FLAGS) & RDCU_LOGF_HEADER_ONLY) != 0, "the header alone");
            for (i = 0; i < n; i++) {
                CHECK(Mc[i].Last.Image == RDCU_NULL, "the parts asked with no room");
            }
            continue;
        }
        CHECK((H(RDCU_LOGH_FLAGS) & RDCU_LOGF_HEADER_ONLY) == 0, "the directory whole");
        CHECK(((H(RDCU_LOGH_FLAGS) & RDCU_LOGF_CUT_BY_MAX) != 0) == (got < whole), "CUT_BY_MAX when short");
        /* the controllers' sections from where the counts ended */
        k = 64UL + 48UL * (ring ? 2UL : 1UL);
        at = E(ring ? 1 : 0, RDCU_LOGE_BYTES) != 0 ? E(ring ? 1 : 0, RDCU_LOGE_OFFSET) + 28UL
             : (ring ? E(0, RDCU_LOGE_OFFSET) + ((E(0, RDCU_LOGE_BYTES) + 3UL) & ~3UL) : dirEnd);
        CHECK(Mc[0].Last.At == at && Mc[0].Last.EntryAt == k && Mc[0].Last.Max == mx, "the first part's place");
        end = RefCtls(n, k, at, mx, &need, &cut);
        CHECK(end == got && need == ctlNeed, "the controllers' end and need");
        CHECK(memcmp(Img + k, Ref + k, 48 * (entries - (ring ? 2 : 1))) == 0, "the controllers' entries");
        CHECK(memcmp(Img + at, Ref + at, end - at) == 0, "the controllers' sections");
    }
    CHECK(PartBad == 0 && PartUnbalanced == 0 && FhCtlHeld() == 0, "never two controller locks, none left");
    CHECK(FhViolations() == 0, "no violation");
}

static void CaseCtlAsks(void)
{
    RDCU_LOG_CURSOR cur[4];
    RDCU_CTL *ctls[3];
    RDCU_U32 idx[3];
    RDCU_SIZE got = 99;
    int i;

    Case = "controllers: the asks";
    McInit();
    Setup(4096);
    Put("a line\n");
    ctls[0] = McCtl[0];     /* one entry, no notes */
    ctls[1] = McCtl[1];     /* four entries, notes */
    ctls[2] = McCtl[2];
    idx[0] = 1;
    idx[1] = 2;
    idx[2] = 3;
    CHECK(ExportCtl(RDCU_LOG_NEWEST, 3, ctls, NULL, NULL, 0, 4096, &got) == RDCU_E_PARAM && got == 0, "no indexes");
    CHECK(ExportCtl(RDCU_LOG_NEWEST, 3, NULL, idx, NULL, 0, 4096, &got) == RDCU_E_PARAM, "no controllers");
    ctls[2] = NULL;
    CHECK(ExportCtl(RDCU_LOG_NEWEST, 3, ctls, idx, NULL, 0, 4096, &got) == RDCU_E_PARAM, "a controller RDCU_NULL");
    ctls[2] = McCtl[0];
    CHECK(ExportCtl(RDCU_LOG_NEWEST, 3, ctls, idx, NULL, 0, 4096, &got) == RDCU_E_PARAM, "one named twice");
    ctls[2] = McCtl[2];
    idx[2] = 1;
    CHECK(ExportCtl(RDCU_LOG_NEWEST, 3, ctls, idx, NULL, 0, 4096, &got) == RDCU_E_PARAM, "two with one index");
    idx[2] = 3;
    Mc[2].Head.Core = &CoreNone;
    memset(Img, 0xCC, 64);
    CHECK(ExportCtl(RDCU_LOG_NEWEST, 3, ctls, idx, NULL, 0, 4096, &got) == RDCU_E_NOT_SUPPLIED && got == 0 &&
          Img[0] == 0xCC, "a core with no part: not supplied, nothing written");
    CHECK(Mc[0].Parts == 0 && Mc[1].Parts == 0, "no part asked");
    Mc[2].Head.Core = &CoreOne;
    /* mode 1: the cursors */
    cur[0].Kind = RDCU_LOG_KIND_XHCI_NOTES;
    cur[0].Instance = 2;
    cur[0].Epoch = 3;
    cur[0].Next = 77;
    cur[1].Kind = RDCU_LOG_KIND_TEXT;
    cur[1].Instance = 0;
    cur[1].Epoch = 0;
    cur[1].Next = 0;
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, cur, 2, 8192, &got) == RDCU_OK, "a notes cursor and the text's");
    CHECK(Mc[1].Last.HasCursor == 1 && Mc[1].Last.CurEpoch == 3 && Mc[1].Last.CurNext == 77 &&
          Mc[0].Last.HasCursor == 0 && Mc[2].Last.HasCursor == 0, "the cursor given to its controller alone");
    CHECK(E(0, RDCU_LOGE_UNITS) == 1, "the text's cursor taken");
    cur[0].Instance = 1;
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, cur, 1, 8192, &got) == RDCU_E_PARAM,
          "a notes cursor naming a controller with no notes");
    /* a core with a part and a clear but no notes, as the UHCI, OHCI and
       EHCI cores' since record 0072: still none to name */
    CoreOne.LogClear = MClear;
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, cur, 1, 8192, &got) == RDCU_E_PARAM,
          "a notes cursor naming a core with a clear and no notes");
    CoreOne.LogClear = RDCU_NULL;
    cur[0].Instance = 9;
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, cur, 1, 8192, &got) == RDCU_E_PARAM,
          "a notes cursor naming no controller");
    cur[0].Instance = 2;
    cur[2] = cur[0];
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, cur, 3, 8192, &got) == RDCU_E_PARAM, "a notes cursor twice");
    cur[2] = cur[1];
    cur[0] = cur[1];
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, cur, 2, 8192, &got) == RDCU_E_PARAM, "the text's twice");
    cur[0].Kind = RDCU_LOG_KIND_CTL_IDENT;
    cur[0].Instance = 1;
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, cur, 1, 8192, &got) == RDCU_E_PARAM, "a cursor of a words section");
    cur[0].Kind = RDCU_LOG_KIND_XHCI_NOTES;
    cur[0].Instance = 2;
    for (i = 0; i < 3; i++) {
        Mc[i].Last.HasCursor = 9;
    }
    CHECK(ExportCtl(RDCU_LOG_NEWEST, 3, ctls, idx, cur, 1, 8192, &got) == RDCU_OK, "mode 0 passes the cursors over");
    CHECK(Mc[1].Last.HasCursor == 0, "and gives none to a part");
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, NULL, 1, 8192, &got) == RDCU_E_PARAM, "a count with no cursors");
    RdcuLogxForget();
    cur[0].Kind = RDCU_LOG_KIND_TEXT;
    cur[0].Instance = 0;
    CHECK(ExportCtl(RDCU_LOG_FROM_CURSORS, 3, ctls, idx, cur, 1, 8192, &got) == RDCU_E_PARAM, "a text cursor, no ring");
    CHECK(PartBad == 0 && PartUnbalanced == 0 && FhViolations() == 0, "no violation");
}

static void CaseCtlClear(void)
{
    RDCU_CTL *ctls[3];

    Case = "controllers: the clear";
    McInit();
    Setup(4096);
    ctls[0] = McCtl[0];     /* no notes */
    ctls[1] = McCtl[1];     /* notes */
    ctls[2] = McCtl[4];     /* notes */
    Put("kept\n");
    CHECK(RdcuLogClear(NULL, 2, RDCU_LOG_CLEAR_NOTES) == RDCU_E_PARAM, "no list");
    ctls[2] = NULL;
    CHECK(RdcuLogClear(ctls, 3, RDCU_LOG_CLEAR_NOTES) == RDCU_E_PARAM, "a controller RDCU_NULL");
    ctls[2] = McCtl[4];
    Mc[4].Head.Core = &CoreNone;
    CHECK(RdcuLogClear(ctls, 3, RDCU_LOG_CLEAR_TEXT | RDCU_LOG_CLEAR_NOTES) == RDCU_E_NOT_SUPPLIED,
          "a core with no part refused");
    CHECK(Mc[1].Clears == 0, "before any is cleared");
    CheckHeld();
    Mc[4].Head.Core = &CoreFour;
    CHECK(RdcuLogClear(ctls, 3, RDCU_LOG_CLEAR_NOTES) == RDCU_OK, "the notes cleared");
    CHECK(Mc[1].Clears == 1 && Mc[4].Clears == 1, "each controller with notes once");
    CheckHeld();
    CHECK(RdcuLogClear(ctls, 3, RDCU_LOG_CLEAR_TEXT) == RDCU_OK && Mc[1].Clears == 1, "the text alone clears no notes");
    CHECK(RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_OLDEST) == 0, "the text cleared");
    *RdcuLogxLockWord() = 1;
    CHECK(RdcuLogClear(ctls, 3, RDCU_LOG_CLEAR_TEXT | RDCU_LOG_CLEAR_NOTES) == RDCU_E_BUSY &&
          Mc[1].Clears == 1, "the ring held: busy, no notes cleared");
    *RdcuLogxLockWord() = 0;
    CHECK(RdcuLogClear(ctls, 3, RDCU_LOG_CLEAR_TEXT | RDCU_LOG_CLEAR_NOTES) == RDCU_OK &&
          Mc[1].Clears == 2 && Mc[4].Clears == 2, "both");
    CHECK(PartBad == 0 && FhCtlHeld() == 0 && FhViolations() == 0, "one lock at a time, none left");
}

static void CaseAsks(void)
{
    RDCU_LOG_ASK ask;
    RDCU_LOG_CURSOR cur[2];
    RDCU_SIZE got = 99;
    RDCU_CTL *ctl = (RDCU_CTL *)&ask;
    /* the contract build reads a named controller's core: one whose core
       gives no part, so that step 1's answers stand */
    RDCU_U32 one = 0;

    McInit();
    Mc[0].Head.Core = &CoreNone;
    ctl = McCtl[0];

    Case = "asks refused";
    Setup(4096);
    Put("x\n");
    memset(&ask, 0, sizeof(ask));
    ask.Size = sizeof(ask);
    ask.Version = RDCU_LOG_ASK_VERSION;
    CHECK(RdcuLogExport(NULL, Img, 4096, &got) == RDCU_E_PARAM && got == 0, "no ask");
    CHECK(RdcuLogExport(&ask, NULL, 4096, &got) == RDCU_E_PARAM, "no buffer");
    CHECK(RdcuLogExport(&ask, Img, 4096, NULL) == RDCU_E_PARAM, "no count");
    ask.Size = sizeof(ask) - 4;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "another size");
    ask.Size = sizeof(ask);
    ask.Version = 2;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "another version");
    ask.Version = RDCU_LOG_ASK_VERSION;
    ask.Mode = 3;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "mode 3");
    ask.Mode = RDCU_LOG_FROM_CURSORS;
    ask.CtlCount = 33;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "33 controllers");
    ask.CtlCount = 1;
    ask.Ctls = &ctl;
    ask.Instances = &one;
    memset(Img, 0xCC, 64);
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_NOT_SUPPLIED && got == 0 && Img[0] == 0xCC,
          "a controller named: not supplied, nothing written");
    ask.CtlCount = 0;
    ask.Ctls = NULL;
    ask.Instances = NULL;
    cur[0].Kind = RDCU_LOG_KIND_TEXT;
    cur[0].Instance = 0;
    cur[0].Epoch = 0;
    cur[0].Next = 0;
    cur[1] = cur[0];
    ask.Cursors = cur;
    ask.CursorCount = 2;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "the text section named twice");
    ask.CursorCount = 1;
    cur[0].Kind = RDCU_LOG_KIND_XHCI_NOTES;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "a cursor of no section");
    cur[0].Kind = RDCU_LOG_KIND_TEXT;
    cur[0].Instance = 1;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "another instance");
    cur[0].Instance = 0;
    ask.Cursors = NULL;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "a count with no cursors");
    ask.Cursors = cur;
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_OK && E(0, RDCU_LOGE_UNITS) == 1, "the cursor taken");
    RdcuLogxForget();
    CHECK(RdcuLogExport(&ask, Img, 4096, &got) == RDCU_E_PARAM, "a cursor with no ring");
    Setup(4096);
    CHECK(RdcuLogClear(NULL, 33, RDCU_LOG_CLEAR_TEXT) == RDCU_E_PARAM, "a clear of 33");
    CHECK(RdcuLogClear(NULL, 0, 4) == RDCU_E_PARAM, "a clear of another bit");
    Put("kept\n");
    CHECK(RdcuLogClear(&ctl, 1, RDCU_LOG_CLEAR_TEXT | RDCU_LOG_CLEAR_NOTES) == RDCU_E_NOT_SUPPLIED,
          "notes of a controller: not supplied");
    CheckHeld();
    CHECK(RdcuLogClear(NULL, 0, RDCU_LOG_CLEAR_NOTES) == RDCU_OK, "notes of none");
    CheckHeld();
    CHECK(RdcuLogRead(Got, sizeof(Got), 2) == 0, "a form not listed");
    CHECK(RdcuLogRead(NULL, sizeof(Got), RDCU_LOG_TEXT_OLDEST) == 0, "no buffer");
    CHECK(RdcuLogRead(Got, 0, RDCU_LOG_TEXT_NEWEST_BYTES) == 0, "max 0");
    CHECK(FhViolations() == 0, "no violation");
}

static void CaseFeed(void)
{
    static const unsigned char data[20] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };
    RDCU_SIZE got;

    Case = "the feed";
    Setup(4096);
    SinkLines = 0;
    UsbLog(LOG_ERR, "before the tap %u\n", 1UL);
    CHECK(SinkLines == 1 && RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_OLDEST) == 0, "no tap: the sink only");
    UsbLogTap = RdcuLogPut;
    UsbLog(LOG_ERR, "hello %u\n", 5UL);
    CHECK(SinkLines == 2 && strcmp(SinkLast, "usbnt: hello 5\n") == 0, "the sink unchanged");
    got = RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_OLDEST);
    CHECK(got == 15 && memcmp(Got, "usbnt: hello 5\n", 15) == 0, "the line in the ring");
    UsbLog(LOG_TRACE, "not formatted\n");
    CHECK(SinkLines == 2, "a line above the level formats nothing");
    UsbHexDump(LOG_ERR, "dump", data, 20);
    CHECK(SinkLines == 5, "the dump's three lines at the sink");
    got = RdcuLogRead(Got, sizeof(Got), RDCU_LOG_TEXT_OLDEST);
    CHECK(got == 15 + strlen("usbnt: dump (20 bytes)\n") +
          strlen("  0000: 01 02 03 04 05 06 07 08 09 0a 0b 0c 0d 0e 0f 10\n") + strlen("  0010: 11 12 13 14\n"),
          "the dump's lines in the ring");
    CHECK(memcmp(Got + got - strlen("  0010: 11 12 13 14\n"), "  0010: 11 12 13 14\n", 20) == 0, "the last row");
    UsbLogTap = 0;
    CHECK(FhViolations() == 0, "no violation");
}

int main(void)
{
    Pool = (char *)malloc(POOL_MAX);
    if (Pool == NULL) {
        printf("FAIL no memory for the model\n");
        return 2;
    }
    FhReset();
    FhSetContext(FH_CTX_WORK);
    CaseSetup();
    CaseGolden();
    CaseLimits();
    CaseRun(4096, 0, 0, 0);
    CaseRun(65536, 0xFFFFFF00UL, 0xFFFF0000UL, 0);
    CaseRun(8192, 0x7FFFFFF0UL, 0xFFFFF000UL, 0xFFFFFFFEUL);
    CaseNewest();
    CaseWalk();
    CaseCursors();
    CaseInjected();
    CaseSizes();
    CaseAsks();
    CaseFeed();
    CaseCtlGolden();
    CaseCtlMany(1, 0);
    CaseCtlMany(2, 0);
    CaseCtlMany(32, 0);
    CaseCtlMany(1, 1);
    CaseCtlMany(2, 1);
    CaseCtlMany(32, 1);
    CaseCtlAsks();
    CaseCtlClear();
    RdcuLogxForget();
    free(Pool);
    if (Fails) {
        printf("%d of %ld checks failed\n", Fails, Checks);
        return 1;
    }
    printf("all %ld checks passed\n", Checks);
    return 0;
}
