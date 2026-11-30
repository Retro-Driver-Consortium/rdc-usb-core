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
#include "rdcvlib.h"
#include "rdcvcpu.h"

/* ---- memory: one pool taken by rdcv_prepare (rdc-usb-windows's record 0003,
   section 6.1) ----

   _PageAllocate'd fixed, physically contiguous and below 4 GB (rdcvvmm.c). The first
   part is a heap for rdcv_alloc, the rest whole pages for rdcv_dma_alloc; nothing is
   given back to the system while Windows runs, but the whole pool on a failed arm
   (rdcv_heap_drop). */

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
