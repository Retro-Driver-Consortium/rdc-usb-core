/*
 * dmapool.c - small block allocator for host controller data structures.
 *
 * Blocks of 32..4096 bytes are carved out of contiguous pages. Every block
 * is aligned to its size class, which satisfies all TD/QH/ED/context
 * alignment rules and guarantees that a block never crosses a page.
 */

#include "usbnt.h"

#define DMA_CLASSES     8           /* 32,64,...,4096 */
#define DMA_MAX_PAGES   512

typedef struct _DMA_FREE {
    struct _DMA_FREE *Next;
} DMA_FREE;

typedef struct _DMA_PAGE {
    UCHAR *Virt;
    ULONG  Phys;
} DMA_PAGE;

/*
 * One controller's blocks (design record 0056, section 5.1): the free ones
 * of each class, and the pages they are cut from, given back at a release
 * whose halt was proven (UsbDmaRelease, below). Pages are added in work
 * context only; the free lists are changed under the lock.
 */
typedef struct _DMA_POOL {
    struct _DMA_POOL *Next;         /* on DmaSpare */
    DMA_FREE *Free[DMA_CLASSES];
    DMA_PAGE  Pages[DMA_MAX_PAGES];
    ULONG     PageCount;
} DMA_POOL;

/* Kept from the interim seam, where they were its alone (a contract's
   pages are one host handle's), and reached by no host of the contract: the
   pools of the controllers removed, whose every block is free, taken by the
   next controllers (question 514). The seam's pool of no controller, the
   class cores', went with it (design record 0056, step 11, question 1480).
   Under the lock. */
static DMA_POOL *DmaSpare;

static int DmaClass(ULONG Size)
{
    int c = 0;
    ULONG s = 32;

    while (s < Size && c < DMA_CLASSES - 1) {
        s <<= 1;
        c++;
    }
    return (Size <= s) ? c : -1;
}

static ULONG DmaPhys(DMA_POOL *Pool, void *Ptr)
{
    ULONG i;
    UCHAR *p = (UCHAR *)Ptr;

    for (i = 0; i < Pool->PageCount; i++) {
        if (p >= Pool->Pages[i].Virt && p < Pool->Pages[i].Virt + USB_PAGE_SIZE) {
            return Pool->Pages[i].Phys + (ULONG)(p - Pool->Pages[i].Virt);
        }
    }
    return 0;
}

/* The controller's pool, made at its first block or taken from the spare
   ones; NULL when there is no memory for it. Work context, no lock held,
   serialized for one controller. */
static DMA_POOL *DmaPoolOf(USB_HC *Hc)
{
    DMA_POOL *pool = (DMA_POOL *)Hc->Pool;
    OS_IRQL irql;

    if (pool == NULL) {
        irql = HsLock(Hc);
        pool = DmaSpare;
        if (pool != NULL) {
            DmaSpare = pool->Next;
            pool->Next = NULL;
        }
        HsUnlock(Hc, irql);
        if (pool == NULL) {
            pool = (DMA_POOL *)OsAlloc(sizeof(DMA_POOL));
        }
        Hc->Pool = pool;
    }
    return pool;
}

/* A block of Pool. Hc is the controller whose pool it is. */
static void *PoolAlloc(USB_HC *Hc, DMA_POOL *Pool, ULONG Size, ULONG *Phys)
{
    int c = DmaClass(Size);
    ULONG csize;
    DMA_FREE *blk;
    OS_IRQL irql;

    /* Hc is not read while the host services are the seam's macros (record
       0056); kept for the per-controller one */
    (void)Hc;

    if (c < 0) {
        return NULL;
    }
    csize = 32UL << c;

    irql = HsLock(Hc);
    blk = Pool->Free[c];
    if (blk != NULL) {
        Pool->Free[c] = blk->Next;
    }
    HsUnlock(Hc, irql);

    if (blk == NULL) {
        ULONG pphys;
        UCHAR *page;
        ULONG off;

        if (Pool->PageCount >= DMA_MAX_PAGES) {
            return NULL;
        }
        page = (UCHAR *)HsPageAlloc(Hc, USB_PAGE_SIZE, &pphys);
        if (page == NULL) {
            return NULL;
        }
        irql = HsLock(Hc);
        Pool->Pages[Pool->PageCount].Virt = page;
        Pool->Pages[Pool->PageCount].Phys = pphys;
        Pool->PageCount++;
        for (off = csize; off < USB_PAGE_SIZE; off += csize) {
            DMA_FREE *f = (DMA_FREE *)(page + off);
            f->Next = Pool->Free[c];
            Pool->Free[c] = f;
        }
        HsUnlock(Hc, irql);
        blk = (DMA_FREE *)page;
    }

    UsbMemSet(blk, 0, csize);
    *Phys = DmaPhys(Pool, blk);
    return blk;
}

static void PoolFree(USB_HC *Hc, DMA_POOL *Pool, void *Ptr, ULONG Size)
{
    int c = DmaClass(Size);
    DMA_FREE *f = (DMA_FREE *)Ptr;
    OS_IRQL irql;

    /* Hc is not read while the host services are the seam's macros (record
       0056); kept for the per-controller one */
    (void)Hc;

    if (Ptr == NULL || c < 0) {
        return;
    }
    irql = HsLock(Hc);
    f->Next = Pool->Free[c];
    Pool->Free[c] = f;
    HsUnlock(Hc, irql);
}

void *HsDmaAlloc(USB_HC *Hc, ULONG Size, ULONG *Phys)
{
    DMA_POOL *pool = DmaPoolOf(Hc);

    return (pool != NULL) ? PoolAlloc(Hc, pool, Size, Phys) : NULL;
}

void HsDmaFree(USB_HC *Hc, void *Ptr, ULONG Size)
{
    /* with no pool there is no block of it to give back */
    if (Hc->Pool != NULL) {
        PoolFree(Hc, (DMA_POOL *)Hc->Pool, Ptr, Size);
    }
}

/* usbnt.h */
void UsbDmaRemoved(USB_HC *Hc)
{
    DMA_POOL *pool = (DMA_POOL *)Hc->Pool;
    OS_IRQL irql;

    if (pool != NULL) {
        irql = HsLock(Hc);
        Hc->Pool = NULL;
        pool->Next = DmaSpare;
        DmaSpare = pool;
        HsUnlock(Hc, irql);
    }
}

/* Since design record 0056, section 5.6, step 5b:
   the pool's tables are made at the controller's create and freed at its
   destroy, plain memory; its pages are each start's, given back at a
   release whose halt was proven. Work context, no lock held, serialized
   with the controller's other work entries. */
int UsbDmaCreate(USB_HC *Hc)
{
    DMA_POOL *pool = (DMA_POOL *)OsAlloc(sizeof(DMA_POOL));

    if (pool == NULL) {
        return USB_ERR_NOMEM;
    }
    UsbMemSet(pool, 0, sizeof(DMA_POOL));
    Hc->Pool = pool;
    return USB_OK;
}

/* Every page back to the host and every free list emptied, the tables
   kept. Only after the halt was proven: no block of the pool is then read
   by the controller. */
void UsbDmaRelease(USB_HC *Hc)
{
    DMA_POOL *pool = (DMA_POOL *)Hc->Pool;
    ULONG i;
    int c;

    if (pool == NULL) {
        return;
    }
    for (i = 0; i < pool->PageCount; i++) {
        HsPageFree(Hc, pool->Pages[i].Virt, USB_PAGE_SIZE);
        pool->Pages[i].Virt = NULL;
        pool->Pages[i].Phys = 0;
    }
    pool->PageCount = 0;
    for (c = 0; c < DMA_CLASSES; c++) {
        pool->Free[c] = NULL;
    }
}

void UsbDmaDestroy(USB_HC *Hc)
{
    if (Hc->Pool != NULL) {
        OsFree(Hc->Pool);
        Hc->Pool = NULL;
    }
}
