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
   and no further; split-pool pages reclaimed after scrub; the pool forgotten; the
   counters. Exit 0 when every check holds. */
static void dma_work(unsigned kind, unsigned long amount);
static void dma_clock_work(void);
#define RDCV_DMA_CLOCK_WORK() dma_clock_work()
static void *dma_metadata_alloc(unsigned long bytes);
#define RDCV_DMA_METADATA_ALLOC(bytes) dma_metadata_alloc(bytes)
#define RDCV_DMA_WORK(kind, amount) dma_work((kind), (amount))
#include "vxdfake/all.h"
#include "vxdfake/service.h"
#include "rdcuhost.h"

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

/* Host control before prepare. Keep the range poisoned until the last step. */
#define PAGE 4096UL
#define TEST_DMA_PAGES 8192
static u32 work_words, work_runs, work_zero, work_exclusion_max, work_bits, work_fits;
static int work_unexcluded, work_unreserved;
static u32 metadata_fail;
static int keep_on_claim, saw_claim;
static u32 zero_us, zero_irq_us, scan_ticks, scan_clock_us;
static u32 arm_clock_ops, arm_excluded_us;
static int measure_arm, measure_scrub;

static void dma_clock_work(void)
{
    if (measure_scrub) fake_advance(8);
    if (!measure_arm) return;
    arm_clock_ops++;
    if (!(cpu_flags() & 0x200)) arm_excluded_us += 8;
    fake_advance(8);
}

static void keep_at_restore(void);
static u32 work_flags;
static unsigned char range_mem[(TEST_DMA_PAGES + 2) * PAGE];

static void split_host(u32 pages)
{
    vxd_reset();
    rdcv_heap_drop();
    work_words = work_runs = work_zero = work_exclusion_max = work_flags = 0;
    work_unexcluded = work_unreserved = 0;
    work_bits = work_fits = 0;
    metadata_fail = 0;
    keep_on_claim = saw_claim = 0;
    zero_us = 25;
    zero_irq_us = scan_ticks = scan_clock_us = 0;
    t_host(body);
    th.host_size = sizeof(th);
    th.dma_lin = (((u32)range_mem + 8191) & ~8191UL);
    th.dma_phys = 0x401000;
    th.dma_bytes = pages * PAGE;
    th.ladder[0] = 128;
    th.ladder[1] = 0;
    memset((void *)th.dma_lin, 0xCC, th.dma_bytes);
    rdcv_init(&th);
}

static void test_prepare_range(void)
{
    u32 i, pages, phys, lin, bytes, high;
    static const struct { u32 lin, phys, bytes, max; } bad[] = {
        {0, 0x401000, 16 * PAGE, 0xFFFFF},
        {1, 0x401000, 16 * PAGE, 0xFFFFF},
        {0x100000, 0, 16 * PAGE, 0xFFFFF},
        {0x100000, 0x401001, 16 * PAGE, 0xFFFFF},
        {0x100000, 0x401000, 0, 0xFFFFF},
        {0x100000, 0x401000, 15 * PAGE, 0xFFFFF},
        {0x100000, 0x401000, 16 * PAGE + 1, 0xFFFFF},
        {0x100000, 0x401000, (TEST_DMA_PAGES + 1) * PAGE, 0xFFFFF},
        {0xFFFF0000, 0x401000, 17 * PAGE, 0xFFFFF},
        {0x100000, 0xFFFF0000, 17 * PAGE, 0xFFFFF},
        {0x100000, 0x401000, 16 * PAGE, 0x40F}
    };
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        split_host(16);
        th.dma_lin = bad[i].lin;
        th.dma_phys = bad[i].phys;
        th.dma_bytes = bad[i].bytes;
        th.max_phys_page = bad[i].max;
        /* If validation is lost, refuse the fake pool before using the address. */
        fake_refuse_rungs = 1;
        CHECK(rdcv_prepare_qualified() == RDCV_ERR_DMA && !fake_page_allocs,
              "invalid DMA shape refused before VMM allocation");
    }
    split_host(16);
    if (!fake_pool) {
        CHECK(rdcv_prepare_qualified() == RDCV_OK, "initialize the fake pool");
        rdcv_heap_drop();
        split_host(16);
    }
    th.dma_lin = ((u32)fake_pool + PAGE - 1) & ~(PAGE - 1);
    memset((void *)th.dma_lin, 0xCC, th.dma_bytes);
    CHECK(rdcv_prepare_qualified() == RDCV_ERR_DMA && fake_page_frees == 1 &&
          *(unsigned char *)th.dma_lin == 0xCC, "overlap frees pool before touching range");
    split_host(16);
    metadata_fail = 2;
    CHECK(rdcv_prepare_qualified() == RDCV_ERR_NOPOOL && fake_page_frees == 1 &&
          *(unsigned char *)th.dma_lin == 0xCC, "metadata failure leaves range poisoned");
    split_host(16);
    fake_refuse_rungs = 1;
    CHECK(rdcv_prepare_qualified() == RDCV_ERR_NOPOOL &&
          *(unsigned char *)th.dma_lin == 0xCC, "pool refusal leaves range poisoned");
    split_host(16);
    fake_no_mech1 = 1;
    CHECK(rdcv_prepare_qualified() == RDCV_ERR_NOPCI && fake_page_frees == 1 &&
          *(unsigned char *)th.dma_lin == 0xCC, "PCI refusal leaves range poisoned");
    split_host(16);
    CHECK(rdcv_prepare_qualified() == RDCV_OK, "valid split prepare");
    rdcv_pool(&pages, &phys, &lin);
    CHECK(pages == 128 && phys == 0 && lin != 0 && fake_page_flags == 8 &&
          rdcv_stats.heap_size == 128 * PAGE, "split pool is fixed heap only");
    rdcv_dma_range(&lin, &phys, &bytes, &high);
    CHECK(lin == th.dma_lin && phys == th.dma_phys && bytes == th.dma_bytes &&
          high == 0 && all_zero((void *)lin, bytes), "prepare zeroed the supplied range");
    *(unsigned char *)th.dma_lin = 0xCC;
    CHECK(rdcv_arm() != RDCV_OK && fake_page_frees == 1 &&
          *(unsigned char *)th.dma_lin == 0xCC &&
          rdcv_alloc(16) == NULL && rdcv_dma_alloc(1, &phys) == NULL,
          "failed arm drops both allocators and leaves range alone");
}

static void test_range_fit(void)
{
    u32 phys = 0, high, lin, bytes;
    void *p;
    split_host(32);
    CHECK(rdcv_prepare_qualified() == RDCV_OK, "fit fixture prepared");
    p = rdcv_dma_alloc_within(PAGE, 2 * PAGE, 0, 2, &phys);
    CHECK(p == (void *)(th.dma_lin + PAGE) && phys == th.dma_phys + PAGE &&
          rdcv_stats.dma_align_loss == 1, "physical alignment with different linear alignment");
    CHECK(rdcv_dma_alloc_within(16 * PAGE, PAGE, 16 * PAGE, 1, &phys) ==
          (void *)(th.dma_lin + 15 * PAGE) && rdcv_stats.dma_boundary_loss != 0,
          "boundary moves the run to the next window");
    CHECK(rdcv_dma_alloc(1, &phys) == (void *)th.dma_lin, "first fit reuses low hole");
    rdcv_dma_range(&lin, &phys, &bytes, &high);
    CHECK(high == 31 * PAGE && rdcv_stats.dma_peak == 18, "peak and high-water reading");
    CHECK(rdcv_dma_alloc(bytes, &phys) == NULL, "occupied range refuses request");
    CHECK(rdcv_stats.dma_align_loss == 1 && rdcv_stats.dma_boundary_loss == 13,
          "discarded extents do not count as allocation loss");
    split_host(32);
    CHECK(rdcv_prepare_qualified() == RDCV_OK, "loss fixture prepared");
    CHECK(rdcv_dma_alloc_within(PAGE, 2 * PAGE, 0, 2, &phys) != NULL,
          "loss fixture leaves an unaligned low hole");
    CHECK(rdcv_dma_alloc_within(2 * PAGE, 2 * PAGE, 0, 2, &phys) ==
          (void *)(th.dma_lin + 3 * PAGE) && rdcv_stats.dma_align_loss == 2,
          "alignment loss counts only the chosen extent");
    split_host(16);
    th.dma_lin += PAGE;
    th.dma_phys += PAGE;
    CHECK(rdcv_prepare_qualified() == RDCV_OK, "reverse alignment fixture prepared");
    CHECK(rdcv_dma_alloc_within(PAGE, 2 * PAGE, 0, 1, &phys) == (void *)th.dma_lin &&
          phys == th.dma_phys, "physical alignment accepts a misaligned linear address");
}

static void bad_run_free(void *ptr, u32 bytes);

static void test_range_lifetime(void)
{
    u32 phys, bad;
    unsigned char *a, *b;
    split_host(16);
    CHECK(rdcv_prepare_qualified() == RDCV_OK, "lifetime fixture prepared");
    a = rdcv_dma_alloc_within(5 * PAGE, PAGE, 0, 1, &phys);
    b = rdcv_dma_alloc_within(11 * PAGE, PAGE, 0, 2, &phys);
    if (!a || !b) { CHECK(0, "allocate two adjacent runs"); return; }
    memset(a, 0xCC, 5 * PAGE);
    bad = rdcv_stats.dma_bad_free;
    CHECK(!rdcv_dma_free(a + PAGE, 4 * PAGE), "interior pointer refused");
    CHECK(!rdcv_dma_free(a, 4 * PAGE), "short free refused");
    CHECK(!rdcv_dma_free(a, 6 * PAGE), "enlarged free refused");
    CHECK(!rdcv_dma_free(a, 16 * PAGE), "free spanning adjacent runs refused");
    CHECK(!rdcv_dma_free(a - PAGE, PAGE), "outside pointer refused");
    CHECK(rdcv_stats.dma_bad_free == bad + 5, "all invalid frees counted");
    bad_run_free(a + PAGE, 4 * PAGE);
    bad_run_free(a, 4 * PAGE);
    bad_run_free(a, 6 * PAGE);
    bad_run_free(a, 16 * PAGE);
    bad_run_free((void *)(th.dma_lin - PAGE), PAGE);
    bad = rdcv_stats.dma_bad_free;
    rdcv_dma_keep(2);
    CHECK(!rdcv_dma_free(b, 11 * PAGE) && rdcv_stats.dma_bad_free == bad,
          "kept owner's free is silent");
    CHECK(rdcv_dma_free(a, 5 * PAGE), "other owner can free");
    CHECK(!rdcv_dma_free(a, 5 * PAGE) && rdcv_stats.dma_bad_free == bad + 1,
          "duplicate before scrub refused");
    bad_run_free(a, 5 * PAGE);
    CHECK(rdcv_dma_alloc(1, &phys) == NULL, "pending pages cannot be allocated");
    CHECK(rdcv_dma_scrub() == 5 && a[0] == 0xCC, "no scrub without clock admission");
}

/* Qualified prepare control. Fail the selected metadata allocation. */
static void *dma_metadata_alloc(u32 bytes)
{
    if (metadata_fail && !--metadata_fail) return NULL;
    return rdcv_alloc(bytes);
}

/* Fake the time of each batch of metadata operations and of zeroing. */
static void dma_work(unsigned kind, u32 amount)
{
    if (kind == DMA_WORK_CALIBRATE) {
        fake_advance(zero_us);
        return;
    }
    if (kind == DMA_WORK_ZERO) {
        work_zero += amount;
        if (!(cpu_flags() & 0x200) || !reservation_depth ||
            reservations[reservation_depth - 1].kind != RDCV_RESERVE_SYNC ||
            reservations[reservation_depth - 1].maximum > dma_scrub_budget)
            work_unreserved = 1;
        fake_advance(amount * zero_us);
        if (zero_irq_us) {
            RDCV_RESERVATION irq;
            u32 f = cpu_save_cli();
            if (rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 60, &irq) == RDCV_OK) {
                fake_advance(zero_irq_us);
                zero_irq_us = 0;
                rdcv_reserve_end(&irq);
            }
            cpu_restore(f);
        }
        return;
    }
    if (kind == DMA_WORK_CLAIM && keep_on_claim) fake_irq_hook = keep_at_restore;
    if (kind == DMA_WORK_CLAIM || kind == DMA_WORK_RUN) {
        if (cpu_flags() & 0x200) work_unexcluded = 1;
    }
    if (kind == DMA_WORK_WORD) work_words += amount;
    if (kind == DMA_WORK_RUN) work_runs += amount;
    if (kind == DMA_WORK_BIT) work_bits += amount;
    if (kind == DMA_WORK_FIT) work_fits += amount;
    if (scan_ticks && (kind == DMA_WORK_BIT || kind == DMA_WORK_FIT || kind == DMA_WORK_WORD)) {
        /* Charge CPU cycles at 60 MHz, including the loop around each step. */
        u32 cost = kind == DMA_WORK_FIT ? 120 : 24;
        scan_clock_us += amount * cost;
        fake_advance(scan_clock_us / scan_ticks);
        scan_clock_us %= scan_ticks;
    }
    if (!(cpu_flags() & 0x200)) {
        work_flags += amount;
        fake_advance(amount);
    }
}

static unsigned char saved_runs[TEST_DMA_PAGES * sizeof(struct dma_run)];
static u32 saved_bitmap[TEST_DMA_PAGES / 32 + 1];

static void bad_run_free(void *ptr, u32 bytes)
{
    u32 bad = rdcv_stats.dma_bad_free;
    u32 run_bytes = dma_capacity * sizeof(*dma_runs);
    u32 map_bytes = ((rdcv_stats.dma_pages + 31) / 32) * sizeof(*dma_bitmap);
    memcpy(saved_runs, dma_runs, run_bytes);
    memcpy(saved_bitmap, dma_bitmap, map_bytes);
    CHECK(!rdcv_dma_free(ptr, bytes) && rdcv_stats.dma_bad_free == bad + 1,
          "bad free refused and counted");
    CHECK(!memcmp(saved_runs, dma_runs, run_bytes) &&
          !memcmp(saved_bitmap, dma_bitmap, map_bytes), "bad free leaves metadata byte-identical");
}

static int timed_range(u32 pages, u32 page_us, u32 tail)
{
    RDCV_CLOCK_PROFILE profile;
    split_host(pages);
    zero_us = page_us;
    fake_tsc_present = 1;
    if (rdcv_prepare_qualified() != RDCV_OK) return 0;
    service_profile(&profile, 0x030A);
    service_tsc_select(&profile);
    profile.CallbackUs = th.callback_us = 1500;
    profile.PumpTailUs = tail;
    profile.VpicdEntryUs = profile.VpicdExitUs = 5;
    profile.ForeignUs = 5;
    profile.Irq0ServiceUs = 4;
    profile.SetIfOffUs = profile.SetLockUs = tail + 25 + 60;
    profile.BoundaryUs = th.boundary_us = profile.PumpTailUs + 25;
    profile.Inventory[0].LockUs = profile.SetLockUs - profile.BoundaryUs;
    profile.Inventory[0].IfOffUs = profile.SetIfOffUs - profile.BoundaryUs;
    profile.Actual[0] = profile.Inventory[0];
    if (!service_admit(profile)) {
        CHECK(0, "scrub clock profile qualifies");
        return 0;
    }
    arm_clock_ops = arm_excluded_us = 0;
    measure_arm = 1;
    {
        int result = rdcv_arm();
        measure_arm = 0;
        return result == RDCV_OK;
    }
}

static void test_arm_calibration(void)
{
    if (!timed_range(16, 25, 325)) { CHECK(0, "calibration fixture arms"); return; }
    CHECK(arm_clock_ops && !arm_excluded_us, "arm calibrates scrub with interrupts enabled");
}

static void test_fragmented_callback(void)
{
    RDCV_RESERVATION reservation;
    u32 i, phys, begin;
    if (!timed_range(TEST_DMA_PAGES, 25, 325)) {
        CHECK(0, "slow CPU fragmentation fixture arms");
        return;
    }
    for (i = 0; i < TEST_DMA_PAGES / 32; i++) dma_bitmap[i] = 0xAAAAAAAAUL;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, th.callback_us, &reservation) == RDCV_OK,
          "fragmented allocation has a callback reservation");
    scan_ticks = 60;
    begin = fake_us;
    /* Physical base is an odd page, so every free even slot is misaligned. */
    CHECK(rdcv_dma_alloc_within(PAGE, 2 * PAGE, 0, 0, &phys) == NULL,
          "misaligned alternating extents cannot satisfy the allocation");
    scan_ticks = 0;
    rdcv_reserve_end(&reservation);
    CHECK(work_fits && running && fake_us - begin <= th.callback_us,
          "fragmented allocation fits the callback on a slow CPU");
}

static int qualified_range(u32 pages)
{
    return timed_range(pages, 25, 325);
}

static void keep_at_restore(void)
{
    fake_irq_hook = NULL;
    if (keep_on_claim) {
        saw_claim = dma_runs[dma_pending_head - 1].state == DMA_SCRUBBING;
        keep_on_claim = 0;
    }
    rdcv_dma_keep(1);
}

static void test_scrub(void)
{
    RDCV_RESERVATION r;
    u32 phys, begin;
    unsigned char *p;
    if (!qualified_range(16)) { CHECK(0, "qualified scrub fixture arms"); return; }
    p = rdcv_dma_alloc_within(5 * PAGE, PAGE, 0, 1, &phys);
    if (!p) { CHECK(0, "scrub run allocated"); return; }
    memset(p, 0xCC, 5 * PAGE);
    fake_irq_hook = keep_at_restore;
    CHECK(rdcv_dma_free(p, 5 * PAGE), "free commits before keep at restore");
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, 30, &r) == RDCV_OK,
          "short enclosing reservation begins");
    CHECK(rdcv_dma_scrub() == 5 && p[0] == 0xCC, "short reservation skips scrub");
    rdcv_reserve_end(&r);
    begin = fake_us;
    keep_on_claim = 1;
    CHECK(rdcv_dma_scrub() == 5 && work_zero == 4 && p[4 * PAGE] == 0xCC &&
          all_zero(p, 4 * PAGE), "first scrub zeros exactly four pages");
    CHECK(saw_claim, "keep at the scrub claim boundary sees a complete claim");
    CHECK(fake_us - begin <= dma_scrub_budget && !work_unreserved && !work_unexcluded,
          "scrub work uses capped SYNC and excluded metadata");
    bad_run_free(p, 5 * PAGE);
    CHECK(rdcv_dma_scrub() == 0 && all_zero(p, 5 * PAGE), "last scrub releases zeroed run");
    CHECK(!rdcv_dma_alloc_within(PAGE, PAGE, 0, 1, &phys), "kept owner refuses allocation");
    CHECK(rdcv_dma_alloc(5 * PAGE, &phys) == p, "first fit after scrub");
}

static void test_clean_scrub_release(void)
{
    u32 phys;
    void *p;
    if (!qualified_range(96)) { CHECK(0, "clean release fixture arms"); return; }
    if (rdcv_dma_alloc(31 * PAGE, &phys) != (void *)th.dma_lin) {
        CHECK(0, "clean release prefix allocated");
        return;
    }
    p = rdcv_dma_alloc(34 * PAGE, &phys);
    if (p != (void *)(th.dma_lin + 31 * PAGE) || !rdcv_dma_free(p, 34 * PAGE)) {
        CHECK(0, "clean release run pending");
        return;
    }

    /* Model a pass that finished zeroing but had no room to release bitmap
       words. The prepared pages are already zero and have not been written. */
    dma_runs[31].state = DMA_SCRUBBING;
    dma_runs[31].scrubbed = 34;

    /* The clean run spans three words, with one page in the last word. */
    work_words = 0;
    CHECK(rdcv_dma_scrub() == 33 && work_words == 1,
          "clean scrub releases only one budgeted bitmap word");
    work_words = 0;
    CHECK(rdcv_dma_scrub() == 1 && work_words == 1, "clean scrub releases the middle word");
    work_words = 0;
    CHECK(rdcv_dma_scrub() == 0 && work_words == 1, "clean scrub releases the slot word last");
    CHECK(rdcv_dma_alloc(34 * PAGE, &phys) == p, "fully released run can be allocated again");
}

static void test_pump_scrub(void)
{
    unsigned char *p;
    u32 phys, begin;
    RDCV_CLOCK_LIMITS limits;
    if (!qualified_range(16)) { CHECK(0, "qualified pump scrub fixture arms"); return; }
    p = rdcv_dma_alloc_within(4 * PAGE, PAGE, 0, 1, &phys);
    if (!p) { CHECK(0, "pump scrub run allocated"); return; }
    memset(p, 0xCC, 4 * PAGE);
    CHECK(rdcv_dma_free(p, 4 * PAGE), "pump scrub run pending");
    begin = fake_us;
    vxd_event(0, NULL);
    CHECK(all_zero(p, 4 * PAGE) && work_zero == 4 && !work_unreserved,
          "pump tail invokes scrub in its own reservation");
    CHECK(service_limits(limits) && limits.PumpTailUs >= dma_scrub_budget &&
          limits.ArmUs >= limits.PumpTailUs && fake_us - begin >= 4 * 25 && running,
          "pump tail bound and ArmUs include scrubbing");
}

static void test_scrub_at_slice_edge(void)
{
    u32 i, phys, f, begin;
    unsigned char *p;
    if (!qualified_range(16)) { CHECK(0, "slice edge fixture arms"); return; }
    p = rdcv_dma_alloc(5 * PAGE, &phys);
    if (!p) { CHECK(0, "slice edge run allocated"); return; }
    memset(p, 0xCC, 5 * PAGE);
    CHECK(rdcv_dma_free(p, 5 * PAGE), "slice edge run pending");
    for (i = 0; i < RDCV_DEFER_SLOTS; i++) rdcv_defer_record(i, 5);
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "slice edge starts slice");
    fake_advance(slice_us - pump_tail_us - 20);
    begin = fake_us;
    measure_scrub = 1;
    rdcv_dma_scrub_tail(&dma_scrub_tail);
    measure_scrub = 0;
    CHECK(work_zero && dma_scrub_tail == dma_scrub_budget &&
          fake_us - begin <= dma_scrub_tail &&
          dma_scrub_tail <= pump_tail_us - 20 - RDCV_DEFER_SLOTS * 5,
          "scrub charges planning and admission and leaves the full deferred scan");
    f = cpu_save_cli();
    pump_tail(1);
    cpu_restore(f);
    CHECK(running && defer_handle, "scrub and a full deferred scan fit at the slice edge");
}

static void test_scrub_interleave(int partial)
{
    u32 phys;
    unsigned char *low, *a, *live, *b, *inserted;
    if (!qualified_range(32)) { CHECK(0, "interleave fixture arms"); return; }
    low = rdcv_dma_alloc(PAGE, &phys);
    a = rdcv_dma_alloc(5 * PAGE, &phys);
    live = rdcv_dma_alloc(PAGE, &phys);
    b = rdcv_dma_alloc(PAGE, &phys);
    if (!low || !a || !live || !b) { CHECK(0, "interleave runs allocated"); return; }
    low[0] = a[0] = live[0] = b[0] = 0xCC;
    CHECK(rdcv_dma_free(low, PAGE) && rdcv_dma_scrub() == 0, "low hole prepared");
    CHECK(rdcv_dma_free(a, 5 * PAGE) && rdcv_dma_free(b, PAGE), "two runs pending");
    if (partial) CHECK(rdcv_dma_scrub() == 6 && a[0] == 0, "first run partly scrubbed");
    inserted = rdcv_dma_alloc(PAGE, &phys);
    if (inserted != low) { CHECK(0, "insert into the earlier hole"); return; }
    inserted[0] = 0xDD;
    if (!partial) rdcv_dma_scrub();
    CHECK(rdcv_dma_scrub() == 1 && inserted[0] == 0xDD && all_zero(a, 5 * PAGE),
          partial ? "resume survives insertion" : "pending claim survives insertion");
    CHECK(rdcv_dma_scrub() == 0 && live[0] == 0xCC && b[0] == 0,
          "completion advances to the next pending run");
}

static void test_slow_scrub(void)
{
    u32 phys, i;
    unsigned char *p;
    if (!timed_range(16, 95, 300)) { CHECK(0, "short tail fixture arms"); return; }
    p = rdcv_dma_alloc(5 * PAGE, &phys);
    if (!p) { CHECK(0, "slow scrub run allocated"); return; }
    memset(p, 0xCC, 5 * PAGE);
    CHECK(rdcv_dma_free(p, 5 * PAGE), "slow scrub run pending");
    CHECK(dma_scrub_budget <= 300 - (20 + RDCV_DEFER_SLOTS * 5),
          "scrub leaves room for the full deferred tail scan");
    zero_irq_us = 52;
    vxd_event(0, NULL);
    CHECK(running && !zero_irq_us && work_zero > 0 && work_zero < 4,
          "short pump tail admits a smaller scrub with interrupt time");
    CHECK(dma_page_us == rdcv_clock_dma_us(dma_zero_ticks) +
          rdcv_clock_dma_us(dma_zero_ticks) / 8 + 1 && work_zero == 1, "scrub sizing preserves the measured rate and headroom");
    for (i = 0; i < 5 && rdcv_dma_needs_scrub(); i++) vxd_event(0, NULL);
    CHECK(running && all_zero(p, 5 * PAGE) && rdcv_dma_alloc(5 * PAGE, &phys) == p,
          "slow scrub returns pages without a span fault");
}

static void test_scrub_unavailable(void)
{
    unsigned char *p;
    u32 phys;
    if (!timed_range(16, 400, 240)) { CHECK(0, "no-fit scrub fixture arms"); return; }
    CHECK(strstr(t_log, "DMA scrub cannot fit one page") != NULL,
          "arm logs insufficient room for one scrub page");
    p = rdcv_dma_alloc(PAGE, &phys);
    if (!p) { CHECK(0, "no-fit scrub run allocated"); return; }
    p[0] = 0xCC;
    CHECK(rdcv_dma_free(p, PAGE), "no-fit scrub run pending");
    phys = t_log_lines;
    vxd_event(0, NULL);
    vxd_event(0, NULL);
    CHECK(t_log_lines == phys && running && p[0] == 0xCC,
          "no-fit scrub remains pending with one arm log");
}

static void test_cross_word_fit(void)
{
    u32 phys = 0;
    void *p;
    split_host(64);
    if (rdcv_prepare_qualified() != RDCV_OK) { CHECK(0, "cross-word fixture prepares"); return; }

    /* Pages 31 and 32 form the only two-page hole. The second word
       considered alone has only isolated free pages. */
    dma_bitmap[0] = 0x7FFFFFFFUL;
    dma_bitmap[1] = 0xAAAAAAAAUL;
    p = rdcv_dma_alloc(2 * PAGE, &phys);
    CHECK(p == (void *)(th.dma_lin + 31 * PAGE) && phys == th.dma_phys + 31 * PAGE,
          "first fit spans into a word of isolated holes");
}

static void test_fragmented(void)
{
    RDCU_DMA_NEED need = {0};
    u32 i, phys, begin;
    int filled = 1;
    need.Base = TEST_DMA_PAGES;
    need.Align = PAGE;
    split_host(need.Base);
    CHECK(rdcv_prepare_qualified() == RDCV_OK && dma_capacity == need.Base,
          "run table has one row for every page of the need");
    for (i = 0; i < need.Base; i++) {
        if (rdcv_dma_alloc_within(1, need.Align, 0, i & 1, &phys) !=
            (void *)(th.dma_lin + i * PAGE)) { filled = 0; break; }
    }
    CHECK(filled, "one single-page run per page without exhausting the table early");
    if (!filled) return;
    work_words = work_runs = 0;
    begin = fake_us;
    rdcv_dma_keep(1);
    work_exclusion_max = fake_us - begin;
    CHECK(work_runs == 1 && !work_unexcluded && work_exclusion_max <= 400,
          "keep publishes its owner bit with IF clear");
    for (i = 0; i < TEST_DMA_PAGES; i += 2)
        if (!rdcv_dma_free((void *)(th.dma_lin + i * PAGE), 1)) filled = 0;
    CHECK(filled, "fragmented range has alternating kept and pending runs");
    /* Model alternating available pages without spending a pump pass per run. */
    for (i = 0; i < TEST_DMA_PAGES / 32; i++) saved_bitmap[i] = 0xAAAAAAAAUL;
    saved_bitmap[i] = 0xFFFFFFFFUL;
    dma_bitmap = saved_bitmap;
    rdcv_stats.dma_pages++;
    dma_capacity = TEST_DMA_PAGES + 1;
    work_words = work_runs = work_bits = work_fits = 0;
    begin = fake_us;
    CHECK(!rdcv_dma_alloc(2 * PAGE, &phys) && work_words == TEST_DMA_PAGES / 32 &&
          work_runs <= TEST_DMA_PAGES, "fragmented bitmap scan stays within word cap");
    CHECK(fake_us - begin <= 400, "alternating bitmap does not spend bit and fit costs under CLI");
    CHECK(work_bits == 0 && work_fits == 0, "alternating bitmap rejects short extents by word");
    dma_capacity = dma_count;
    rdcv_stats.dma_pages--;
    work_words = 0;
    CHECK(!rdcv_dma_alloc(1, &phys) && work_words == 0, "full table refuses before bitmap scan");
}

static void test_reopens(void)
{
    u32 phys, i, peak = 0;
    void *common, *slab, *bounce;
    if (!qualified_range(64)) { CHECK(0, "qualified reopen fixture arms"); return; }
    common = rdcv_dma_alloc_within(8 * PAGE, 2 * PAGE, 0, 1, &phys);
    CHECK(common && !(phys & (2 * PAGE - 1)), "aligned common block");
    for (i = 0; i < 1000; i++) {
        slab = rdcv_dma_alloc_within(16 * PAGE, PAGE, 16 * PAGE, 1, &phys);
        bounce = rdcv_dma_alloc_within(2 * PAGE, PAGE, 0, 1, &phys);
        if (!slab || !bounce) break;
        if (!i) peak = rdcv_stats.dma_peak;
        if (rdcv_stats.dma_peak != peak || !rdcv_dma_free(slab, 16 * PAGE) ||
            !rdcv_dma_free(bounce, 2 * PAGE)) break;
        {
            u32 pass;
            for (pass = 0; pass < 5 && rdcv_dma_scrub(); pass++) {}
            if (pass != 4) break;
        }
        fake_run_ms(th.period_ms);
        if (!running) break;
    }
    CHECK(i == 1000 && peak == 26, "1000 pipe reopens keep the DMA peak flat");
}

static void test_legacy_range_bypass(void)
{
    u32 i, phys, lin, pages, heap_offset = 0, dma_offset = 0, dma_phys = 0;
    void *p;
    for (i = 0; i < 2; i++) {
        split_host(16);
        if (i) th.dma_lin = th.dma_phys = th.dma_bytes = 0;
        CHECK((i ? rdcv_prepare_qualified() : rdcv_prepare()) == RDCV_OK &&
              fake_page_flags == 14, "legacy and zero triple use existing pool flags");
        rdcv_pool(&pages, &phys, &lin);
        CHECK(phys == 0x00800000 && pages == 128, "contiguous pool reading");
        p = rdcv_alloc(1);
        if (!i) heap_offset = (u32)p - lin;
        CHECK((u32)p - lin == heap_offset && heap_offset == 16, "golden heap address");
        p = rdcv_dma_alloc(1, &phys);
        if (!i) { dma_offset = (u32)p - lin; dma_phys = phys; }
        CHECK((u32)p - lin == dma_offset && phys == dma_phys &&
              dma_offset == th.heap_part && dma_phys == 0x00800000 + th.heap_part,
              "golden bump address");
    }
}

int main(void)
{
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
    test_legacy_range_bypass();
    test_prepare_range();
    test_range_fit();
    test_range_lifetime();
    test_arm_calibration();
    test_fragmented_callback();
    test_scrub();
    test_clean_scrub_release();
    test_pump_scrub();
    test_scrub_at_slice_edge();
    test_scrub_interleave(0);
    test_scrub_interleave(1);
    test_slow_scrub();
    test_scrub_unavailable();
    test_cross_word_fit();
    test_fragmented();
    test_reopens();
    printf("test_vxd_heap: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
