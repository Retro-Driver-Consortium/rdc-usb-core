/* rdcvheap.c - the VxD helpers' memory: the pool split into a heap and whole DMA
   pages (design record 0035, section 1).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuos.c
     SHA-256 ccd75071ea26b1e7c923b4a063c758968403997f12b46460c74872be5bdcf198
     Git blob e25fa57b7d6a65d395af3baf7cca99dda2879276

   Moved from rdc-usb-windows's src/vxd/rdcuos.c (record 0035 snapshot), every line placed in
   scripts/arrival/vxdhost-ranges.json: the seam's names become rdcv_, the heap's
   part the host's figure (RDCV_HOST.heap_part). Callable in any context; the
   callers serialize, as the host's pump does. */
#include "rdcvheap.h"
#include "rdcvtime.h"
#include "rdcvcpu.h"

/* ---- memory: one pool taken by rdcv_prepare (rdc-usb-windows's record 0003,
   section 6.1) ----

   _PageAllocate'd fixed, physically contiguous and below 4 GB (rdcvvmm.c). The first
   part is a heap for rdcv_alloc, the rest whole pages for rdcv_dma_alloc; nothing is
   given back to the system while Windows runs, but the whole pool on a failed arm
   (rdcv_heap_drop). */

#define DMA_SCAN_EXTENTS       128
#define DMA_ZERO_HEADROOM_DIV  8       /* one eighth of the estimated page time */

#define HEAP_MAGIC      0x52444855UL    /* 'RDHU' */
#define HEAP_FREE       0x52444846UL    /* 'RDHF' */

struct hblk {
    u32 magic;                  /* HEAP_MAGIC in use, HEAP_FREE free */
    u32 size;                   /* the block's bytes, this header included; a multiple of 16 */
    struct hblk *next;          /* the next free block, by address */
    u32 pad;
};

static u32 pool_lin0, pool_phys0;
static u32 heap_lo, heap_hi;
static struct hblk *heap_free;
static u32 dma_lo, dma_hi, dma_next;

enum { DMA_USED, DMA_PENDING, DMA_SCRUBBING };
enum { DMA_WORK_WORD, DMA_WORK_RUN, DMA_WORK_CLAIM, DMA_WORK_ZERO, DMA_WORK_BIT, DMA_WORK_FIT, DMA_WORK_CALIBRATE };
#ifndef RDCV_DMA_WORK
#define RDCV_DMA_WORK(kind, amount) ((void)0)
#endif
#ifndef RDCV_DMA_METADATA_ALLOC
#define RDCV_DMA_METADATA_ALLOC(bytes) rdcv_alloc(bytes)
#endif

struct dma_run {
    u16 next, pages, scrubbed;
    u8 owner, state;
};

static struct dma_run *dma_runs;
static u32 *dma_bitmap;
static u32 dma_linear, dma_phys_base, dma_length;
static u32 dma_capacity, dma_count, dma_kept, dma_pending;
static u32 dma_release_pages;
static u32 dma_pending_head, dma_pending_tail; /* page index plus one */
static u32 dma_zero_ticks, dma_page_us, dma_scrub_budget;


void rdcv_heap_init(u32 pool_lin, u32 pool_phys, u32 pool_size)
{
    u32 heap = rdcv_host->heap_part;
    if (heap > pool_size / 4) heap = (pool_size / 4) & ~4095UL;
    pool_lin0 = pool_lin;
    pool_phys0 = pool_phys;
    heap_lo = pool_lin;
    heap_hi = pool_lin + heap;
    heap_free = (struct hblk *)heap_lo;
    heap_free->magic = HEAP_FREE;
    heap_free->size = heap;
    heap_free->next = NULL;
    dma_lo = dma_next = heap_hi;
    dma_hi = pool_lin + (pool_size & ~4095UL);
    rdcv_stats.heap_size = heap;
    rdcv_stats.dma_pages = (dma_hi - dma_lo) / 4096;
}

/* the pool given back (rdcvvmm.c, a failed arm): nothing more handed out */
void rdcv_heap_drop(void)
{
    if (dma_runs || dma_bitmap) {
        u32 f = cpu_save_cli();
        dma_length = dma_linear = dma_phys_base = 0;
        dma_runs = NULL;
        dma_bitmap = NULL;
        rdcv_stats.dma_used = 0;
        cpu_restore(f);
    }
    dma_count = dma_capacity = dma_kept = dma_pending = 0;
    dma_pending_head = dma_pending_tail = dma_release_pages = 0;
    dma_zero_ticks = dma_page_us = dma_scrub_budget = 0;
    heap_free = NULL;
    heap_lo = heap_hi = 0;
    dma_lo = dma_next = dma_hi = 0;
    rdcv_stats.heap_size = 0;
    rdcv_stats.dma_pages = 0;
}

static void zero(void *p, u32 n)
{
    u32 *q = (u32 *)p;
    n /= 4;
    while (n--) *q++ = 0;
}

void *rdcv_alloc(u32 Size)
{
    u32 need = (Size + sizeof(struct hblk) + 15) & ~15UL;
    struct hblk **pp, *b;
    if (Size == 0 || need < Size || heap_free == NULL) return NULL;
    for (pp = &heap_free; (b = *pp) != NULL; pp = &b->next) {
        if (b->size < need) continue;
        if (b->size - need >= 2 * sizeof(struct hblk)) {
            struct hblk *rest = (struct hblk *)((u32)b + need);
            rest->magic = HEAP_FREE;
            rest->size = b->size - need;
            rest->next = b->next;
            *pp = rest;
            b->size = need;
        } else {
            *pp = b->next;
        }
        b->magic = HEAP_MAGIC;
        b->next = NULL;
        zero(b + 1, b->size - sizeof(struct hblk));
        rdcv_stats.heap_used += b->size;
        if (rdcv_stats.heap_used > rdcv_stats.heap_peak) rdcv_stats.heap_peak = rdcv_stats.heap_used;
        rdcv_stats.allocs++;
        return b + 1;
    }
    rdcv_log("vxd: OsAlloc: the heap is full\n");
    return NULL;
}

void rdcv_free(void *Ptr)
{
    struct hblk *b, *p, *n;
    if (Ptr == NULL) return;
    b = (struct hblk *)Ptr - 1;
    if ((u32)b < heap_lo || (u32)b >= heap_hi || b->magic != HEAP_MAGIC) {
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: OsFree: not a block of the heap: %08x\n", (u32)Ptr);
        return;
    }
    rdcv_stats.heap_used -= b->size;
    rdcv_stats.frees++;
    b->magic = HEAP_FREE;
    /* into the free list by address, joined with the neighbours it touches */
    p = NULL;
    for (n = heap_free; n != NULL && n < b; n = n->next) p = n;
    b->next = n;
    if (n != NULL && (u32)b + b->size == (u32)n) {
        b->size += n->size;
        b->next = n->next;
    }
    if (p != NULL) {
        p->next = b;
        if ((u32)p + p->size == (u32)b) {
            p->size += b->size;
            p->next = b->next;
        }
    } else {
        heap_free = b;
    }
}

/* Whole pages, page-aligned and zeroed; the physical address is the pool's plus
   the offset, the pool being one contiguous run (PageContig). */
void *rdcv_dma_alloc(u32 Size, u32 *Phys)
{
    u32 n = (Size + 4095) & ~4095UL, p;
    if (dma_length) return rdcv_dma_alloc_within(Size, 4096, 0, 0, Phys);
    if (Size == 0 || n < Size || n > dma_hi - dma_next) {
        rdcv_log("vxd: OsDmaAlloc: no pages left\n");
        return NULL;
    }
    p = dma_next;
    dma_next += n;
    zero((void *)p, n);
    rdcv_stats.dma_used += n / 4096;
    *Phys = pool_phys0 + (p - pool_lin0);
    return (void *)p;
}

/* Qualified prepare control, before taking the VMM pool. */
int rdcv_dma_shape(void)
{
    u32 lin = rdcv_host->dma_lin, phys = rdcv_host->dma_phys;
    u32 bytes = rdcv_host->dma_bytes;
    if (!(lin | phys | bytes)) return 0;
    if (!lin || !phys || ((lin | phys | bytes) & 4095) ||
        bytes < 16 * 4096UL || bytes > RDCV_DMA_MAX_PAGES * 4096UL ||
        bytes > 0xFFFFFFFFUL - lin || bytes > 0xFFFFFFFFUL - phys ||
        (phys + bytes - 1) / 4096 > rdcv_host->max_phys_page)
        return RDCV_ERR_DMA;
    return 1;
}

/* Qualified prepare control, with a valid supplied range. */
int rdcv_dma_overlaps(u32 lin, u32 bytes)
{
    u32 dma_lin = rdcv_host->dma_lin;
    u32 dma_end = dma_lin + rdcv_host->dma_bytes;
    if (bytes > 0xFFFFFFFFUL - lin) return 1;
    return lin < dma_end && dma_lin < lin + bytes;
}

/* Qualified prepare control. Allow the two heap headers and their rounding. */
u32 rdcv_dma_metadata(void)
{
    u32 pages = rdcv_host->dma_bytes / 4096;
    return ((pages * sizeof(struct dma_run) + 15) & ~15UL) +
           ((((pages + 31) / 32) * sizeof(u32) + 15) & ~15UL) +
           2 * sizeof(struct hblk);
}

/* Qualified prepare control, before exposing the range. */
int rdcv_dma_init(u32 lin, u32 bytes)
{
    u32 pages = rdcv_host->dma_bytes / 4096;
    if (bytes < rdcv_dma_metadata()) return 0;
    heap_lo = lin;
    heap_hi = lin + bytes;
    heap_free = (struct hblk *)lin;
    heap_free->magic = HEAP_FREE;
    heap_free->size = bytes;
    heap_free->next = NULL;
    rdcv_stats.heap_size = bytes;
    dma_runs = RDCV_DMA_METADATA_ALLOC(pages * sizeof(*dma_runs));
    if (!dma_runs) return 0;
    dma_bitmap = RDCV_DMA_METADATA_ALLOC(((pages + 31) / 32) * sizeof(*dma_bitmap));
    if (!dma_bitmap) return 0;
    dma_capacity = pages;
    return 1;
}

/* Serialized control or pump. Measure and scrub with the same stores. */
static void dma_zero_page(u32 linear, u32 work)
{
    (void)work;
    zero((void *)linear, 2048);
    RDCV_DMA_WORK(work, 1);
    zero((void *)(linear + 2048), 2048);
}

/* Qualified prepare control, with every fallible step complete. */
void rdcv_dma_publish(void)
{
    u32 f, offset, before[2], after[2];
    int timed = (cpu_id_flip() & 0x200000UL) && (cpu_id1_edx() & 0x10);
    for (offset = 0; offset < rdcv_host->dma_bytes; offset += 4096) {
        if (timed) cpu_tsc(before);
        dma_zero_page(rdcv_host->dma_lin + offset, DMA_WORK_CALIBRATE);
        if (timed) {
            u32 ticks;
            cpu_tsc(after);
            ticks = after[0] - before[0];
            if (after[1] - before[1] != (u32)(after[0] < before[0]))
                ticks = 0xFFFFFFFFUL;
            if (ticks > dma_zero_ticks) dma_zero_ticks = ticks;
        }
    }
    f = cpu_save_cli();
    dma_linear = rdcv_host->dma_lin;
    dma_phys_base = rdcv_host->dma_phys;
    rdcv_stats.dma_pages = rdcv_host->dma_bytes / 4096;
    dma_length = rdcv_host->dma_bytes;
    cpu_restore(f);
}

/* Any context. Publish one coherent reading, including on pool drop. */
void rdcv_dma_range(u32 *lin, u32 *phys, u32 *bytes, u32 *high_bytes)
{
    u32 f = cpu_save_cli();
    *lin = dma_linear;
    *phys = dma_phys_base;
    *bytes = dma_length;
    *high_bytes = dma_length ? rdcv_stats.dma_high * 4096 : 0;
    cpu_restore(f);
}

/* Serialized work or pump, IF enabled. Change each bitmap word once. */
static void dma_mark(u32 first, u32 pages, int used)
{
    while (pages) {
        u32 bit = first % 32, n = 32 - bit, mask;
        if (n > pages) n = pages;
        mask = (0xFFFFFFFFUL >> (32 - n)) << bit;
        RDCV_DMA_WORK(DMA_WORK_WORD, 1);
        if (used) dma_bitmap[first / 32] |= mask;
        else dma_bitmap[first / 32] &= ~mask;
        first += n;
        pages -= n;
    }
}

/* Serialized work, IF enabled. Evaluate only extents long enough to fit. */
static u32 dma_fit(u32 base, u32 first, u32 end, u32 pages, u32 align, u32 boundary,
                   u32 *align_loss, u32 *boundary_loss)
{
    u32 loss = (0UL - (base + first)) & (align - 1);
    u32 start = first + loss, skip = 0;
    RDCV_DMA_WORK(DMA_WORK_FIT, 1);
    if (start >= end || pages > end - start) return end;
    if (boundary && pages > boundary - ((base + start) & (boundary - 1))) {
        u32 next = start + boundary - ((base + start) & (boundary - 1));
        u32 realign = (0UL - (base + next)) & (align - 1);
        skip = next - start;
        start = next + realign;
        if (start >= end || pages > end - start) return end;
        loss += realign;
    }
    *align_loss = loss;
    *boundary_loss = skip;
    return start;
}

/* Serialized work, IF enabled. The low set bit of a nonzero word. */
static u32 dma_low_bit(u32 bits)
{
    u32 bit = 0;
    RDCV_DMA_WORK(DMA_WORK_BIT, 5);
    if (!(bits & 0xFFFFUL)) { bit += 16; bits >>= 16; }
    if (!(bits & 0xFF)) { bit += 8; bits >>= 8; }
    if (!(bits & 0xF)) { bit += 4; bits >>= 4; }
    if (!(bits & 3)) { bit += 2; bits >>= 2; }
    return bit + !(bits & 1);
}

/* Serialized work, IF enabled. Carry the last free extent to the next word. */
static u32 dma_find(u32 pages, u32 align, u32 boundary, u32 *align_loss, u32 *boundary_loss)
{
    u32 base, word, first = 0, total = rdcv_stats.dma_pages;
    u32 extents = DMA_SCAN_EXTENTS;
    base = dma_phys_base / 4096;
    for (word = 0; word < RDCV_DMA_MAX_PAGES / 32 && word * 32 < total; word++) {
        u32 edge = word * 32, bits = dma_bitmap[word], bit = 0, mask;
        RDCV_DMA_WORK(DMA_WORK_WORD, 1);
        if (total - edge < 32) bits |= 0xFFFFFFFFUL << (total - edge);
        if (pages > 1 && bits && !(~bits & (~bits >> 1)) &&
            (first == edge || (bits & 1))) {
            first = edge + 32 - !(bits & 0x80000000UL);
            continue;
        }
        mask = bits;
        while (bits) {
            u32 end = edge + bit + dma_low_bit(bits);
            if (end != first) {
                if (!extents) return total;
                extents--;
            }
            if (end - first >= pages) {
                u32 start = dma_fit(base, first, end, pages, align, boundary,
                                    align_loss, boundary_loss);
                if (start != end) return start;
            }
            bits >>= end - edge - bit;
            if (bits == 0xFFFFFFFFUL) {
                first = edge + 32;
                break;
            }
            bit = end - edge + dma_low_bit(~bits);
            first = edge + bit;
            if (bit == 32) break;
            bits = mask >> bit;
        }
    }
    if (extents && first < total && total - first >= pages)
        return dma_fit(base, first, total, pages, align, boundary, align_loss, boundary_loss);
    return total;
}

/* Serialized IF-enabled work or pump. No bitmap scan or logging under CLI. */
void *rdcv_dma_alloc_within(u32 size, u32 align, u32 boundary, u32 owner, u32 *phys)
{
    u32 pages, first, f, align_loss, boundary_loss;
    struct dma_run *run;
    if (!size || size > RDCV_DMA_MAX_PAGES * 4096UL || !phys ||
        align < 4096 || (align & (align - 1)) ||
        (boundary && (boundary < 4096 || (boundary & (boundary - 1)))) ||
        owner >= RDCV_DMA_OWNERS || !(cpu_flags() & 0x200)) return NULL;
    if (!dma_length || (dma_kept & (1UL << owner))) return NULL;
    pages = (size + 4095) / 4096;
    align /= 4096;
    boundary /= 4096;
    if (dma_count == dma_capacity || (boundary && pages > boundary)) goto full;
    first = dma_find(pages, align, boundary, &align_loss, &boundary_loss);
    if (first >= rdcv_stats.dma_pages) goto full;
    f = cpu_save_cli();
    if (dma_kept & (1UL << owner)) {
        cpu_restore(f);
        return NULL;
    }
    run = &dma_runs[first];
    run->next = run->scrubbed = 0;
    run->pages = (u16)pages;
    run->owner = (u8)owner;
    run->state = DMA_USED;
    dma_count++;
    rdcv_stats.dma_align_loss += align_loss;
    rdcv_stats.dma_boundary_loss += boundary_loss;
    rdcv_stats.dma_used += pages;
    if (rdcv_stats.dma_used > rdcv_stats.dma_peak)
        rdcv_stats.dma_peak = rdcv_stats.dma_used;
    if (first + pages > rdcv_stats.dma_high) rdcv_stats.dma_high = first + pages;
    *phys = dma_phys_base + first * 4096;
    cpu_restore(f);
    dma_mark(first, pages, 1);
    return (void *)(dma_linear + first * 4096);

full:
    rdcv_host->logf(RDCV_LOG_ERR, "vxd: DMA allocation refused (%u pages pending scrub)\n", dma_pending);
    return NULL;
}

/* Serialized work or pump. Validate the entire run before modifying it. */
int rdcv_dma_free(void *p, u32 size)
{
    u32 f = cpu_save_cli(), addr = (u32)p;
    u32 pages, first, log = 0;
    int ok = 0;
    struct dma_run *run;
    if (!size || size > dma_length || addr < dma_linear ||
        addr - dma_linear >= dma_length || (addr & 4095)) goto invalid;
    first = (addr - dma_linear) / 4096;
    pages = (size + 4095) / 4096;
    run = &dma_runs[first];
    if (run->pages != pages) goto invalid;
    if (run->state != DMA_USED) goto invalid;
    if (dma_kept & (1UL << run->owner)) goto done;
    run->state = DMA_PENDING;
    if (dma_pending_tail) dma_runs[dma_pending_tail - 1].next = (u16)(first + 1);
    else dma_pending_head = first + 1;
    dma_pending_tail = first + 1;
    dma_pending += pages;
    ok = 1;
    goto done;

invalid:
    log = ++rdcv_stats.dma_bad_free == 1;
done:
    cpu_restore(f);
    if (log) rdcv_host->logf(RDCV_LOG_ERR, "vxd: invalid DMA free at %08x (%u bytes)\n", addr, size);
    return ok;
}

/* Any context. Pending and scrubbing runs were already safe to release. */
void rdcv_dma_keep(u32 owner)
{
    u32 f;
    if (owner >= RDCV_DMA_OWNERS) return;
    f = cpu_save_cli();
    if (dma_runs) dma_kept |= 1UL << owner;
    RDCV_DMA_WORK(DMA_WORK_RUN, 1);
    cpu_restore(f);
}

/* IF-enabled serialized arm control, before timer registration. */
void rdcv_dma_scrub_arm(void)
{
    u32 tail, slice;
    if (!dma_length || !dma_zero_ticks) return;
    slice = rdcv_host->budget_ms >= 2 ? 2000 : rdcv_host->budget_ms * 1000UL;
    tail = rdcv_clock_dma_tail_budget(slice);
    if (!tail) return;
    dma_page_us = rdcv_clock_dma_us(dma_zero_ticks);
    dma_page_us += dma_page_us / DMA_ZERO_HEADROOM_DIV + 1;
    if (dma_page_us + rdcv_clock_dma_overhead(tail, 1) <= tail)
        dma_scrub_budget = tail;
}

/* IF-enabled arm control, after successful publication of the generation. */
void rdcv_dma_scrub_arm_log(void)
{
    if (dma_length && !dma_scrub_budget)
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: DMA scrub cannot fit one page; freed pages will stay pending\n");
}

/* IF-enabled pump tail, no lock or interrupt depth. Only work and pump
   change the FIFO; an interrupt can keep live owners while zero is in flight. */
u32 rdcv_dma_scrub_tail(u32 *charged)
{
    RDCV_RESERVATION reservation;
    u32 origin[2], f, i, first, pages, left, room, maximum, words, release, remaining;
    struct dma_run *run;
    *charged = 0;
    if (!dma_pending_head || !dma_scrub_budget || !(cpu_flags() & 0x200) ||
        !rdcv_clock_work_context()) return dma_pending;
    cpu_tsc(origin);
    /* The caller set aside this much of the tail before reaching us, even
       if the clock refuses admission or there is no room for one page. */
    *charged = dma_scrub_budget;
    room = rdcv_dma_scrub_room();
    if (room > dma_scrub_budget) room = dma_scrub_budget;
    i = dma_pending_head - 1;
    run = &dma_runs[i];
    if (!room || rdcv_reserve_scrub(run->owner, room, origin, &reservation) != RDCV_OK) {
        rdcv_clock_scrub_check(origin, dma_scrub_budget);
        return dma_pending;
    }
    left = run->pages - run->scrubbed;
    remaining = run->pages - dma_release_pages;
    pages = left > RDCV_DMA_SCRUB_PAGES ? RDCV_DMA_SCRUB_PAGES : left;
    release = 0;
    maximum = 0;
    if (pages) {
        while (pages) {
            if (pages == left) {
                words = (i % 32 + remaining + 31) / 32;
                maximum = pages * dma_page_us + rdcv_clock_dma_overhead(room, words);
                if (maximum <= rdcv_dma_scrub_room()) {
                    release = remaining;
                    break;
                }
            }
            maximum = pages * dma_page_us + rdcv_clock_dma_overhead(room, 0);
            if (maximum <= rdcv_dma_scrub_room()) break;
            pages--;
        }
        if (!pages) goto done;
    } else {
        /* The entire run is clean. Return its suffix first so the FIFO
           slot cannot itself be allocated before the last word is returned. */
        release = (i + remaining - 1) % 32 + 1;
        if (release > remaining) release = remaining;
        maximum = rdcv_clock_dma_overhead(room, 1);
    }
    if (maximum > rdcv_dma_scrub_room()) goto done;

    if (pages) {
        f = cpu_save_cli();
        run->state = DMA_SCRUBBING;
        RDCV_DMA_WORK(DMA_WORK_CLAIM, 1);
        first = i + run->scrubbed;
        cpu_restore(f);

        while (pages) {
            dma_zero_page(dma_linear + first * 4096, DMA_WORK_ZERO);
            first++;
            run->scrubbed++;
            pages--;
        }
    }
    if (release) {
        dma_mark(i + remaining - release, release, 0);
        f = cpu_save_cli();
        dma_pending -= release;
        rdcv_stats.dma_used -= release;
        if (release == remaining) {
            dma_count--;
            dma_pending_head = run->next;
            if (!dma_pending_head) dma_pending_tail = 0;
            run->pages = 0;
            dma_release_pages = 0;
        } else dma_release_pages += release;
        cpu_restore(f);
    }
done:
    rdcv_reserve_end(&reservation);
    return dma_pending;
}

/* IF-enabled pump tail, outside callbacks, no lock or interrupt depth. */
u32 rdcv_dma_scrub(void)
{
    u32 charged;
    return rdcv_dma_scrub_tail(&charged);
}

/* Serialized pump tail. A disabled scrub never takes any tail budget. */
int rdcv_dma_needs_scrub(void)
{
    return dma_scrub_budget != 0 && dma_pending_head != 0;
}
