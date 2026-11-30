/* rdcvlib.h - the VxD helpers' interface: what a VxD host gives them, and what they
   give it (design record 0035, section 3).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuhost.h
     SHA-256 b6e5bb721ae8fad8eb92c563ca9bc2a45a250ed35d7ae3d742c0dec21a60708d
     Git blob 4b6c5d335f3ad15e0d8bf41f6f7db03ba40b2b2d
   src/vxd/rdcuos.c
     SHA-256 ccd75071ea26b1e7c923b4a063c758968403997f12b46460c74872be5bdcf198
     Git blob e25fa57b7d6a65d395af3baf7cca99dda2879276

   The types, the counters, the event and the wrappers' and thunks' declarations
   are moved from rdc-usb-windows's src/vxd/rdcuhost.h and rdcuos.c (record 0035 snapshot), every line placed in
   scripts/arrival/vxdhost-ranges.json; the host's table, the states and the
   functions written new from record 0035.

   The helpers know nothing of the core: no file of hostlib/vxd includes usbnt.h,
   usbos.h or rdcuhost.h. A host gives its work as the callbacks of RDCV_HOST and
   implements the core's services on top of the functions below, in a thin file of
   its own (section 3).

   Contexts, as each function below states its own:
     "control"   in the host's control entry, at the message the host names (ring 0,
                 interrupts on), never inside a callback of the helpers;
     "pump"      inside a pump (the global event, or a host's synchronous entry),
                 on the caller's stack or on the work stack;
     "work"      on the work stack, inside work_body or what it calls;
     "any"       any of those, and with the helpers' lock held, but not at
                 interrupt time unless it says so. */
#ifndef RDCVLIB_H
#define RDCVLIB_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;
typedef signed long s32;

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#ifndef NULL
#define NULL ((void *)0)
#endif

/* ---- constants ---- */

/* the levels given to logf: usbnt.h's LOG_ERR and LOG_INFO, held equal by a
   compile-time check in each host's seam file (section 3.5) */
#define RDCV_LOG_ERR            1
#define RDCV_LOG_INFO           2

/* the identity a kept function answers: usbos.h's OS_PCI_ID_HIDDEN (record 0014),
   held equal by a compile-time check in each host's seam file (section 3.5) */
#define RDCV_PCI_ID_HIDDEN      0x0001FFFFUL

/* results */
#define RDCV_OK                 0
#define RDCV_ERR_STATE          (-1)    /* not callable in the helpers' present state */
#define RDCV_ERR_NOPCI          (-2)    /* no PCI configuration mechanism #1 */
#define RDCV_ERR_NOPOOL         (-3)    /* every rung of the pool's ladder refused */
#define RDCV_ERR_CLOCK          (-4)    /* the Windows 3.0 clock failed its check */
#define RDCV_ERR_BUSY           (-5)    /* a pump is running, or admission is closed */
#define RDCV_ERR_ACTIVE         (-6)    /* the stop found a callback still active */

/* the host's choice of clock (section 3.3) */
#define RDCV_CLOCK_AUTO         0       /* from Get_VMM_Version, logged */
#define RDCV_CLOCK_VTD          1       /* VTD_Get_Real_Time, forced, not logged */

/* the clock chosen */
#define RDCV_CLK_VTD            0       /* VTD_Get_Real_Time, 1,193 counts a millisecond */
#define RDCV_CLK_SYSTIME        1       /* Get_System_Time, 1 count a millisecond (RDCV_WIN3) */

/* the helpers' states (section 3.10) */
#define RDCV_S_INIT             0
#define RDCV_S_PREPARED         1
#define RDCV_S_ARMED            2
#define RDCV_S_STOPPED          3
#define RDCV_S_FAILED           4

/* the worker's states (rdcv_worker_state) */
#define RDCV_W_NEW              0
#define RDCV_W_RUNNING          1
#define RDCV_W_PARKED           2
#define RDCV_W_IDLE             3
#define RDCV_W_DEAD             4

#define RDCV_LADDER_MAX         4       /* rungs of the pool's ladder */
#define RDCV_WINDOWS_MAX        16      /* register windows mapped ahead */
#define RDCV_DEFER_SLOTS        8       /* deadline slots, one per controller (section 3.9) */

/* ---- what the host gives: one table, given to rdcv_init, read-only after ----

   Each callback's rules (record 0035, section 3.8):

   work_body     called once, from the pump, on the work stack, the lock not held;
                 calls rdcv_pass_begin, its pass, rdcv_pass_end and rdcv_yield in a
                 loop and never returns (rdcv_work_end when it has nothing to run).
                 May park only at rdcv_sleep, rdcv_wait and rdcv_yield, never with
                 the lock held. May call any rdcv_ function but the pump,
                 rdcv_sync_begin, rdcv_prepare, rdcv_arm and rdcv_stop.
   deferred      called from the pump at most once a millisecond, never while the
                 worker runs and never nested in itself, on the caller's stack, once
                 the host has called rdcv_deferred_ready(1). Must not park: a wait
                 inside it is served inline and counted. May call the lock, events,
                 rdcv_wake, rdcv_kick, memory, PCI, the log, rdcv_defer_at.
   inline_poll   the deferred run inside a wait, never nested in itself or in
                 deferred; as deferred. NULL when the host has none.
   after_event   optional (NULL): called at the end of each outermost pump pass, on
                 the caller's stack; must not park or enter the pump; may call
                 rdcv_kick and the host's own services allowed at event time.
   defer_run     optional (NULL until the host takes the contract's deadline
                 service): the deferred run of one slot whose deadline has come,
                 its slot consumed before the call; as deferred.
   pci_kept      whether the host keeps a function from the core; called with
                 interrupts on or off and the lock perhaps held; calls nothing.
   logf          the formatter the helpers' messages go through (the core's UsbLog,
                 so that every line is written as the host writes it today); never
                 called from a time-out or at interrupt time; must allow a call with
                 the lock held, and must not block or schedule. */
typedef struct {
    void (*work_body)(void);
    void (*deferred)(void);
    void (*inline_poll)(void);
    void (*after_event)(void);
    void (*defer_run)(u32 slot);
    int (*pci_kept)(u32 bus, u32 dev, u32 fn);
    void (*logf)(u32 level, const char *fmt, ...);
    u32 *stack;                 /* the work stack: the host's locked data */
    u32 stack_dwords;           /* its size in dwords (4,096 for 16 KB) */
    u32 period_ms;              /* the time-out's period (10) */
    u32 pass_ms;                /* an idle worker's pass (100) */
    u32 budget_ms;              /* a pump's budget (2) */
    u32 heap_part;              /* the heap's bytes, at most a quarter of the pool (64 KB) */
    u32 ladder[RDCV_LADDER_MAX];        /* the pool's rungs in pages, largest first, 0 ends */
    u32 max_phys_page;          /* the highest physical page number (0FFFFFh: below 4 GB) */
    u32 clock;                  /* RDCV_CLOCK_AUTO or RDCV_CLOCK_VTD */
    u32 com_port;               /* COM1's base (3F8h) to copy the log there, 0 for E9h only */
    u32 map_ahead;              /* register windows mapped ahead (Windows 3.x), else on demand */
} RDCV_HOST;

/* ---- the counters the figures print ---- */
typedef struct {
    u32 heap_size, heap_used, heap_peak, allocs, frees;
    u32 dma_pages, dma_used;
    u32 parks, stalls, late_max, breaches, lock_max, changes;
    u32 devices;                /* the host's: the devices its client saw */
    u32 stall_80;               /* stalls made of port 80h reads (RDCV_WIN3, below VMM 3.0Ah) */
    u32 tsc_held;               /* waits whose clock showed their length before the counter did */
} RDCV_STATS;

extern RDCV_STATS rdcv_stats;
extern const RDCV_HOST *rdcv_host;

/* ---- an event: a flag ---- */
typedef struct {
    volatile u32 signaled;
} RDCV_EVENT;

/* ---- the lifecycle (rdcvvmm.c; section 3.10) ----
   rdcv_init      control, first: the table kept, nothing called.
   rdcv_prepare   control: the clock's choice and, where it can be made then, the
                  Windows 3.0 check; the PCI probe; the pool by its ladder; the
                  windows mapped ahead. No time-out, no event, no register of a
                  controller written, no callback called. Once only.
   rdcv_arm       control, after rdcv_prepare: the check if rdcv_prepare left it,
                  then the time-out armed and the pump admitted. Once only; refused
                  after a failed arm (no retry).
   rdcv_stop      control (System_Exit): admission closed, the time-outs and the
                  event cancelled, the active entries counted; RDCV_ERR_ACTIVE, and
                  nothing to be given back, when one is still active. The worker is
                  left where it is.
   rdcv_pool      any: the pool taken (0s before it). */
void rdcv_init(const RDCV_HOST *host);
int rdcv_prepare(void);
int rdcv_arm(void);
int rdcv_stop(void);
u32 rdcv_state(void);
void rdcv_pool(u32 *pages, u32 *phys, u32 *lin);

/* ---- the pump (rdcvexec.c; section 3.8) ----
   rdcv_sync_begin   a host's synchronous entry (a V86 callback), first: the pump's
                     guard taken, or RDCV_ERR_BUSY (a pump is running, or admission
                     is closed) with nothing changed; never from inside a pump.
   rdcv_pump_until   after rdcv_sync_begin succeeded, on the caller's stack: passes
                     of the pump until done(ctx) answers non-zero (1 returned) or ms
                     milliseconds have passed (expire(ctx) called with the guard
                     still held, 0 returned, as when admission is closed); the guard
                     given back. ms may be any of the u32 range.
   rdcv_deferred_ready  any: whether deferred may be called (the host's start done). */
int rdcv_sync_begin(void);
int rdcv_pump_until(int (*done)(void *ctx), void (*expire)(void *ctx), void *ctx, u32 ms);
void rdcv_deferred_ready(int on);

/* ---- deadlines (rdcvexec.c; section 3.9) ----
   rdcv_defer_at     any, interrupts on or off: the slot's request kept when it is
                     earlier than the one outstanding (1), ignored when later (0),
                     refused when the slot is closed (-1); its run comes through
                     defer_run, out of interrupt context and never re-entered, and
                     the time-out is armed from the pump's end (a request made
                     outside a pump schedules the event for it).
   rdcv_defer_close  any, the work stack included: the slot closed, a later request
                     refused; no VMM service called. */
int rdcv_defer_at(u32 slot, u32 ms);
void rdcv_defer_close(u32 slot);

/* ---- the clock (rdcvclk.c; section 3.3) ----
   rdcv_ms, rdcv_fine, rdcv_clock_read   any, interrupts on or off.
   rdcv_clock_sample    any but inside the timer's interrupt, interrupts on or off:
                        it calls VPICD.
   rdcv_udelay          any but inside the timer's interrupt: a stall of at least us
                        microseconds (question 1209). Where VTD is there (VMM 3.0Ah
                        on), whichever clock, it holds interrupts off in pieces of
                        at most 50 us asked (question 1259); below it, interrupts
                        left as they are, of the time-stamp counter's ticks or of
                        port 80h reads at the rate taken by the check (question
                        1302).
   rdcv_step            any: a wait's step (50 us on VTD's counts where VTD is there;
                        below VMM 3.0Ah 50 us as rdcv_udelay makes it with
                        interrupts off, else until the count changes).
   rdcv_clock_check     control (rdcv_prepare, rdcv_arm, or a host that chose
                        Get_System_Time), interrupts on (with them off it fails at
                        once): below VMM 3.0Ah it also takes the stalls' rates over
                        two windows of 100 counts (question 1302).
   rdcv_tsc_take        rdcv_prepare: the time-stamp counter's rate, where there is
                        one and VTD (question 1258); interrupts off for 10 ms;
                        quiet: no line unless the rate cannot be taken.
   rdcv_tsc_drop        any: no counter confirms the waits or makes the stalls from
                        now on, a host's own choice (a processor whose counter's
                        rate it knows to change).
   rdcv_tsc_ms          any, once the rate is taken (rdcv_tsc_per_ms not 0): the
                        counter's milliseconds since t, t moved on. */
u32 rdcv_ms(void);
u32 rdcv_clock_read(u32 *part);     /* and VTD's counts beyond it */
u32 rdcv_clock_sample(u32 *part, int *held);    /* and whether the timer's interrupt stood requested */
u32 rdcv_fine(void);
u32 rdcv_fine_per_ms(void);
void rdcv_udelay(u32 us);
void rdcv_step(void);
u32 rdcv_clock_kind(void);
void rdcv_clock_init(u32 kind);
int rdcv_clock_advances(void);
int rdcv_clock_stands(void);
int rdcv_clock_check(void);
int rdcv_clock_has_vtd(void);
void rdcv_tsc_take(int quiet);
void rdcv_tsc_drop(void);
u32 rdcv_tsc_per_ms(void);
u32 rdcv_tsc_ms(u32 *t, u32 *rem);

/* ---- the lock and events (rdcvexec.c) ----
   any; the lock turns interrupts off and keeps EFLAGS; never park with it held. */
u32 rdcv_lock(void);
void rdcv_unlock(u32 flags);
void rdcv_event_init(RDCV_EVENT *ev);
void rdcv_event_set(RDCV_EVENT *ev);
void rdcv_event_reset(RDCV_EVENT *ev);
int rdcv_signalled(void *ev);

/* ---- the waits and the worker (rdcvexec.c; section 3.4) ----
   rdcv_sleep, rdcv_wait  any but inside the timer's interrupt (their clock's reads
                          call VPICD, rdcv_clock_sample): park on the work stack
                          once the budget is spent;
                          elsewhere, or with the lock held, served inline, counted
                          and logged once. rdcv_wait answers 1 when the event was set.
                          The length may be any of the u32 range; never early.
   rdcv_wake              any: the idle worker resumed at the next pump.
   rdcv_kick              any, interrupt time included: the event scheduled now.
   rdcv_yield             work: the end of a pass; returns at a later pump.
   rdcv_pass_begin, rdcv_pass_end  work: around each pass of work_body.
   rdcv_work_end          work: nothing more to run; never returns. */
void rdcv_sleep(u32 ms);
int rdcv_wait(RDCV_EVENT *ev, u32 ms);
void rdcv_wake(void);
void rdcv_kick(void);
void rdcv_yield(void);
int rdcv_on_work_stack(void);
int rdcv_budget_spent(void);
void rdcv_park(u32 not_before, void *ev);
void rdcv_inline_poll(void);
void rdcv_pass_begin(void);
u32 rdcv_pass_end(void);
void rdcv_work_end(void);
u32 rdcv_worker_state(void);

/* ---- memory (rdcvheap.c) ----
   any; no DMA free: memory a controller may still reach is never reused. */
void rdcv_heap_init(u32 pool_lin, u32 pool_phys, u32 pool_size);
void rdcv_heap_drop(void);
void *rdcv_alloc(u32 size);
void rdcv_free(void *ptr);
void *rdcv_dma_alloc(u32 size, u32 *phys);

/* ---- PCI configuration (rdcvpci.c; section 3.5) ----
   any, interrupts on or off; mechanism #1, interrupts off across each pair. */
int rdcv_pci_probe(void);
u32 rdcv_pci_raw(u32 bus, u32 dev, u32 fn, u32 off);
u32 rdcv_pci_read(u8 bus, u8 dev, u8 fn, u32 off, int size);
void rdcv_pci_write(u8 bus, u8 dev, u8 fn, u32 off, u32 val, int size);
int rdcv_pci_bm_off(u8 bus, u8 dev, u8 fn);

/* ---- register windows (rdcvvmm.c; section 3.6) ----
   rdcv_map_ahead  control, before rdcv_prepare: a window to map ahead.
   rdcv_map        any where the host maps on demand (VMM 4.0); from the table where
                   it maps ahead. NULL, logged, when refused or not in the table. */
int rdcv_map_ahead(u32 phys, u32 len);
void *rdcv_map(u32 phys, u32 len);

/* ---- the log (rdcvlog.c, rdcvcom.c, rdcvexec.c) ----
   any, interrupts on or off: port E9h byte by byte, and COM1 when the host gives
   its base. */
void rdcv_log(const char *s);
void rdcv_com_putc(char c);
extern u16 rdcv_com_port;
void rdcv_figures(const char *when);

/* ---- inside the helpers: the executor's start and stop (rdcvexec.c) ---- */
void rdcv_exec_init(const RDCV_HOST *host);
void rdcv_exec_arm(void);
int rdcv_exec_stop(void);

/* ---- the service wrappers (rdcvsvc.asm, from WINUSB; rdcvvtd.asm): __cdecl,
   EBX, ESI, EDI and EBP kept. vmm_system_time and vmm_page_free are assembled only
   with RDCV_WIN3, so that a host that never calls them does not link them (record
   0035, section 5.4). ---- */
u32 __cdecl vmm_version(void);
u32 __cdecl vmm_page_alloc(u32 npages, u32 alignmask, u32 maxphyspg, u32 flags, u32 *phys, u32 *lin);
u32 __cdecl vmm_set_timeout(u32 ms, void *func, u32 ref);
void __cdecl vmm_cancel_timeout(u32 h);
u32 __cdecl vmm_global_event(void *func, u32 ref);
void __cdecl vmm_cancel_event(u32 h);
u32 __cdecl vtd_real_time(void);       /* VTD_Get_Real_Time, the low dword: 1,193,182 Hz */
u32 __cdecl vpicd_irq_status(u32 irq); /* VPICD_Get_IRQ_Complete_Status: the IRQ's status bits */
u32 __cdecl vmm_map_phys(u32 phys, u32 len);    /* _MapPhysToLinear: the linear address, 0FFFFFFFFh failed */
#ifdef RDCV_WIN3
u32 __cdecl vmm_system_time(void);      /* Get_System_Time: milliseconds */
void __cdecl vmm_page_free(u32 handle); /* _PageFree */
#endif

/* the time-out, event and deadline thunks (rdcvsvc.asm), and their targets */
void __cdecl thk_timer(void);
void __cdecl thk_event(void);
void __cdecl thk_defer(void);
void __cdecl vxd_timer(u32 vm, void *crs);
void __cdecl vxd_event(u32 vm, void *crs);
void __cdecl vxd_defer(u32 vm, void *crs);

/* the work stack's switch (rdcvswt.asm), and the C entry its thunk calls */
void __cdecl rdcv_switch(u32 *save, u32 sp);
void __cdecl rdcv_work_start(void);
void __cdecl rdcv_work_entry(void);

#endif
