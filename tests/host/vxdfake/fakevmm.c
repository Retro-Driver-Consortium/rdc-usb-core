/* vxdfake/fakevmm.c - the host tests' Virtual Machine Manager for the VxD helpers
   (design record 0035, section 9).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. Included by a test after rdcvlib.h and vxdfake/rdcvcpu.h, before
   the helpers' sources: the service wrappers the helpers call (rdcvsvc.asm and
   rdcvvtd.asm on a VxD) answered from a model, in virtual time:

   - VTD_Get_Real_Time 1,193 counts a millisecond of virtual time, and
     Get_System_Time its milliseconds (frozen, or in coarse steps, when the test
     asks), standing still while IF is clear as VMM's does, the timer's interrupt
     being held; each read lets fake_read_us pass; fake_sys_add milliseconds
     added to Get_System_Time's count, a test's jump of the clock over a long
     wait (it too stands still while IF is clear); or, when the test asks,
     VTD_Get_Real_Time answering a count the test sets, a step added at each
     read (fake_rt_manual), with a watchdog on its reads (fake_rt_limit), and Get_System_Time answering through a function
     of the test's (fake_sys_fn);
   - a count held back: from when the test sets fake_held_us, both clocks answer
     that many microseconds behind the time, and VPICD_Get_IRQ_Complete_Status
     answers IRQ 0's request standing (VPICD_Stat_Phys_Req, 40h), until the time
     reaches fake_serve_at and interrupts are on (a clock read with IF set, or IF
   put back on), when the request is served and the clocks catch up, as
     a timer's interrupt held off and then served would leave them (question 940);
     fake_irq0_req answers the request standing with no count held back;
   - Get_VMM_Version the test's answer; _PageAllocate a rung refused when the test
     says, else memory of the test's own, page-aligned; _PageFree counted;
     _MapPhysToLinear the test's answer or an address of its own;
   - Set_Global_Time_Out, Cancel_Time_Out, Schedule_Global_Event and
     Cancel_Global_Event a list of time-outs and a queue of events, run by
     fake_run_ms: time passes a millisecond at a time, each time-out due is called
     as from the timer's interrupt, then each event scheduled is called, as VMM
     calls them, one at a time.

   The thunks (thk_timer, thk_event, thk_defer) are functions here whose address
   names the target, as the real thunks are only their targets' entries. A test's
   host table, its log and its work stack are here too. */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>

static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { printf("FAIL %s line %d: %s\n", __FILE__, __LINE__, what); fails++; } } while (0)

/* ---- the clock's sources ---- */
static u32 fake_sys_gran = 1;           /* Get_System_Time's step, in milliseconds */
static u32 fake_sys_hold;               /* its value while frozen */
static u32 fake_rt_reads, fake_sys_reads;
static u32 fake_sys_last;               /* its last value, which it keeps while IF is clear */
static u32 fake_sys_ons;                /* fake_if_ons when it was last brought up */
static u32 fake_sys_add;                /* milliseconds added to its count: a jump of the clock */
static int fake_rt_manual;              /* VTD_Get_Real_Time answers fake_rt_val ... */
static u32 fake_rt_val, fake_rt_step;   /* ... then adds fake_rt_step to it */
static u32 fake_rt_limit;               /* a watchdog: more reads of it than this fail the test (0: none) */
static u32 (*fake_sys_fn)(void);        /* Get_System_Time answered by the test's function */
static u32 fake_held_us;                /* the clocks this far behind the time ... */
static u32 fake_serve_at;               /* ... until the time reaches this */
static int fake_irq0_req;               /* IRQ 0's request standing, no count held back */
static double fake_rt_scale = 1.0;      /* VTD's count this much fast against the time */
static int fake_sys_moves;              /* Get_System_Time brought up at every read, IF off too (VMM 3.0Ah on) */
static int fake_held_quiet;             /* the clocks held back with no request standing: a count
                                           caught up at a later interrupt, as VTD's was read doing
                                           on Windows 3.1 (record 0035, section 13, question 1258) */
static u32 fake_wrap_us, fake_wrap_t0;  /* while held back, VTD's count going back each
                                           fake_wrap_us from fake_wrap_t0, the timer
                                           wrapping with its interrupt held */
static u32 fake_vpicd_calls;

/* Record 0115 model, enabled only by the service-clock fixtures. */
static u32 fake_service_reload, fake_service_missed, fake_service_generation;
static u32 fake_service_flags, fake_service_skew;
static u32 fake_service_sys_offset, fake_service_rt_offset;
static u32 fake_service_carry_num, fake_service_carry_den;
static int fake_service_proof, fake_service_continuity;
static void (*fake_irq0_service)(void);
static double fake_timer_service;       /* IRQ0 pass that last dispatched time-outs */

#define fake_rate_step(rate) do {                                         \
    double new_rate = (rate);                                             \
    fake_tsc_base += fake_reference_us() * (fake_tsc_per_us - new_rate);    \
    fake_tsc_per_us = new_rate;                                            \
} while (0)

#define fake_period_us() ((double)fake_service_reload * 1000000.0 / 1193182.0)
#define fake_mod32(n) ((u32)((n) - (double)(u32)((n) / 4294967296.0) * 4294967296.0))


/* the time the clocks answer: behind by fake_held_us until the request is served,
   which needs interrupts on: once fake_serve_at has passed, at the first read made
   with IF set */
static u32 fake_clock_us(void)
{
    if (fake_held_us != 0 && (fake_eflags & 0x200) && (s32)(fake_us - fake_serve_at) >= 0) fake_held_us = 0;
    return fake_us - fake_held_us;
}

/* Fake only, any context. Use both words of the same serviced counter that
   the evidence callback reports. The doubles hold whole ticks exactly over
   the range covered by the fixtures. */
static double fake_serviced_ticks(void)
{
    double ticks = fake_reference_us() / fake_period_us();
    u32 high = (u32)(ticks / 4294967296.0);
    return high * 4294967296.0 + fake_mod32(ticks) - fake_service_missed;
}

/* Fake only, any context. Update through the last eligible service. */
static void fake_service_system_time(void)
{
    double ticks = fake_serviced_ticks();
    u32 carry = fake_mod32(ticks * fake_service_carry_num / fake_service_carry_den);
    fake_sys_last = fake_service_sys_offset + fake_mod32(ticks) + carry;
}

/* Fake with IF enabled. Deliver pending IRQ0 before the next dispatch. */
static void fake_serve_now(void)
{
    if (!(fake_eflags & 0x200)) return;
    (void)fake_clock_us();
    if (fake_service_reload) fake_service_system_time();
    if (fake_irq0_service != NULL && !fake_irq0_req && !(fake_pic_mask & 1))
        fake_irq0_service();
}

u32 __cdecl vpicd_irq_status(u32 irq)
{
    fake_vpicd_calls++;
    if (irq != 0) return 0;
    return (fake_clock_us() != fake_us && !fake_held_quiet) || fake_irq0_req ? 0x40UL : 0;
}

u32 __cdecl vtd_real_time(void)
{
    fake_rt_reads++;
    if (fake_rt_limit != 0 && fake_rt_reads > fake_rt_limit) {
        /* a wait that never ends on the clock it reads: fail, not hang */
        printf("FAIL fakevmm: %lu reads of VTD_Get_Real_Time: a wait that does not end\n", (unsigned long)fake_rt_reads);
        exit(1);
    }
    if (fake_rt_manual) {
        u32 v = fake_rt_val;
        fake_rt_val += fake_rt_step;
        return v;
    }
    fake_advance(fake_read_us);
    if (fake_service_reload) {
        double now;
        (void)fake_clock_us();
        now = fake_reference_us() - fake_held_us;
        return fake_service_rt_offset + fake_mod32(now * 1.193182);
    }
    {
        u32 c = fake_clock_us();
        if (fake_held_us != 0 && fake_wrap_us != 0) c = fake_wrap_t0 + (c - fake_wrap_t0) % fake_wrap_us;
        return (u32)((double)c * 1.193182 * fake_rt_scale);
    }
}

u32 __cdecl vmm_system_time(void)
{
    fake_sys_reads++;
    if (fake_sys_fn != NULL) return fake_sys_fn();
    if (fake_sys_frozen) return fake_sys_hold;
    fake_advance(fake_read_us);
    if (fake_service_reload) {
        if (fake_eflags & 0x200) fake_service_system_time();
        return fake_sys_last;
    }
    /* interrupts off: the count stands still, at what the last interrupt taken
       before they went off left it (brought up once if IF was on since the last
       read) */
    if (!(fake_eflags & 0x200) && fake_sys_ons == fake_if_ons && !fake_sys_moves) return fake_sys_last;
    fake_sys_ons = fake_if_ons;
    fake_sys_last = fake_clock_us() / 1000 / fake_sys_gran * fake_sys_gran + fake_sys_add;
    return fake_sys_last;
}

/* ---- the version, the pool, the windows ---- */
static u32 fake_ver = 0x0400;
static u32 fake_version_calls;
static u32 fake_refuse_rungs;           /* bit i: the i-th call of _PageAllocate refused */
static u32 fake_page_allocs, fake_page_frees, fake_freed;
static u32 fake_pool_handle = 0x5000;
static unsigned char *fake_pool;
static int fake_map_fixed;              /* answer fake_map_answer, else an address of its own */
static u32 fake_map_answer, fake_map_cost;
static u32 fake_maps;
static u32 fake_page_flags, fake_page_maxphys;

u32 __cdecl vmm_version(void)
{
    fake_version_calls++;
    return fake_ver;
}

u32 __cdecl vmm_page_alloc(u32 npages, u32 alignmask, u32 maxphyspg, u32 flags, u32 *phys, u32 *lin)
{
    u32 n = fake_page_allocs++;
    (void)alignmask;
    fake_page_flags = flags;
    fake_page_maxphys = maxphyspg;
    if (n < 32 && (fake_refuse_rungs & (1UL << n))) return 0;
    if (fake_pool == NULL) fake_pool = (unsigned char *)malloc(256 * 4096 + 4096);
    *lin = ((u32)fake_pool + 4095) & ~4095UL;
    *phys = 0x00800000UL;
    (void)npages;
    return fake_pool_handle;
}

void __cdecl vmm_page_free(u32 handle)
{
    fake_page_frees++;
    fake_freed = handle;
}

/* Fake host control, with the caller's IF state and no lock or interrupt depth. */
u32 __cdecl vmm_map_phys(u32 phys, u32 len)
{
    fake_maps++;
    fake_advance(fake_map_cost);
    (void)len;
    if (fake_map_fixed) return fake_map_answer;
    return 0xC0000000UL + (phys & 0x0FFFFFFFUL);
}

/* ---- time-outs and events ---- */
void __cdecl thk_timer(void) { }
void __cdecl thk_event(void) { }
void __cdecl thk_defer(void) { }

#define FAKE_TIMERS     8
#define FAKE_EVENTS     8
static struct {
    u32 handle;
    void *func;
    double due;                 /* extended virtual microseconds */
} fake_tmr[FAKE_TIMERS];
static u32 fake_ev[FAKE_EVENTS];        /* handles, in order */
static u32 fake_nev;
static u32 fake_next = 0x100;
static u32 fake_sets, fake_set_defer, fake_set_defer_ms, fake_cancel_t, fake_schedules, fake_cancel_e;
static u32 fake_timeout_cost, fake_timeout_refusals, fake_event_refusals;
#ifdef VXD_FAKE_EXCLUSION_END
static u32 fake_callout_prefix_us;
static void (*fake_gap_interrupt)(void);
static void (*fake_exclusion_observe)(u32 guard, u32 pending);
static void (*fake_scan_admitted)(void);
static void (*fake_stop_scan_refused)(const u32 origin[2]);
#endif
static u32 fake_consume_timer, fake_timer_maps, fake_timer_sets_enabled;
static u32 fake_bad_cancel;             /* a cancel of a handle not outstanding */
static u32 fake_ev_max;                 /* the most events queued at once */

/* Fake VMM registration with IF excluded by the executor, at any interrupt
   and lock depth. Tests can inject a callback during registration. */
u32 __cdecl vmm_set_timeout(u32 ms, void *func, u32 ref)
{
    int i;
    u32 handle;
    (void)ref;
    fake_sets++;
    if (func == (void *)thk_timer) {
        fake_timer_maps = fake_maps;
        if (cpu_flags() & 0x200) fake_timer_sets_enabled++;
    }
    fake_advance(fake_timeout_cost);
    if (fake_timeout_refusals) {
        fake_timeout_refusals--;
        return 0;
    }
    if (func == (void *)thk_defer) {
        fake_set_defer++;
        fake_set_defer_ms = ms;
    }
    for (i = 0; i < FAKE_TIMERS; i++)
        if (fake_tmr[i].handle == 0) {
            fake_tmr[i].handle = fake_next++;
            fake_tmr[i].func = func;
            fake_tmr[i].due = fake_reference_us() + (double)ms * 1000.0;
            handle = fake_tmr[i].handle;
            if (func == (void *)thk_timer && fake_consume_timer) {
                fake_consume_timer--;
                fake_tmr[i].handle = 0;
                vxd_timer(0, NULL);
            }
            return handle;
        }
    printf("FAIL fakevmm: no time-out free\n");
    fails++;
    return 0;
}

#ifdef VXD_FAKE_COUNT_TIMERS
static u32 fake_timers_of(void *func)
{
    int i;
    u32 n = 0;
    for (i = 0; i < FAKE_TIMERS; i++)
        if (fake_tmr[i].handle != 0 && fake_tmr[i].func == func) n++;
    return n;
}
#endif

void __cdecl vmm_cancel_timeout(u32 h)
{
    int i;
    fake_cancel_t++;
    for (i = 0; i < FAKE_TIMERS; i++)
        if (fake_tmr[i].handle == h && h != 0) {
            fake_tmr[i].handle = 0;
            return;
        }
    fake_bad_cancel++;
}

/* Fake VMM, either IF state, with the executor's registration exclusion. */
u32 __cdecl vmm_global_event(void *func, u32 ref)
{
    (void)ref;
    (void)func;
    fake_schedules++;
    if (fake_event_refusals) {
        fake_event_refusals--;
        return 0;
    }
    if (fake_nev >= FAKE_EVENTS) {
        printf("FAIL fakevmm: event queue full\n");
        fails++;
        return 0;
    }
    fake_ev[fake_nev++] = fake_next++;
    if (fake_nev > fake_ev_max) fake_ev_max = fake_nev;
    return fake_ev[fake_nev - 1];
}

void __cdecl vmm_cancel_event(u32 h)
{
    u32 i;
    fake_cancel_e++;
    for (i = 0; i < fake_nev; i++)
        if (fake_ev[i] == h && h != 0) {
            for (; i + 1 < fake_nev; i++) fake_ev[i] = fake_ev[i + 1];
            fake_nev--;
            return;
        }
    fake_bad_cancel++;
}

/* the targets, declared by rdcvlib.h, defined by rdcvexec.c */
static void fake_run_events(void)
{
    while (fake_nev > 0) {
        u32 i;
        for (i = 0; i + 1 < fake_nev; i++) fake_ev[i] = fake_ev[i + 1];
        fake_nev--;
        vxd_event(0, NULL);
    }
}

/* Fake scheduler, outside VMM callbacks and with no contract lock. */
static void fake_fire_timers(void)
{
    int i;
    void *func;
    fake_serve_now();
    if (fake_service_reload) {
        double serviced = fake_serviced_ticks();
        /* VMM time-outs on this path run as part of an IRQ0 pass. */
        if (!(fake_eflags & 0x200) || fake_irq0_req || (fake_pic_mask & 1) ||
            serviced == fake_timer_service) return;
        fake_timer_service = serviced;
    }
    for (i = 0; i < FAKE_TIMERS; i++)
        if (fake_tmr[i].handle != 0 && fake_reference_us() >= fake_tmr[i].due) {
            func = fake_tmr[i].func;
            fake_tmr[i].handle = 0;
            if (func == (void *)thk_timer) vxd_timer(0, NULL);
            else if (func == (void *)thk_defer) vxd_defer(0, NULL);
        }
}

/* ms milliseconds of virtual time: each one the time-outs due, then the events */
static void fake_run_ms(u32 ms)
{
    while (ms--) {
        fake_advance(1000);
        fake_fire_timers();
        fake_run_events();
    }
}

/* ---- a test's host ---- */
#define T_STACK_DWORDS  8192
static u32 t_stack[T_STACK_DWORDS];
static RDCV_HOST th;

/* IF-enabled fixture setup. Give the modeled callbacks and associated scan
   room under the aggregate IRQ exclusion bound, using a separate PIT leg. */
#define FAKE_ROOMY_CLOCK(p) do {                                      \
    th.period_ms = 3;                                                \
    (p)->PitReload = fake_service_reload = 3579;                      \
    (p)->SetIfOffUs = 2600;                                           \
} while (0)
static char t_log[16384];
static u32 t_log_len, t_log_lines;
static void (*t_log_hook)(void);

static void t_logf(u32 level, const char *fmt, ...)
{
    char line[512];
    va_list ap;
    size_t n;
    (void)level;
    va_start(ap, fmt);
    vsprintf(line, fmt, ap);
    va_end(ap);
    n = strlen(line);
    if (t_log_len + n < sizeof(t_log)) {
        memcpy(t_log + t_log_len, line, n + 1);
        t_log_len += (u32)n;
    }
    t_log_lines++;
    if (t_log_hook != NULL) t_log_hook();
}

static int t_kept_none(u32 bus, u32 dev, u32 fn)
{
    (void)bus;
    (void)dev;
    (void)fn;
    return 0;
}

static void t_nothing(void)
{
}

/* IF-enabled test control, with no lock or interrupt depth. */
static void t_host(void (*body)(void))
{
    memset(&th, 0, sizeof(th));
    th.host_size = sizeof(th);
    th.work_body = body;
    th.deferred = t_nothing;
    th.inline_poll = t_nothing;
    th.pci_kept = t_kept_none;
    th.logf = t_logf;
    th.stack = t_stack;
    th.stack_dwords = T_STACK_DWORDS;
    th.period_ms = 10;
    th.pass_ms = 100;
    th.budget_ms = 2;
    th.callback_us = 1700;
    th.boundary_us = 100;
    th.heap_part = 64UL * 1024;
    th.ladder[0] = 128;
    th.ladder[1] = 64;
    th.ladder[2] = 32;
    th.max_phys_page = 0xFFFFF;
    th.clock = RDCV_CLOCK_VTD;
}

/* Serialized fake reset, with no outstanding callbacks, locks or interrupt depth. */
static void fake_reset(void)
{
    memset(fake_tmr, 0, sizeof(fake_tmr));
    fake_nev = 0;
    fake_sets = fake_set_defer = fake_set_defer_ms = fake_cancel_t = fake_schedules = fake_cancel_e = 0;
    fake_bad_cancel = fake_ev_max = 0;
    fake_timeout_cost = fake_timeout_refusals = fake_event_refusals = 0;
#ifdef VXD_FAKE_EXCLUSION_END
    fake_callout_prefix_us = 0;
    fake_gap_interrupt = NULL;
    fake_exclusion_observe = NULL;
    fake_scan_admitted = NULL;
    fake_stop_scan_refused = NULL;
#endif
    fake_consume_timer = fake_timer_maps = fake_timer_sets_enabled = 0;
    fake_rt_reads = fake_sys_reads = 0;
    fake_reference_base = 0;
    fake_service_reload = fake_service_missed = fake_service_generation = 0;
    fake_service_flags = fake_service_skew = 0;
    fake_service_sys_offset = fake_service_rt_offset = 0;
    fake_service_carry_num = 0;
    fake_service_carry_den = 1;
    fake_service_proof = fake_service_continuity = 0;
    fake_sys_last = fake_us / 1000;
    fake_sys_add = 0;
    fake_rt_manual = 0;
    fake_rt_val = fake_rt_step = fake_rt_limit = 0;
    fake_sys_fn = NULL;
    fake_held_us = fake_serve_at = 0;
    fake_wrap_us = fake_wrap_t0 = 0;
    fake_irq0_req = fake_held_quiet = fake_sys_moves = 0;
    fake_rt_scale = 1.0;
    fake_vpicd_calls = 0;
    fake_tsc_present = 0;
    fake_cpuid_only = 0;
    fake_cpuid_bad = 0;
    fake_tsc_per_us = 3000.0;
    fake_tsc_base = 0;
    fake_tsc_reads = 0;
    fake_tsc_read_us = 0;
    fake_port80_limit = 0;
    fake_version_calls = fake_page_allocs = fake_page_frees = fake_freed = fake_maps = 0;
    fake_refuse_rungs = 0;
    fake_map_fixed = 0;
    fake_map_answer = fake_map_cost = 0;
    fake_ver = 0x0400;
    fake_sys_frozen = 0;
    fake_sys_gran = 1;
    fake_read_us = 1;
    fake_eflags = 0x202;
    fake_irq_hook = NULL;
    fake_serve_hook = fake_serve_now;
    fake_before_cli = NULL;
    fake_irq0_service = NULL;
    fake_timer_service = 0;
    fake_e9_len = fake_com_len = 0;
    fake_e9[0] = fake_com[0] = 0;
    fake_com_polls = 0;
    fake_cfg_if_on = fake_cfc_outs = 0;
    fake_cfg_readonly = fake_w1c_status = 0;
    fake_no_mech1 = 0;
    fake_com_stuck = 0;
    t_log_len = t_log_lines = 0;
    t_log[0] = 0;
    t_log_hook = NULL;
}
