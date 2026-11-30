/* rdcvvmm.c - the VxD helpers' part that calls VMM and is not a wrapper: the
   prepare and the arm (the clock's choice by VMM version, the pool's ladder, the
   register windows) and the stop (design record 0035, sections 3.3, 3.6 and 3.10).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuvxd.c
     SHA-256 f63722bc3bb9c5141e5c2597c2599f768ecc04de90d925192f09ee0ef5f8a68e
     Git blob e89bcebeda54e8ac65a7e17f3febf9c128558984
   src/vxd/rdcuos.c
     SHA-256 ccd75071ea26b1e7c923b4a063c758968403997f12b46460c74872be5bdcf198
     Git blob e25fa57b7d6a65d395af3baf7cca99dda2879276

   The pool's ladder and the on-demand window are moved from rdc-usb-windows's
   src/vxd/rdcuvxd.c and rdcuos.c (record 0035 snapshot),
   every line placed in scripts/arrival/vxdhost-ranges.json: the ladder and the
   highest page the host's figures, the core's log its callback. The two steps,
   the choice of clock, the windows mapped ahead and the pool given back on a failed
   arm are written new from record 0035 (question 79, decided: (a)).

   Every function here is called in the host's control entry (record 0035, section
   3.7), rdcv_map also wherever the host maps on demand. */
#include "rdcvlib.h"
#include "rdcvcpu.h"

static u32 state;               /* RDCV_S_* */
static u32 pool_phys, pool_lin, pool_pages, pool_handle;
static u32 check_left;          /* the Windows 3.0 check left to rdcv_arm */
static struct {
    u32 phys, len, lin;         /* lin 0: not mapped, or refused */
} win[RDCV_WINDOWS_MAX];
static u32 nwin;

void rdcv_init(const RDCV_HOST *host)
{
    rdcv_exec_init(host);
    rdcv_com_port = (u16)host->com_port;
    state = RDCV_S_INIT;
}

u32 rdcv_state(void)
{
    return state;
}

void rdcv_pool(u32 *pages, u32 *phys, u32 *lin)
{
    *pages = pool_pages;
    *phys = pool_phys;
    *lin = pool_lin;
}

/* each window asked for ahead, mapped now: Windows 3.x may limit _MapPhysToLinear
   to initialization (rdc-usb-dos's record 0010, section 6.4) */
static void map_windows(void)
{
    u32 i, lin;
    for (i = 0; i < nwin; i++) {
        lin = vmm_map_phys(win[i].phys, win[i].len);
        if (lin == 0xFFFFFFFFUL || lin == 0) {
            rdcv_host->logf(RDCV_LOG_ERR, "vxd: registers at physical %08x (%u bytes): _MapPhysToLinear refused "
                            "(%08x)\n", win[i].phys, win[i].len, lin);
            lin = 0;
        } else {
            rdcv_host->logf(RDCV_LOG_INFO, "vxd: registers at physical %08x (%u bytes) mapped ahead at linear "
                            "%08x\n", win[i].phys, win[i].len, lin);
        }
        win[i].lin = lin;
    }
}

int rdcv_map_ahead(u32 phys, u32 len)
{
    if (state != RDCV_S_INIT || nwin >= RDCV_WINDOWS_MAX) {
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: registers at physical %08x (%u bytes): %s\n", phys, len,
                        state != RDCV_S_INIT ? "too late to map ahead" : "the table of windows is full");
        return 0;
    }
    win[nwin].phys = phys;
    win[nwin].len = len;
    win[nwin].lin = 0;
    nwin++;
    return 1;
}

int rdcv_prepare(void)
{
    u32 i, pages = 0, h = 0, phys = 0, lin = 0, ver, k = RDCV_CLK_VTD;
    if (state != RDCV_S_INIT) return RDCV_ERR_STATE;
    state = RDCV_S_FAILED;
    /* the clock: VTD_Get_Real_Time from VMM 3.10 on; below it Get_System_Time
       (section 3.3). A host that forces VTD is not asked and nothing is logged. */
    if (rdcv_host->clock == RDCV_CLOCK_AUTO) {
        ver = vmm_version();
        if (ver < 0x030A) {
#ifdef RDCV_WIN3
            k = RDCV_CLK_SYSTIME;
#else
            rdcv_host->logf(RDCV_LOG_ERR, "vxd: clock: VMM %x.%02x has no VTD_Get_Real_Time, and this build has "
                            "no other clock\n", (ver >> 8) & 0xFF, ver & 0xFF);
            return RDCV_ERR_CLOCK;
#endif
        }
        rdcv_host->logf(RDCV_LOG_INFO, "vxd: clock: VMM %x.%02x: %s\n", (ver >> 8) & 0xFF, ver & 0xFF,
                        k == RDCV_CLK_SYSTIME ? "Get_System_Time, 1 count a millisecond"
                                              : "VTD_Get_Real_Time, 1,193 counts a millisecond");
    }
    rdcv_clock_init(k);
    /* the time-stamp counter's rate, where there is one and VTD (question 1258) */
    rdcv_tsc_take(rdcv_host->clock != RDCV_CLOCK_AUTO);
    if (!rdcv_pci_probe()) return RDCV_ERR_NOPCI;
    check_left = 0;
    if (k == RDCV_CLK_SYSTIME) {
        /* the check before the pool where the count advances now and interrupts
           are on (question 1302); otherwise left to rdcv_arm, the pool still taken
           here, where its flags are allowed */
        if (rdcv_clock_advances() && (cpu_flags() & 0x200)) {
            if (!rdcv_clock_check()) return RDCV_ERR_CLOCK;
        } else {
            check_left = 1;
            rdcv_log((cpu_flags() & 0x200) ? "vxd: clock: Get_System_Time stands still here: its check left to the arm\n"
                                           : "vxd: clock: interrupts off here: Get_System_Time's check left to the arm\n");
        }
    }
    /* one pool: fixed, physically contiguous, below the host's highest page
       (PageUseAlign, PageContig, PageFixed), by its ladder */
    for (i = 0; i < RDCV_LADDER_MAX && rdcv_host->ladder[i] != 0; i++) {
        pages = rdcv_host->ladder[i];
        h = vmm_page_alloc(pages, 0, rdcv_host->max_phys_page, 0x02 | 0x04 | 0x08, &phys, &lin);
        if (h && lin) break;
    }
    if (!h || !lin) return RDCV_ERR_NOPOOL;
    pool_handle = h;
    pool_phys = phys;
    pool_lin = lin;
    pool_pages = pages;
    rdcv_heap_init(lin, phys, pages * 4096UL);
    /* a window cannot be given back (neither kit has a service for it), so with
       the check left none is made before it passes (question 79 (a)) */
    if (rdcv_host->map_ahead && !check_left) map_windows();
    state = RDCV_S_PREPARED;
    return RDCV_OK;
}

int rdcv_arm(void)
{
    if (state != RDCV_S_PREPARED) return RDCV_ERR_STATE;
    if (check_left) {
        check_left = 0;
        if (!rdcv_clock_check()) {
#ifdef RDCV_WIN3
            vmm_page_free(pool_handle);
#endif
            rdcv_heap_drop();
            rdcv_host->logf(RDCV_LOG_ERR, "vxd: clock: the check failed at the arm: the pool of %u pages given "
                            "back, nothing armed\n", pool_pages);
            pool_handle = pool_phys = pool_lin = pool_pages = 0;
            state = RDCV_S_FAILED;
            return RDCV_ERR_CLOCK;
        }
        if (rdcv_host->map_ahead) map_windows();
    }
    rdcv_exec_arm();
    state = RDCV_S_ARMED;
    return RDCV_OK;
}

int rdcv_stop(void)
{
    int r;
    if (state != RDCV_S_ARMED) return RDCV_ERR_STATE;
    state = RDCV_S_STOPPED;
    r = rdcv_exec_stop();
    if (r != RDCV_OK)
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: stop: a callback of the helpers is still active: nothing may be "
                        "given back\n");
    return r;
}

/* ---- registers: the OHCI's, EHCI's and xHCI's memory-mapped registers (an xHCI's
   a 64 KB window, rdc-usb-windows's record 0003, section 15.3) through VMM's
   _MapPhysToLinear (section 14.3), which VMM 4.0 does not limit to initialization;
   on Windows 3.x from the table mapped ahead. No VMM has a service that gives such
   a mapping back. ---- */
void *rdcv_map(u32 Phys, u32 Len)
{
    u32 lin, i;
    if (rdcv_host->map_ahead) {
        for (i = 0; i < nwin; i++)
            if (win[i].lin != 0 && Phys >= win[i].phys && Phys - win[i].phys <= win[i].len &&
                Len <= win[i].len - (Phys - win[i].phys))
                return (void *)(win[i].lin + (Phys - win[i].phys));
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: registers at physical %08x (%u bytes): not a window mapped ahead\n",
                        Phys, Len);
        return NULL;
    }
    lin = vmm_map_phys(Phys, Len);
    if (lin == 0xFFFFFFFFUL || lin == 0) {
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: OsMapMmio %08x (%u bytes): _MapPhysToLinear refused (%08x)\n", Phys, Len, lin);
        return NULL;
    }
    rdcv_host->logf(RDCV_LOG_INFO, "vxd: registers at physical %08x (%u bytes) mapped at linear %08x\n", Phys, Len, lin);
    return (void *)lin;
}
