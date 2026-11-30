/* test_vxd_heap.c - the VxD helpers' memory: the pool split into a heap and whole
   DMA pages (design record 0035, sections 1 and 3.2; its section 9,
   test_vxd_heap.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. rdcvheap.c with the rest of hostlib/vxd on the fakes
   (vxdfake/all.h), the pool a page-aligned buffer of the test's own given to
   rdcv_heap_init as rdcv_prepare gives it: the heap's part as the host asks it
   and at most a quarter of the pool, whole pages; first fit, a block split with
   the rest kept, no split where the rest could not hold a block, blocks joined with
   the neighbour before, the one after and both on free; every block zeroed; the
   heap full, a size of 0 and a size that wraps refused; a free of a pointer outside
   the heap, of a pointer inside a block, and of a block not in use refused and
   logged, nothing changed; DMA pages page-aligned, zeroed, rounded up to whole
   pages, their physical address the pool's plus the offset, up to the pool's end
   and no further, never given back; the pool forgotten (rdcv_heap_drop); the
   counters. Exit 0 when every check holds. */
#include "vxdfake/all.h"

#define T_POOL_PAGES    32
#define T_POOL_PHYS     0x00340000UL

static unsigned char t_pool_mem[(T_POOL_PAGES + 1) * 4096];
static u32 t_lin;

static void body(void)
{
    for (;;) rdcv_yield();
}

/* the helpers at a VxD's start, the pool of pages pages filled with 0CCh so that a
   block not zeroed shows */
static void start(u32 heap_part, u32 pages)
{
    vxd_reset();
    t_host(body);
    th.heap_part = heap_part;
    rdcv_init(&th);
    t_lin = ((u32)t_pool_mem + 4095) & ~4095UL;
    memset((void *)t_lin, 0xCC, T_POOL_PAGES * 4096);
    rdcv_heap_init(t_lin, T_POOL_PHYS, pages * 4096UL);
}

static int all_zero(const void *p, u32 n)
{
    const unsigned char *q = (const unsigned char *)p;
    while (n--)
        if (*q++ != 0) return 0;
    return 1;
}

static u32 count(const char *hay, const char *needle)
{
    u32 n = 0;
    const char *p = hay;
    while ((p = strstr(p, needle)) != NULL) {
        n++;
        p += strlen(needle);
    }
    return n;
}

/* the free list: its blocks, by address, each free */
static u32 free_blocks(void)
{
    u32 n = 0;
    struct hblk *b;
    for (b = heap_free; b != NULL; b = b->next) {
        if (b->magic != HEAP_FREE) return 0xFFFFFFFFUL;
        if (b->next != NULL && b->next <= b) return 0xFFFFFFFFUL;
        n++;
    }
    return n;
}

/* a block's size as the heap keeps it: the header and the bytes, a multiple of 16 */
#define NEED(n)         (((n) + 16 + 15) & ~15UL)

static void test_split(void)
{
    u32 total;
    unsigned char *a, *b, *c;
    start(64UL * 1024, T_POOL_PAGES);
    CHECK(rdcv_stats.heap_size == 32UL * 1024, "the heap's part held at a quarter of a pool of 32 pages");
    CHECK(rdcv_stats.dma_pages == 24, "the rest whole DMA pages");
    a = (unsigned char *)rdcv_alloc(1000);
    CHECK(a == (unsigned char *)(t_lin + 16), "the first block at the heap's start, after its header");
    CHECK(((u32)a & 15) == 0, "a block aligned to 16 bytes");
    CHECK(heap_free == (struct hblk *)(t_lin + NEED(1000)), "split: the rest kept after the block");
    CHECK(heap_free->size == 32UL * 1024 - NEED(1000) && heap_free->next == NULL, "the rest's size");
    b = (unsigned char *)rdcv_alloc(1);
    CHECK(b == a + NEED(1000), "the next block taken from the rest");
    CHECK(rdcv_stats.heap_used == NEED(1000) + NEED(1), "the bytes in use, headers included");
    CHECK(rdcv_stats.allocs == 2, "two allocations counted");
    /* the rest exactly what the next asks: taken whole, no block of no bytes left */
    total = heap_free->size;
    c = (unsigned char *)rdcv_alloc(total - 16);
    CHECK(c != NULL && heap_free == NULL, "a block that fills the rest: the free list empty");
    CHECK(rdcv_stats.heap_used == 32UL * 1024, "every byte of the heap in use");
    /* a rest too small to hold a block: not split, the whole block given */
    start(64UL * 1024, T_POOL_PAGES);
    a = (unsigned char *)rdcv_alloc(32UL * 1024 - 16 - 48);
    CHECK(a != NULL && heap_free != NULL && heap_free->size == 48, "a rest of 48 bytes kept: room for a block");
    rdcv_free(a);
    a = (unsigned char *)rdcv_alloc(32UL * 1024 - 16 - 16);
    CHECK(a != NULL && heap_free == NULL, "a rest of 16 bytes, no room for a block: the whole block given");
    CHECK(((struct hblk *)a - 1)->size == 32UL * 1024, "its size the whole block's");
    CHECK(rdcv_stats.heap_used == 32UL * 1024, "and counted whole");
    rdcv_free(a);
    CHECK(rdcv_stats.heap_used == 0 && free_blocks() == 1 && heap_free->size == 32UL * 1024,
          "given back whole");
}

static void test_first_fit(void)
{
    unsigned char *a, *b, *c, *d, *e, *f;
    start(16UL * 1024, T_POOL_PAGES);
    a = (unsigned char *)rdcv_alloc(100);
    b = (unsigned char *)rdcv_alloc(300);
    c = (unsigned char *)rdcv_alloc(100);
    d = (unsigned char *)rdcv_alloc(600);
    e = (unsigned char *)rdcv_alloc(100);
    rdcv_free(b);
    rdcv_free(d);
    CHECK(free_blocks() == 3, "two holes and the rest, by address");
    f = (unsigned char *)rdcv_alloc(200);
    CHECK(f == b, "first fit: the first hole large enough, the lowest");
    f = (unsigned char *)rdcv_alloc(400);
    CHECK(f == d, "a block larger than the first hole's rest: the next hole");
    f = (unsigned char *)rdcv_alloc(700);
    CHECK(f == e + NEED(100), "larger than every hole: the rest");
    f = (unsigned char *)rdcv_alloc(48);
    CHECK(f == b + NEED(200), "a small block: the rest of the first hole");
    (void)a;
    (void)c;
}

static void test_join(void)
{
    unsigned char *a, *b, *c, *d, *x;
    u32 sa, sb, sc;
    start(16UL * 1024, T_POOL_PAGES);
    a = (unsigned char *)rdcv_alloc(200);
    b = (unsigned char *)rdcv_alloc(300);
    c = (unsigned char *)rdcv_alloc(400);
    d = (unsigned char *)rdcv_alloc(100);
    sa = NEED(200);
    sb = NEED(300);
    sc = NEED(400);
    /* both neighbours */
    rdcv_free(a);
    rdcv_free(c);
    CHECK(free_blocks() == 3, "two holes apart and the rest");
    rdcv_free(b);
    CHECK(free_blocks() == 2, "the middle freed: joined with both neighbours");
    CHECK(heap_free == (struct hblk *)a - 1 && heap_free->size == sa + sb + sc, "one block of the three");
    x = (unsigned char *)rdcv_alloc(sa + sb + sc - 16);
    CHECK(x == a, "the joined block given whole");
    rdcv_free(x);
    /* the one after only */
    start(16UL * 1024, T_POOL_PAGES);
    a = (unsigned char *)rdcv_alloc(200);
    b = (unsigned char *)rdcv_alloc(300);
    c = (unsigned char *)rdcv_alloc(400);
    d = (unsigned char *)rdcv_alloc(100);
    rdcv_free(c);
    rdcv_free(b);
    CHECK(free_blocks() == 2 && heap_free == (struct hblk *)b - 1 && heap_free->size == sb + sc,
          "joined with the block after it");
    /* the one before only */
    start(16UL * 1024, T_POOL_PAGES);
    a = (unsigned char *)rdcv_alloc(200);
    b = (unsigned char *)rdcv_alloc(300);
    c = (unsigned char *)rdcv_alloc(400);
    d = (unsigned char *)rdcv_alloc(100);
    rdcv_free(a);
    rdcv_free(b);
    CHECK(free_blocks() == 2 && heap_free == (struct hblk *)a - 1 && heap_free->size == sa + sb,
          "joined with the block before it");
    /* a block touching neither, between two in use: a hole of its own */
    rdcv_free(d);
    CHECK(free_blocks() == 2, "the last block joined with the rest");
    rdcv_free(c);
    CHECK(free_blocks() == 1 && heap_free->size == 16UL * 1024, "everything one block again");
    CHECK(rdcv_stats.heap_used == 0 && rdcv_stats.frees == 4, "the counters back to nothing in use");
    CHECK(rdcv_stats.heap_peak == sa + sb + sc + NEED(100), "the peak kept");
}

static void test_zeroed(void)
{
    unsigned char *a, *b;
    u32 i, ok = 1;
    start(16UL * 1024, T_POOL_PAGES);
    a = (unsigned char *)rdcv_alloc(500);
    CHECK(a != NULL && all_zero(a, 500), "a block of the pool's first use zeroed");
    memset(a, 0xAA, 500);
    rdcv_free(a);
    b = (unsigned char *)rdcv_alloc(500);
    CHECK(b == a && all_zero(b, 500), "a block given again zeroed");
    memset(b, 0xAA, 500);
    rdcv_free(b);
    /* every size from 1 to 64, each block zeroed to its end */
    for (i = 1; i <= 64; i++) {
        a = (unsigned char *)rdcv_alloc(i);
        if (a == NULL || !all_zero(a, NEED(i) - 16)) ok = 0;
        memset(a, 0x55, NEED(i) - 16);
        rdcv_free(a);
    }
    CHECK(ok, "every size zeroed to its block's end");
}

static void test_full(void)
{
    u32 n = 0, used;
    void *p, *last = NULL;
    start(16UL * 1024, T_POOL_PAGES);
    CHECK(rdcv_alloc(0) == NULL, "a size of 0 refused");
    CHECK(rdcv_alloc(0xFFFFFFF8UL) == NULL, "a size whose block's size wraps refused");
    CHECK(rdcv_alloc(0xFFFFFFFFUL) == NULL, "the largest size refused");
    CHECK(rdcv_stats.allocs == 0 && rdcv_stats.heap_used == 0, "nothing counted");
    while ((p = rdcv_alloc(1500)) != NULL) {
        last = p;
        n++;
    }
    CHECK(n == 16UL * 1024 / NEED(1500), "the heap full after as many blocks as it holds");
    CHECK(heap_free != NULL && heap_free->size == 16UL * 1024 % NEED(1500), "the rest too small, kept");
    CHECK(count(fake_e9, "vxd: OsAlloc: the heap is full\n") == 1, "the full heap logged, as the seam logged it");
    used = rdcv_stats.heap_used;
    CHECK(rdcv_alloc(16UL * 1024) == NULL, "a block larger than the heap refused");
    CHECK(rdcv_stats.heap_used == used && rdcv_stats.allocs == n, "a refusal changes nothing");
    rdcv_free(last);
    CHECK(rdcv_alloc(1500) == last, "room again once a block is freed");
    /* every byte in use, the free list empty: refused, and, as the seam had it,
       not logged (the line is written only where free blocks are too small) */
    start(16UL * 1024, T_POOL_PAGES);
    while (rdcv_alloc(1008) != NULL) n++;
    CHECK(heap_free == NULL && rdcv_stats.heap_used == 16UL * 1024, "every byte in use");
    CHECK(rdcv_alloc(16) == NULL, "refused with the free list empty");
    CHECK(count(fake_e9, "heap is full") == 0, "not logged there, as moved");
}

static void test_bad_free(void)
{
    unsigned char *a, *b, *dma;
    u32 phys, used, frees, local = 0;
    start(16UL * 1024, T_POOL_PAGES);
    a = (unsigned char *)rdcv_alloc(100);
    b = (unsigned char *)rdcv_alloc(100);
    dma = (unsigned char *)rdcv_dma_alloc(4096, &phys);
    used = rdcv_stats.heap_used;
    frees = rdcv_stats.frees;
    rdcv_free(NULL);
    CHECK(t_log_lines == 0 && rdcv_stats.frees == frees, "a free of NULL does nothing");
    rdcv_free(&local);
    CHECK(strstr(t_log, "vxd: OsFree: not a block of the heap") != NULL, "a pointer outside the pool refused and logged");
    rdcv_free(dma);
    CHECK(t_log_lines == 2, "a DMA page refused: past the heap's end");
    rdcv_free((void *)(t_lin + 8));
    CHECK(t_log_lines == 3, "a pointer below the first block's bytes refused");
    rdcv_free(a + 16);
    CHECK(t_log_lines == 4, "a pointer inside a block refused");
    CHECK(rdcv_stats.heap_used == used && rdcv_stats.frees == frees, "nothing counted for a refused free");
    CHECK(((struct hblk *)a - 1)->magic == HEAP_MAGIC && ((struct hblk *)b - 1)->magic == HEAP_MAGIC,
          "the blocks still in use");
    rdcv_free(a);
    CHECK(rdcv_stats.frees == frees + 1, "a's free taken");
    rdcv_free(a);
    CHECK(t_log_lines == 5 && rdcv_stats.frees == frees + 1, "a second free of a refused, logged");
    CHECK(rdcv_stats.heap_used == used - NEED(100), "and not counted again");
    CHECK(free_blocks() == 2, "the free list unchanged by it");
    CHECK(rdcv_alloc(100) == a, "the block given once only");
    CHECK(rdcv_alloc(100) != a, "and not twice");
}

static void test_dma(void)
{
    unsigned char *p, *q, *r;
    u32 phys = 0, phys2 = 0, i, n, ok;
    start(16UL * 1024, T_POOL_PAGES);
    CHECK(rdcv_stats.dma_pages == T_POOL_PAGES - 4, "the pages after the heap");
    p = (unsigned char *)rdcv_dma_alloc(1, &phys);
    CHECK(p == (unsigned char *)(t_lin + 16UL * 1024), "the first page after the heap's part");
    CHECK(((u32)p & 4095) == 0, "page-aligned");
    CHECK(phys == T_POOL_PHYS + 16UL * 1024, "its physical address the pool's plus the offset");
    CHECK(all_zero(p, 4096), "the whole page zeroed");
    CHECK(rdcv_stats.dma_used == 1, "one page counted for one byte");
    q = (unsigned char *)rdcv_dma_alloc(4097, &phys2);
    CHECK(q == p + 4096 && phys2 == phys + 4096, "the next run follows: 4,097 bytes");
    CHECK(rdcv_stats.dma_used == 3 && all_zero(q, 8192), "two pages, zeroed");
    r = (unsigned char *)rdcv_dma_alloc(4096, &phys2);
    CHECK(r == q + 8192 && phys2 == phys + 3 * 4096, "4,096 bytes: one page");
    /* never given back: a free refused, the page not given again */
    memset(r, 0xAA, 4096);
    rdcv_free(r);
    q = (unsigned char *)rdcv_dma_alloc(4096, &phys2);
    CHECK(q == r + 4096, "a page freed is not given again");
    CHECK(rdcv_dma_alloc(0, &phys2) == NULL, "a size of 0 refused");
    CHECK(rdcv_dma_alloc(0xFFFFF001UL, &phys2) == NULL, "a size whose pages wrap refused");
    /* to the pool's end exactly, then nothing */
    n = T_POOL_PAGES - 4 - 5;
    p = (unsigned char *)rdcv_dma_alloc(n * 4096, &phys);
    CHECK(p != NULL && p + n * 4096 == (unsigned char *)(t_lin + T_POOL_PAGES * 4096), "the last pages, to the pool's end");
    ok = 1;
    for (i = 0; i < n * 4096; i += 4096)
        if (p[i] != 0 || p[i + 4095] != 0) ok = 0;
    CHECK(ok, "each zeroed");
    CHECK(rdcv_stats.dma_used == T_POOL_PAGES - 4, "every page counted");
    phys2 = 0x1234;
    CHECK(rdcv_dma_alloc(1, &phys2) == NULL, "past the pool's end: refused");
    CHECK(phys2 == 0x1234, "no address written on a refusal");
    CHECK(count(fake_e9, "vxd: OsDmaAlloc: no pages left\n") == 3, "each refusal logged, as the seam logged it");
    CHECK(rdcv_alloc(100) != NULL, "the heap untouched by the pages");
}

/* a pool whose quarter is not whole pages, and a part below a quarter */
static void test_parts(void)
{
    start(64UL * 1024, 10);
    CHECK(rdcv_stats.heap_size == 8192, "a quarter of 10 pages rounded down to whole pages");
    CHECK(rdcv_stats.dma_pages == 8, "the rest whole pages");
    start(8192, T_POOL_PAGES);
    CHECK(rdcv_stats.heap_size == 8192 && rdcv_stats.dma_pages == T_POOL_PAGES - 2, "a part below a quarter kept as asked");
    /* a pool of a size not whole pages: its tail not handed out */
    vxd_reset();
    t_host(body);
    th.heap_part = 4096;
    rdcv_init(&th);
    rdcv_heap_init(t_lin, T_POOL_PHYS, 4 * 4096 + 100);
    CHECK(rdcv_stats.heap_size == 4096 && rdcv_stats.dma_pages == 3, "a pool's tail short of a page not counted");
}

/* a block forged outside the heap, its header as a block in use: below the heap's
   start and at its end (the first DMA page), each refused by the heap's bounds */
static void test_forged(void)
{
    struct hblk *below, *above;
    u32 frees;
    start(16UL * 1024, T_POOL_PAGES);
    vxd_reset();
    t_host(body);
    th.heap_part = 16UL * 1024;
    rdcv_init(&th);
    rdcv_heap_init(t_lin + 4096, T_POOL_PHYS + 4096, (T_POOL_PAGES - 1) * 4096UL);
    below = (struct hblk *)(t_lin + 4096 - 64);
    above = (struct hblk *)(t_lin + 4096 + 16UL * 1024);
    below->magic = above->magic = HEAP_MAGIC;
    below->size = above->size = 64;
    below->next = above->next = NULL;
    frees = rdcv_stats.frees;
    rdcv_free(below + 1);
    CHECK(rdcv_stats.frees == frees && t_log_lines == 1, "a block forged below the heap's start refused");
    rdcv_free(above + 1);
    CHECK(rdcv_stats.frees == frees && t_log_lines == 2, "a block forged at the heap's end refused");
    CHECK(free_blocks() == 1 && heap_free->size == 16UL * 1024, "the free list untouched");
}

/* the peak: the most in use at once, kept after frees */
static void test_peak(void)
{
    void *a, *b;
    start(16UL * 1024, T_POOL_PAGES);
    a = rdcv_alloc(4000);
    rdcv_free(a);
    b = rdcv_alloc(100);
    CHECK(rdcv_stats.heap_peak == NEED(4000), "the peak kept after a free and a smaller block");
    CHECK(rdcv_stats.heap_used == NEED(100), "the bytes in use now");
    CHECK(rdcv_stats.allocs == 2 && rdcv_stats.frees == 1, "the allocations and frees counted");
    rdcv_free(b);
}

static void test_drop(void)
{
    u32 phys;
    void *a;
    start(16UL * 1024, T_POOL_PAGES);
    a = rdcv_alloc(100);
    rdcv_heap_drop();
    CHECK(rdcv_stats.heap_size == 0 && rdcv_stats.dma_pages == 0, "the pool forgotten");
    CHECK(rdcv_alloc(16) == NULL, "nothing allocated after it");
    CHECK(rdcv_dma_alloc(4096, &phys) == NULL, "no page after it");
    rdcv_free(a);
    CHECK(rdcv_stats.frees == 0, "a block of the forgotten pool not taken back");
}

int main(void)
{
    (void)fake_timers_of;       /* the fake's time-outs, not used here */
    (void)fake_run_ms;
    test_split();
    test_first_fit();
    test_join();
    test_zeroed();
    test_full();
    test_bad_free();
    test_dma();
    test_parts();
    test_forged();
    test_peak();
    test_drop();
    printf("test_vxd_heap: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
