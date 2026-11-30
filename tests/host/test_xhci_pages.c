/*
 * test_xhci_pages.c - host test of the xHCI core's page-list conversion
 * (src/xhci/xhci_pages.c; design record 0058, step 1 and its section 4),
 * against the list the bus driver's channel routine made before step 1
 * (rdc-usb-windows's rdcu_hcd_dma.c, hcdMapExecute: each mapped run cut at
 * page bounds, one element a page), copied here as the oracle:
 *
 * - every page offset of a chunk's first byte, chunk starts on several
 *   pages, and lengths from one byte to a whole 32 pages, over a page list
 *   whose pages are in part contiguous and in part not: the conversion's
 *   list the oracle's from the same bytes, element for element;
 * - the refusals: a length of 0, an offset of a page or more, more pages
 *   than the room, a list shorter than the chunk, an unaligned page the
 *   chunk touches (one it does not touch is not looked at), a chunk whose
 *   end passes 32 bits; the list untouched by each;
 * - the channel routine's loop as step 1 makes it (modelled here, as
 *   rdcu_hcd_dma.c writes it): runs that are page-whole gathered as a page
 *   list and converted; a run that begins or ends inside a page, but for
 *   the chunk's first byte and its last, taking the fallback through
 *   XhciXpipeAppendRun from that run on; in every case the oracle's
 *   verdict, and on a success its list.
 * - the routine's refusals at 4 GB: a run with a high part not 0 (the
 *   oracle's too), and a run crossing 4 GB, which the oracle took with
 *   its addresses wrapped; a run ending at 4 GB less one byte taken.
 *
 * The file under test is included by XHCI_PAGES_SRC when it is defined, so
 * that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#ifdef XHCI_PAGES_SRC
#include XHCI_PAGES_SRC
#else
#include "../../src/xhci/xhci_pages.c"
#endif
#include "xhci_xpipe.h"

#define PG      4096UL
#define ROOM    32UL            /* HCD_SG_ELEMENTS */
#define NPAGES  40UL

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* A run as MapTransfer gives it: its address's two halves and its length. */
typedef struct _RUN {
    ULONG Pa;
    ULONG Hi;
    ULONG Len;
} RUN;

/* The pages of the buffer: runs of contiguous pages broken at 3, 4, 9,
 * 10, 17 and 31, so that a chunk's runs are of one page and of several. */
static RDCU_DEVADDR Pages[NPAGES];

static VOID MakePages(VOID)
{
    ULONG i;
    ULONG pa;

    pa = 0x00100000UL;
    for (i = 0; i < NPAGES; i++) {
        if (i == 3 || i == 4 || i == 9 || i == 10 || i == 17 || i == 31) {
            pa += 0x00050000UL + i * PG;
        }
        Pages[i] = pa;
        pa += PG;
    }
}

/* The runs a HAL could give for bytes [start, start + length) of the
 * buffer: contiguous pages joined. */
static ULONG RunsOf(ULONG off, ULONG start, ULONG length, RUN *r, ULONG cap)
{
    ULONG nr;
    ULONG b;
    ULONG pa;
    ULONG piece;

    nr = 0;
    b = off + start;
    while (length > 0) {
        pa = Pages[b / PG] + (b & (PG - 1));
        piece = PG - (b & (PG - 1));
        if (piece > length) {
            piece = length;
        }
        if (nr > 0 && r[nr - 1].Pa + r[nr - 1].Len == pa) {
            r[nr - 1].Len += piece;
        } else {
            if (nr >= cap) {
                return 0;
            }
            r[nr].Pa = pa;
            r[nr].Hi = 0;
            r[nr].Len = piece;
            nr++;
        }
        b += piece;
        length -= piece;
    }
    return nr;
}

/* The oracle: the channel routine's loop before step 1, the run from
 * MapTransfer taken from r[] in order. */
static ULONG Oracle(const RUN *r, ULONG nr, ULONG chunk,
                    USBPORT_SCATTER_GATHER_ELEMENT *el, PULONG count)
{
    ULONG done = 0, run, piece, n = 0, ok = 1, k = 0, pa;

    while (done < chunk && ok) {
        if (k >= nr) {
            return 0;
        }
        pa = r[k].Pa;
        run = r[k].Len;
        k++;
        if (run == 0 || r[k - 1].Hi != 0) {
            ok = 0;
            break;
        }
        while (run > 0) {
            piece = PG - (pa & (PG - 1));
            if (piece > run) {
                piece = run;
            }
            if (n >= ROOM) {
                ok = 0;
                break;
            }
            el[n].SgPhysicalAddressLo = pa;
            el[n].SgPhysicalAddressHi = 0;
            el[n].SgTransferLength = piece;
            el[n].SgOffset = done;
            n++;
            pa += piece;
            done += piece;
            run -= piece;
        }
    }
    *count = n;
    return ok;
}

/* The channel routine's loop as step 1 makes it (rdcu_hcd_dma.c,
 * hcdMapExecute), the run from MapTransfer taken from r[] in order. */
static ULONG Routine(const RUN *r, ULONG nr, ULONG chunk,
                     USBPORT_SCATTER_GATHER_ELEMENT *el, PULONG count,
                     PULONG fellBack)
{
    RDCU_DEVADDR pages[ROOM];
    ULONG done = 0, run, n = 0, np = 0, ok = 1, whole = 1, first = 0;
    ULONG k = 0, pa, p, span;

    while (done < chunk && ok) {
        if (k >= nr) {
            return 0;
        }
        pa = r[k].Pa;
        run = r[k].Len;
        k++;
        if (run == 0 || r[k - 1].Hi != 0 || pa + run - 1UL < pa) {
            ok = 0;
            break;
        }
        if (whole) {
            if (done == 0) {
                first = pa & (PG - 1);
            } else if ((pa & (PG - 1)) != 0) {
                whole = 0;
            }
            if (whole && done + run < chunk && ((pa + run) & (PG - 1)) != 0) {
                whole = 0;
            }
            if (whole) {
                span = ((pa & (PG - 1)) + run + PG - 1) / PG;
                if (span > ROOM - np) {
                    ok = 0;
                    break;
                }
                for (p = 0; p < span; p++) {
                    pages[np++] = (pa & ~(PG - 1)) + p * PG;
                }
            } else if (done > 0) {
                n = XhciPagesToSg(el, ROOM, pages, np, first, 0, done);
                if (n == 0) {
                    ok = 0;
                    break;
                }
            }
        }
        if (!whole &&
            !XhciXpipeAppendRun(el, &n, ROOM, pa, run, done)) {
            ok = 0;
            break;
        }
        done += run;
    }
    if (ok && whole) {
        n = XhciPagesToSg(el, ROOM, pages, np, first, 0, chunk);
        if (n == 0) {
            ok = 0;
        }
    }
    *count = n;
    *fellBack = !whole;
    return ok;
}

static int SameList(const USBPORT_SCATTER_GATHER_ELEMENT *a,
                    const USBPORT_SCATTER_GATHER_ELEMENT *b, ULONG n)
{
    ULONG i;

    for (i = 0; i < n; i++) {
        if (a[i].SgPhysicalAddressLo != b[i].SgPhysicalAddressLo ||
            a[i].SgPhysicalAddressHi != b[i].SgPhysicalAddressHi ||
            a[i].SgTransferLength != b[i].SgTransferLength ||
            a[i].SgOffset != b[i].SgOffset) {
            return 0;
        }
    }
    return 1;
}

static USBPORT_SCATTER_GATHER_ELEMENT ElA[ROOM + 8];
static USBPORT_SCATTER_GATHER_ELEMENT ElB[ROOM + 8];
static RUN Runs[NPAGES];

/* One chunk through the conversion and the oracle. */
static ULONG Compare(ULONG off, ULONG start, ULONG length)
{
    ULONG nr, n, m, ok;

    nr = RunsOf(off, start, length, Runs, NPAGES);
    ok = Oracle(Runs, nr, length, ElA, &m);
    memset(ElB, 0xA5, sizeof(ElB));
    n = XhciPagesToSg(ElB, ROOM, Pages, NPAGES, off, start, length);
    if (ok) {
        CHECK(n == m, "the conversion's count the oracle's");
        CHECK(n != 0 && SameList(ElA, ElB, n), "the conversion's list the oracle's");
    } else {
        CHECK(n == 0, "the conversion refuses what the oracle refuses");
    }
    return ok;
}

static VOID Conversion(VOID)
{
    ULONG off, s, len, oks = 0, bad = 0, lens[12], i;
    static const ULONG starts[] = { 0, 1, PG - 1, PG, 3 * PG + 17, 7 * PG };

    Case = "conversion";
    for (off = 0; off < PG; off++) {
        for (s = 0; s < sizeof(starts) / sizeof(starts[0]); s++) {
            ULONG skip = (off + starts[s]) & (PG - 1);
            lens[0] = 1; lens[1] = 2; lens[2] = PG - skip - 1;
            lens[3] = PG - skip; lens[4] = PG - skip + 1; lens[5] = PG;
            lens[6] = 2 * PG - skip; lens[7] = 31 * PG - skip;
            lens[8] = 31 * PG - skip + 1; lens[9] = ROOM * PG - skip;
            lens[10] = ROOM * PG - skip + 1; lens[11] = ROOM * PG;
            for (i = 0; i < 12; i++) {
                if (lens[i] == 0) {
                    continue;
                }
                if (Compare(off, starts[s], lens[i])) {
                    oks++;
                } else {
                    bad++;
                }
            }
        }
    }
    /* Every length to a whole 32 pages, at three offsets. */
    for (len = 1; len <= ROOM * PG; len++) {
        (void)Compare(0, 0, len);
        (void)Compare(1, 0, len);
        (void)Compare(PG - 1, PG, len);
    }
    CHECK(oks != 0 && bad != 0, "both verdicts reached");
    printf("conversion: %lu accepted, %lu refused at the edges\n",
           (unsigned long)oks, (unsigned long)bad);
}

static VOID Refusals(VOID)
{
    USBPORT_SCATTER_GATHER_ELEMENT keep;
    RDCU_DEVADDR odd[4];
    ULONG n;

    Case = "refusals";
    memset(ElB, 0x5A, sizeof(ElB));
    keep = ElB[0];
#define UNTOUCHED() CHECK(memcmp(&ElB[0], &keep, sizeof(keep)) == 0, "the list untouched")
    n = XhciPagesToSg(ElB, ROOM, Pages, NPAGES, 0, 0, 0);
    CHECK(n == 0, "a length of 0"); UNTOUCHED();
    n = XhciPagesToSg(ElB, ROOM, Pages, NPAGES, PG, 0, 1);
    CHECK(n == 0, "an offset of a page"); UNTOUCHED();
    n = XhciPagesToSg(ElB, ROOM, Pages, NPAGES, 0, 0, ROOM * PG + 1);
    CHECK(n == 0, "33 pages past a room of 32"); UNTOUCHED();
    n = XhciPagesToSg(ElB, 3, Pages, NPAGES, 1, 0, 2 * PG);
    CHECK(n == 3, "3 pages in a room of 3");
    memset(ElB, 0x5A, sizeof(ElB));
    n = XhciPagesToSg(ElB, 2, Pages, NPAGES, 1, 0, 2 * PG);
    CHECK(n == 0, "3 pages past a room of 2"); UNTOUCHED();
    n = XhciPagesToSg(ElB, 0, Pages, NPAGES, 0, 0, 1);
    CHECK(n == 0, "a room of 0"); UNTOUCHED();
    n = XhciPagesToSg(ElB, ROOM, Pages, 2, 0, PG, PG + 1);
    CHECK(n == 0, "a list shorter than the chunk"); UNTOUCHED();
    n = XhciPagesToSg(ElB, ROOM, Pages, 2, 0, 2 * PG, 1);
    CHECK(n == 0, "a chunk past the list's end"); UNTOUCHED();
    n = XhciPagesToSg(ElB, ROOM, Pages, NPAGES, 1, 0xFFFFFFFFUL, 1);
    CHECK(n == 0, "a start past 32 bits"); UNTOUCHED();
    n = XhciPagesToSg(ElB, ROOM, Pages, NPAGES, 0, 0xFFFFF000UL, 0x2000UL);
    CHECK(n == 0, "an end past 32 bits"); UNTOUCHED();
    odd[0] = 0x10000; odd[1] = 0x20000; odd[2] = 0x30010; odd[3] = 0x40000;
    n = XhciPagesToSg(ElB, ROOM, odd, 4, 0, 0, 3 * PG);
    CHECK(n == 0, "an unaligned page the chunk touches"); UNTOUCHED();
    n = XhciPagesToSg(ElB, ROOM, odd, 4, 0, 0, 2 * PG);
    CHECK(n == 2, "an unaligned page the chunk does not touch");
    n = XhciPagesToSg(ElB, ROOM, odd, 4, 0, 3 * PG, 10);
    CHECK(n == 1 && ElB[0].SgPhysicalAddressLo == 0x40000UL &&
          ElB[0].SgOffset == 0, "a chunk after the unaligned page");
    odd[0] = 0xFFFFF000UL;
    n = XhciPagesToSg(ElB, ROOM, odd, 1, 0xFFF, 0, 1);
    CHECK(n == 1 && ElB[0].SgPhysicalAddressLo == 0xFFFFFFFFUL &&
          ElB[0].SgTransferLength == 1, "the last byte below 4 GB");
#undef UNTOUCHED
}

/* The routine against the oracle over one set of runs. */
static VOID RoutineCase(const RUN *r, ULONG nr, ULONG chunk, ULONG wantBack,
                        const char *what)
{
    ULONG m, n, okA, okB, back;

    okA = Oracle(r, nr, chunk, ElA, &m);
    okB = Routine(r, nr, chunk, ElB, &n, &back);
    CHECK(okA == okB, what);
    if (okA && okB) {
        CHECK(n == m && SameList(ElA, ElB, n), what);
    }
    CHECK(back == wantBack, "the fallback taken or not as expected");
}

static VOID Fallback(VOID)
{
    RUN r[40];
    ULONG off, len, nr, i, m, n, back;

    memset(r, 0, sizeof(r));

    Case = "routine, page-whole runs";
    for (off = 0; off < PG; off += 97) {
        for (len = 1; len <= ROOM * PG + PG; len += 1531) {
            nr = RunsOf(off, 0, len, r, 40);
            if (nr != 0) {
                RoutineCase(r, nr, len, 0, "page-whole runs: the oracle's verdict and list");
            }
        }
    }
    Case = "routine, the fallback";
    /* A first run ending inside a page, then another. */
    r[0].Pa = 0x200100UL; r[0].Len = 0x300; r[1].Pa = 0x300000UL; r[1].Len = 0x2000;
    RoutineCase(r, 2, 0x2300, 1, "a first run ending inside a page");
    /* A later run beginning inside a page. */
    r[0].Pa = 0x200000UL; r[0].Len = 0x1000; r[1].Pa = 0x300800UL; r[1].Len = 0x1800;
    RoutineCase(r, 2, 0x2800, 1, "a later run beginning inside a page");
    /* Page-whole runs first, then one that is not, then whole again. */
    r[0].Pa = 0x200400UL; r[0].Len = 0xC00; r[1].Pa = 0x400000UL; r[1].Len = 0x3000;
    r[2].Pa = 0x500200UL; r[2].Len = 0x100; r[3].Pa = 0x600000UL; r[3].Len = 0x1000;
    RoutineCase(r, 4, 0x4D00, 1, "the fallback after page-whole runs");
    /* Runs of a few bytes each: 32 of them fit, 33 do not. */
    for (i = 0; i < 33; i++) {
        r[i].Pa = 0x800010UL + i * 0x10000UL;
        r[i].Len = 8;
    }
    RoutineCase(r, 32, 32 * 8, 1, "32 small runs");
    RoutineCase(r, 33, 33 * 8, 1, "33 small runs, refused as the oracle refuses");
    /* The last run ending inside a page and the first beginning inside
     * one: page-whole still. */
    r[0].Pa = 0x200FFFUL; r[0].Len = 1; r[1].Pa = 0x700000UL; r[1].Len = 0x1001;
    RoutineCase(r, 2, 0x1002, 0, "a chunk's own first and last bytes");
    /* A run of 0 bytes. */
    r[0].Pa = 0x200000UL; r[0].Len = 0x1000; r[1].Pa = 0x300000UL; r[1].Len = 0;
    RoutineCase(r, 2, 0x2000, 0, "a run of 0 bytes, refused");
    /* 33 pages through whole runs and through the fallback. */
    r[0].Pa = 0x900000UL; r[0].Len = 33 * PG;
    RoutineCase(r, 1, 33 * PG, 0, "33 whole pages refused");
    r[0].Pa = 0x900800UL; r[0].Len = 0x800; r[1].Pa = 0xA00800UL; r[1].Len = 32 * PG;
    RoutineCase(r, 2, 32 * PG + 0x800, 1, "34 elements through the fallback refused");
    Case = "routine, 4 GB";
    /* A run above 4 GB (a high part not 0), first or later: refused by
     * both. */
    r[0].Pa = 0x1000UL; r[0].Hi = 1; r[0].Len = 0x1000;
    RoutineCase(r, 1, 0x1000, 0, "a run above 4 GB refused");
    r[0].Hi = 0; r[1].Pa = 0x3000UL; r[1].Hi = 1; r[1].Len = 0x1000;
    RoutineCase(r, 2, 0x2000, 0, "a later run above 4 GB refused");
    r[1].Hi = 0;
    /* A run whose last byte is 4 GB less one: taken by both, page-whole
     * and through the fallback. */
    r[0].Pa = 0xFFFFE000UL; r[0].Len = 0x2000;
    RoutineCase(r, 1, 0x2000, 0, "a run ending at 4 GB less one byte");
    r[0].Pa = 0x200100UL; r[0].Len = 0x100; r[1].Pa = 0xFFFFF800UL; r[1].Len = 0x800;
    RoutineCase(r, 2, 0x900, 1, "a run ending at 4 GB less one byte, the fallback");
    /* A run crossing 4 GB: the routine refuses it; the loop before step 1
     * took it with its addresses wrapped (record 0058, section 11). */
    r[0].Pa = 0xFFFFF000UL; r[0].Len = 0x2000;
    CHECK(Oracle(r, 1, 0x2000, ElA, &m) == 1 && m == 2 &&
          ElA[1].SgPhysicalAddressLo == 0, "the old loop wraps a run crossing 4 GB");
    CHECK(Routine(r, 1, 0x2000, ElB, &n, &back) == 0, "a run crossing 4 GB refused");
    r[0].Pa = 0x200100UL; r[0].Len = 0x100; r[1].Pa = 0xFFFFF800UL; r[1].Len = 0x1000;
    CHECK(Routine(r, 2, 0x1100, ElB, &n, &back) == 0, "a run crossing 4 GB refused, the fallback");
}

int main(void)
{
    MakePages();
    Conversion();
    Refusals();
    Fallback();
    printf("test_xhci_pages: %d failures\n", Fails);
    return Fails ? 1 : 0;
}
