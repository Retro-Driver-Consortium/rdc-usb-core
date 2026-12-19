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
   src/vxd/rdcuvxd.c and rdcuos.c (record 0035 snapshot). The move is recorded
   in scripts/arrival/vxdhost-ranges.json: the ladder and the
   highest page the host's figures, the core's log its callback. The two steps,
   the choice of clock, the windows mapped ahead and the pool given back on a failed
   arm are written new from record 0035 (question 79, decided: (a)). The
   qualified lifecycle changes under record 0115 were written here later.

   Every function here is called in the host's control entry (record 0035, section
   3.7), rdcv_map also wherever the host maps on demand. */
#include "rdcvtime.h"
#include "rdcvheap.h"
#include "rdcvcpu.h"

/* Qualified startup, IF enabled or under setup exclusion, no lock or IRQ depth. */
int rdcv_startup_window(u32 mappings, int register_timer);
/* Qualified startup only, IF enabled or excluded, no lock or IRQ depth. */
void rdcv_startup_log(const char *message);

static u32 state;               /* RDCV_S_* */
static u32 pool_phys, pool_lin, pool_pages, pool_handle;
static u32 check_left;          /* the Windows 3.0 check left to rdcv_arm */
static struct {
    u32 phys, len, lin;         /* lin 0: not mapped, or refused */
    int requested;
} win[RDCV_WINDOWS_MAX];
static u32 nwin;
static int qualification_required, stop_pending, split_pool;

/* Serialized host control, no interrupt or contract lock depth. */
void rdcv_init(const RDCV_HOST *host)
{
    u32 i, kept = 0;
    for (i = 0; i < nwin; i++) {
        if (!win[i].lin) continue;
        win[kept] = win[i];
        win[kept++].requested = 0;
    }
    nwin = kept;
    stop_pending = qualification_required = split_pool = 0;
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

/* Serialized legacy control, no lock or interrupt depth. Windows 3.x may
   limit _MapPhysToLinear to initialization (rdc-usb-dos record 0010, 6.4). */
static void map_windows(void)
{
    u32 i, lin;
    for (i = 0; i < nwin; i++) {
        if (!win[i].requested || win[i].lin) continue;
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

/* Host control before prepare. No contract lock or interrupt depth. */
int rdcv_map_ahead(u32 phys, u32 len)
{
    u32 i;
    if (state == RDCV_S_INIT) {
        for (i = 0; i < nwin; i++)
            if (win[i].phys == phys && win[i].len == len) {
                win[i].requested = 1;
                return 1;
            }
        if (nwin < RDCV_WINDOWS_MAX) {
            win[nwin].phys = phys;
            win[nwin].len = len;
            win[nwin].lin = 0;
            win[nwin++].requested = 1;
            return 1;
        }
    }
    rdcv_host->logf(RDCV_LOG_ERR, "vxd: registers at physical %08x (%u bytes): %s\n", phys, len,
                    state != RDCV_S_INIT ? "too late to map ahead" : "the table of windows is full");
    return 0;
}

/* IF-enabled qualified control, no lock or IRQ depth. Keep any successful
   irreversible mapping as residue if a later step fails. */
static int map_qualified_windows(void)
{
    u32 i, remaining = 0, lin;
    for (i = 0; i < nwin; i++)
        if (win[i].requested && !win[i].lin) remaining++;
    for (i = 0; i < nwin; i++) {
        if (!win[i].requested || win[i].lin) continue;
        if (rdcv_startup_window(remaining, 1) != RDCV_OK) return RDCV_ERR_CLOCK;
        lin = vmm_map_phys(win[i].phys, win[i].len);
        if (!lin || lin == 0xFFFFFFFFUL) return RDCV_ERR_CLOCK;
        win[i].lin = lin;
        remaining--;
        rdcv_startup_log("vxd: register window mapped\n");
    }
    return RDCV_OK;
}

/* Serialized prepare control, after taking the pool on the split path. */
static int prepare_clock(void)
{
    u32 ver, k = RDCV_CLK_VTD;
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
    if (!qualification_required) rdcv_tsc_take(rdcv_host->clock != RDCV_CLOCK_AUTO);
    if (!rdcv_pci_probe()) return RDCV_ERR_NOPCI;
    check_left = 0;
    if (!qualification_required && k == RDCV_CLK_SYSTIME) {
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
    return RDCV_OK;
}

/* Control. Leave irreversible mappings until arm for a qualified startup. */
static int prepare_host(int require_qualification)
{
    u32 i, pages = 0, h = 0, phys = 0, lin = 0;
    int result;
    if (state != RDCV_S_INIT) return RDCV_ERR_STATE;
    state = RDCV_S_FAILED;
    qualification_required = require_qualification;
    result = prepare_clock();
    if (result != RDCV_OK) return result;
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
    if (rdcv_host->map_ahead && !check_left && !qualification_required) map_windows();
    state = RDCV_S_PREPARED;
    return RDCV_OK;
}

/* Control. Legacy startup keeps its initialization-time mappings. */
int rdcv_prepare(void)
{
    return prepare_host(0);
}

/* Serialized qualified control. Retain no allocation on a failed prepare. */
static int prepare_split(void)
{
    u32 i, pages = 0, h = 0, phys = 0, lin = 0;
    int result;
    for (i = 0; i < RDCV_LADDER_MAX && rdcv_host->ladder[i]; i++) {
        pages = rdcv_host->ladder[i];
        if (pages > 0xFFFFFUL || pages * 4096 < rdcv_dma_metadata()) continue;
        h = vmm_page_alloc(pages, 0, 0, 0x08, &phys, &lin);
        if (h && lin) break;
        if (h) vmm_page_free(h);
    }
    if (!h || !lin) return RDCV_ERR_NOPOOL;
    result = RDCV_ERR_DMA;
    if (rdcv_dma_overlaps(lin, pages * 4096)) goto drop;
    result = RDCV_ERR_NOPOOL;
    if (!rdcv_dma_init(lin, pages * 4096)) goto drop;
    result = prepare_clock();
    if (result != RDCV_OK) goto drop;
    rdcv_dma_publish();
    split_pool = 1;
    pool_handle = h;
    pool_phys = 0;
    pool_lin = lin;
    pool_pages = pages;
    state = RDCV_S_PREPARED;
    return RDCV_OK;

drop:
    rdcv_heap_drop();
    vmm_page_free(h);
    return result;
}

/* Serialized host control with no contract lock or interrupt depth.
   Controller access and irreversible mappings are reserved for arm. */
int rdcv_prepare_qualified(void)
{
    int shape;
    if (state != RDCV_S_INIT || rdcv_host->host_size != sizeof(RDCV_HOST))
        return RDCV_ERR_STATE;
    shape = rdcv_dma_shape();
    if (!shape) return prepare_host(1);
    state = RDCV_S_FAILED;
    qualification_required = 1;
    if (shape < 0) return shape;
    return prepare_split();
}

/* Host control with the caller's IF state and no lock or interrupt depth. */
static int refuse_arm(int qualified)
{
    if (split_pool) {
        rdcv_heap_drop();
        vmm_page_free(pool_handle);
        split_pool = 0;
    } else {
#ifdef RDCV_WIN3
        vmm_page_free(pool_handle);
#endif
        rdcv_heap_drop();
    }
    if (qualified) rdcv_startup_log("vxd: qualified startup refused\n");
    else rdcv_host->logf(RDCV_LOG_ERR, "vxd: clock: the check failed at the arm: the pool of %u pages given "
                    "back, nothing armed\n", pool_pages);
    pool_handle = pool_phys = pool_lin = pool_pages = 0;
    state = RDCV_S_FAILED;
    return RDCV_ERR_CLOCK;
}

/* Serialized IF-enabled control, no lock or interrupt depth, after prepare. */
int rdcv_arm(void)
{
    u32 f;
    int qualified, result;
    if (state != RDCV_S_PREPARED) return RDCV_ERR_STATE;
    qualified = qualification_required || rdcv_clock_opted_in();
    if (qualified) {
        if (!(cpu_flags() & 0x200) || !rdcv_clock_opted_in() ||
            rdcv_host->host_size != sizeof(RDCV_HOST) || !rdcv_host->stop_request ||
            rdcv_clock_check_live() != RDCV_OK ||
            map_qualified_windows() != RDCV_OK) return refuse_arm(1);
    } else if (check_left) {
        if (!rdcv_clock_check()) return refuse_arm(0);
        if (rdcv_host->map_ahead) map_windows();
    }
    check_left = 0;
    if (qualified) rdcv_dma_scrub_arm();
    f = cpu_save_cli();
    result = rdcv_exec_arm();
    if (result == RDCV_OK) {
        rdcv_contain_new_generation();
        state = RDCV_S_ARMED;
    }
    cpu_restore(f);
    if (result != RDCV_OK) return refuse_arm(qualified);
    if (qualified) rdcv_dma_scrub_arm_log();
    return RDCV_OK;
}

/* IF-enabled control, with no interrupt or contract lock depth. */
int rdcv_close_admission(u32 reason)
{
    if (state != RDCV_S_ARMED) return RDCV_ERR_STATE;
    return rdcv_clock_normal_close(reason);
}

/* IF-enabled host control, with no lock or interrupt depth. */
int rdcv_stop(void)
{
    int result;
    u32 f = cpu_save_cli();
    if (state != RDCV_S_ARMED && !stop_pending) {
        cpu_restore(f);
        return RDCV_ERR_STATE;
    }
    state = RDCV_S_STOPPED;
    result = rdcv_exec_stop();
    stop_pending = result != RDCV_OK;
    cpu_restore(f);
    return result;
}

/* ---- registers: the OHCI's, EHCI's and xHCI's memory-mapped registers (an xHCI's
   a 64 KB window, rdc-usb-windows's record 0003, section 15.3) through VMM's
   _MapPhysToLinear (section 14.3), which VMM 4.0 does not limit to initialization;
   on Windows 3.x from the table mapped ahead. No VMM has a service that gives such
   a mapping back. ---- */
/* Any IF state, under a lock or in interrupt context. Table entries are
   immutable while armed. Bounds are relative to the requested range. */
static void *mapped_window(u32 phys, u32 len)
{
    u32 i, offset;
    for (i = 0; i < nwin; i++) {
        if (!win[i].requested || !win[i].lin || phys < win[i].phys) continue;
        offset = phys - win[i].phys;
        if (offset <= win[i].len && len <= win[i].len - offset &&
            offset <= 0xFFFFFFFFUL - win[i].lin)
            return (void *)(win[i].lin + offset);
    }
    return NULL;
}

/* Host control or deferred/work context with no lock or interrupt depth.
   Qualified lookups require an armed lifetime and live proof. */
void *rdcv_map(u32 Phys, u32 Len)
{
    u32 lin;
    void *window;
    if (qualification_required || rdcv_clock_opted_in()) {
        if (state != RDCV_S_ARMED || rdcv_clock_window(0) != RDCV_OK) return NULL;
        return mapped_window(Phys, Len);
    }
    if (rdcv_host->map_ahead) {
        window = mapped_window(Phys, Len);
        if (!window)
            rdcv_host->logf(RDCV_LOG_ERR, "vxd: registers at physical %08x (%u bytes): not a window mapped ahead\n",
                            Phys, Len);
        return window;
    }
    lin = vmm_map_phys(Phys, Len);
    if (lin == 0xFFFFFFFFUL || lin == 0) {
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: OsMapMmio %08x (%u bytes): _MapPhysToLinear refused (%08x)\n", Phys, Len, lin);
        return NULL;
    }
    rdcv_host->logf(RDCV_LOG_INFO, "vxd: registers at physical %08x (%u bytes) mapped at linear %08x\n", Phys, Len, lin);
    return (void *)lin;
}

/* Any IF, lock or interrupt state with a STOP reservation while closing.
   This lookup has no VMM or log side effects. */
void *rdcv_map_stop(u32 phys, u32 len)
{
    if (state != RDCV_S_ARMED || !rdcv_clock_closing() || !rdcv_stop_reserved()) return NULL;
    return mapped_window(phys, len);
}
