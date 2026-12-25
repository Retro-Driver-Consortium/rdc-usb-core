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
    DMA_FREE *Free[DMA_CLASSES];
    DMA_PAGE  Pages[DMA_MAX_PAGES];
    ULONG     PageCount;
} DMA_POOL;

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

/* The controller's pool, the create's (UsbDmaCreate, below), or made at
   its first block for a controller that has none; NULL when there is no
   memory for it. The interim seam's spare pools, those of the controllers
   removed, went with their one user, UsbDmaRemoved (design record 0056,
   task 2.3-2). Work context, no lock held, serialized for one controller. */
static DMA_POOL *DmaPoolOf(USB_HC *Hc)
{
    DMA_POOL *pool = (DMA_POOL *)Hc->Pool;

    if (pool == NULL) {
        pool = (DMA_POOL *)OsAlloc(sizeof(DMA_POOL));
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

        for (off = 0; off < Pool->PageCount && Pool->Pages[off].Virt != NULL; off++) {
        }
        if (off >= DMA_MAX_PAGES) {
            return NULL;
        }
        page = (UCHAR *)HsPageAlloc(Hc, USB_PAGE_SIZE, &pphys);
        if (page == NULL) {
            return NULL;
        }
        irql = HsLock(Hc);
        /* a place a trim left empty first (UsbDmaTrim); the address before
           the pointer, which DmaPhys tests without the lock */
        for (off = 0; off < Pool->PageCount && Pool->Pages[off].Virt != NULL; off++) {
        }
        Pool->Pages[off].Phys = pphys;
        Pool->Pages[off].Virt = page;
        if (off == Pool->PageCount) {
            Pool->PageCount++;
        }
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

/* The pages the pool holds now, as a count UsbDmaTrim takes. Work context. */
ULONG UsbDmaMark(USB_HC *Hc)
{
    DMA_POOL *pool = (DMA_POOL *)Hc->Pool;

    return (pool != NULL) ? pool->PageCount : 0;
}

/* The pages added past Mark that hold no block in use, given back to the
   host: after a pipe's open that failed, whose blocks the controller was
   never told of, and which would else stay with this controller until its
   release (design record 0122). Nothing is given back where the controller's
   memory is kept. Work context, no lock held, serialized with the
   controller's other work entries. */
void UsbDmaTrim(USB_HC *Hc, ULONG Mark)
{
    DMA_POOL *pool = (DMA_POOL *)Hc->Pool;
    ULONG i;

    if (pool == NULL || Hc->DmaKept) {
        return;
    }
    for (i = pool->PageCount; i > Mark; i--) {
        UCHAR *page = pool->Pages[i - 1].Virt;
        DMA_FREE **link;
        OS_IRQL irql;
        ULONG n;
        int c;

        if (page == NULL) {
            continue;
        }
        irql = HsLock(Hc);
        /* a page is cut into one class, so it is wholly free where that
           class's list holds every block of it */
        for (c = 0; c < DMA_CLASSES; c++) {
            n = 0;
            for (link = &pool->Free[c]; *link != NULL; link = &(*link)->Next) {
                if ((UCHAR *)*link >= page && (UCHAR *)*link < page + USB_PAGE_SIZE) {
                    n++;
                }
            }
            if (n == (ULONG)(USB_PAGE_SIZE >> (5 + c))) {
                break;
            }
        }
        if (c < DMA_CLASSES) {
            for (link = &pool->Free[c]; *link != NULL;) {
                if ((UCHAR *)*link >= page && (UCHAR *)*link < page + USB_PAGE_SIZE) {
                    *link = (*link)->Next;
                } else {
                    link = &(*link)->Next;
                }
            }
            pool->Pages[i - 1].Virt = NULL;
            pool->Pages[i - 1].Phys = 0;
            while (pool->PageCount != 0 && pool->Pages[pool->PageCount - 1].Virt == NULL) {
                pool->PageCount--;
            }
        } else {
            page = NULL;
        }
        HsUnlock(Hc, irql);
        if (page != NULL) {
            HsPageFree(Hc, page, USB_PAGE_SIZE);
        }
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
        if (pool->Pages[i].Virt == NULL) {
            continue;
        }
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
