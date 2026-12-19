/* vxdfake/rdcvcpu.h - the host tests' stand-in for hostlib/vxd/rdcvcpu.h (design
   record 0035, section 9).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. The same names as the real header, with its include guard, so that a
   test that includes this file first and then the helpers' sources gets these in
   place of the processor's: the ports answered from a model (0CF8h and 0CFCh a
   configuration space of a few functions, each access made with IF on counted,
   writes counted, made read-only or the status register write-one-to-clear when
   the test asks; E9h and COM1 into buffers, each kept a string; 80h a read that
   lets virtual time pass), EFLAGS a variable whose IF the test reads, and an
   interrupt hook the test may set, called each time the code puts IF back on, as an
   interrupt held while IF was off would be taken there. ESP is read from a local's
   address, which is on the stack in use, the work stack included. Include
   rdcvlib.h before it, for the types. */
#ifndef RDCVCPU_H
#define RDCVCPU_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- virtual time: microseconds; each read of port 80h lets one pass ---- */
static u32 fake_us;                     /* the time */
static u32 fake_read_us = 1;            /* what each read of a clock lets pass */
static int fake_sys_frozen;             /* Get_System_Time stands still */
static u32 fake_port80;                 /* reads of port 80h */
static u32 fake_port80_limit;           /* a watchdog: more reads than this fail the test (0: none) */

/* The reference advances independently of timer delivery and TSC rate.
   Tests that cross the scheduler's raw microsecond wrap extend it here. */
static double fake_reference_base;

#define fake_reference_us() (fake_reference_base + (double)fake_us)
#define fake_advance(us) do {                                             \
    u32 elapsed_us = (us);                                                \
    if (elapsed_us > 0xFFFFFFFFUL - fake_us) fake_reference_base += 4294967296.0; \
    fake_us += elapsed_us;                                                      \
} while (0)

/* ---- EFLAGS ---- */
static u32 fake_eflags = 0x202;         /* IF on */
static void (*fake_irq_hook)(void);     /* taken where IF comes back on */
static int fake_in_irq;
static u32 fake_irqs;
static u32 fake_cli_step_us;
static u32 fake_restore_step_us;
static u32 fake_if_ons;                 /* sections with interrupts off begun with IF on */
static void (*fake_serve_hook)(void);   /* the timer's request served where IF comes back on */
static void (*fake_before_cli)(void);   /* capture the most recent serviced tick */
static u32 fake_excluded_tsc_reads, fake_stall_spin_reads;

static void fake_irq_point(void)
{
    if (fake_irq_hook != NULL && !fake_in_irq) {
        fake_in_irq = 1;
        fake_irqs++;
        fake_irq_hook();
        fake_in_irq = 0;
    }
}

/* Any context. A new outer exclusion starts a separate read sequence. */
static u32 cpu_save_cli(void)
{
    u32 f = fake_eflags;
    if (f & 0x200) {
        if (fake_before_cli != NULL) fake_before_cli();
        fake_if_ons++;
        fake_excluded_tsc_reads = 0;
    }
    fake_eflags &= ~0x200UL;
    fake_advance(fake_cli_step_us);
    return f;
}

/* Any context. The restore suffix is still spent with IF clear. */
static void cpu_restore(u32 flags)
{
    int on = (flags & 0x200) && !(fake_eflags & 0x200);
    if (!(fake_eflags & 0x200)) fake_advance(fake_restore_step_us);
    fake_eflags = flags;
    if (on && fake_serve_hook != NULL) fake_serve_hook();
    if (on) fake_irq_point();
}

static u32 cpu_flags(void)
{
    return fake_eflags;
}

static u32 fake_addr(volatile u32 *p)
{
    return (u32)p;
}

static u32 cpu_esp(void)
{
    volatile u32 here = 0;
    return fake_addr(&here);
}

/* ---- the time-stamp counter: present or not, at fake_tsc_per_us ticks a
   microsecond of the time from fake_tsc_base (a double, so that it may start near a
   wrap of its low dword); reading it lets fake_tsc_read_us pass, none unless the
   test asks (a stall made of its ticks alone needs some) ---- */
static u32 fake_tsc_read_us;
static int fake_tsc_present;
static int fake_cpuid_only;             /* CPUID there, no counter (a 486 that has CPUID) */
static u32 fake_cpuid_bad;              /* CPUID asked where EFLAGS's ID bit does not change: a fault */
static double fake_tsc_per_us = 3000.0;
static double fake_tsc_base;
static u32 fake_tsc_reads;
static u32 fake_tsc_offset_lo, fake_tsc_offset_hi;
static void (*fake_if_tsc_hook)(void);

static u32 cpu_id_flip(void)
{
    return fake_tsc_present || fake_cpuid_only ? 0x200000UL : 0;
}

static u32 cpu_id1_edx(void)
{
    if (!fake_tsc_present && !fake_cpuid_only) fake_cpuid_bad++;
    return fake_tsc_present ? 0x10UL : 0;
}

/* Any IF, InterruptDepth or lock state, after the TSC feature check. */
static void cpu_tsc(u32 *t)
{
    double v, hi;
    fake_advance(fake_tsc_read_us);
    if ((fake_eflags & 0x200) && fake_if_tsc_hook) fake_if_tsc_hook();
    v = fake_tsc_base + fake_reference_us() * fake_tsc_per_us;
    hi = (double)(u32)(v / 4294967296.0);
    fake_tsc_reads++;
    if (!(fake_eflags & 0x200) && ++fake_excluded_tsc_reads > 2)
        fake_stall_spin_reads++;
    t[0] = (u32)(v - hi * 4294967296.0) + fake_tsc_offset_lo;
    t[1] = (u32)hi + fake_tsc_offset_hi + (t[0] < fake_tsc_offset_lo);
}

#define RDCV_CPU_CLOCK_CPUID
#define RDCV_CLOCK_FIXTURE
static int fake_clock_hypervisor = 1;
static u32 fake_clock_hyper_max = 0x40000000UL;
static u32 fake_clock_hyper_reads;
static const RDCV_CLOCK_PROFILE *fake_clock_leg_constants;
static int fake_clock_overlap;
static int fake_clock_distinct_period;

/* IF-enabled qualification after the ID-bit probe; register order is
   EAX, EBX, ECX, EDX. */
static void cpu_clock_cpuid(u32 leaf, u32 *regs)
{
    if (!fake_tsc_present && !fake_cpuid_only) fake_cpuid_bad++;
    regs[0] = regs[1] = regs[2] = regs[3] = 0;
    if (leaf == 0) {
        regs[0] = 1;
        regs[1] = 0x756E6547UL;
        regs[2] = 0x6C65746EUL;
        regs[3] = 0x49656E69UL;
    } else if (leaf == 1) {
        regs[0] = 0x525UL;
        regs[2] = fake_clock_hypervisor ? 0x80000000UL : 0;
        regs[3] = cpu_id1_edx();
    } else if (leaf == 0x40000000UL) {
        fake_clock_hyper_reads++;
        regs[0] = fake_clock_hyper_max;
        regs[1] = 0x54474354UL;
        regs[2] = 0x43544743UL;
        regs[3] = 0x47435447UL;
    }
}

/* ---- the ports ---- */
#define FAKE_FUNCS      4
static struct {
    u32 bus, dev, fn;
    u32 cfg[64];
} fake_fn[FAKE_FUNCS];
static u32 fake_nfn;
static u32 fake_cf8;
static u8 fake_pic_mask;
static u32 fake_pic_read_us;
static int fake_no_mech1;               /* the address register does not hold */
static u32 fake_cf8_outs;               /* writes of the address register */
static char fake_e9[8192];
static u32 fake_e9_len;
static char fake_com[8192];
static u32 fake_com_len;
static u32 fake_com_base = 0x3F8;
static int fake_com_stuck;              /* the transmitter never empties */
static u32 fake_com_polls;
static u32 fake_cfg_if_on;              /* accesses of 0CF8h to 0CFFh made with IF on */
static u32 fake_cfc_outs;               /* writes of the data port, 0CFCh to 0CFFh */
static u32 fake_command_lost_after_write;
static int fake_cfg_readonly;           /* writes of configuration space change nothing */
static int fake_w1c_status;             /* the status register (offset 06h) write-one-to-clear */

static u32 *fake_cfg_at(u32 addr)
{
    u32 i, bus = (addr >> 16) & 0xFF, dev = (addr >> 11) & 31, fn = (addr >> 8) & 7;
    for (i = 0; i < fake_nfn; i++)
        if (fake_fn[i].bus == bus && fake_fn[i].dev == dev && fake_fn[i].fn == fn)
            return &fake_fn[i].cfg[(addr & 0xFC) / 4];
    return NULL;
}

/* Any IF, InterruptDepth or lock state. Return the selected device's port. */
static u32 fake_in(u16 port, int size)
{
    u32 *p, v;
    if (port == 0x21) {
        fake_advance(fake_pic_read_us);
        return fake_pic_mask;
    }
    if (port == 0x80) {
        fake_port80++;
        fake_us++;
        if (fake_port80_limit != 0 && fake_port80 > fake_port80_limit) {
            /* a loop that never ends on the clock it waits for: fail, not hang */
            printf("FAIL vxdfake: %lu reads of port 80h: a wait that does not end\n", (unsigned long)fake_port80);
            exit(1);
        }
        return 0xFF;
    }
    if (port >= 0xCF8 && port < 0xD00 && (fake_eflags & 0x200)) fake_cfg_if_on++;
    if (port == 0xCF8) return fake_no_mech1 ? 0 : fake_cf8;
    if (port >= 0xCFC && port < 0xD00) {
        if (port == 0xCFC && size == 2 && (fake_cf8 & 0xFC) == 4 &&
            fake_command_lost_after_write && fake_cfc_outs == fake_command_lost_after_write) {
            fake_command_lost_after_write = 0;
            return 0xFFFFU;
        }
        p = (fake_cf8 & 0x80000000UL) ? fake_cfg_at(fake_cf8) : NULL;
        v = p != NULL ? *p : 0xFFFFFFFFUL;
        v >>= (port & 3) * 8;
        return size == 1 ? (v & 0xFF) : size == 2 ? (v & 0xFFFF) : v;
    }
    if (port == fake_com_base + 5) {
        fake_com_polls++;
        return fake_com_stuck ? 0 : 0x20;
    }
    return 0xFFFFFFFFUL;
}

static void fake_out(u16 port, int size, u32 v)
{
    u32 *p, sh, m, nv;
    if (port >= 0xCF8 && port < 0xD00 && (fake_eflags & 0x200)) fake_cfg_if_on++;
    if (port == 0xCF8) {
        fake_cf8 = v;
        fake_cf8_outs++;
        return;
    }
    if (port >= 0xCFC && port < 0xD00) {
        fake_cfc_outs++;
        p = (fake_cf8 & 0x80000000UL) ? fake_cfg_at(fake_cf8) : NULL;
        if (p == NULL || fake_cfg_readonly) return;
        sh = (port & 3) * 8;
        m = size == 1 ? 0xFFUL : size == 2 ? 0xFFFFUL : 0xFFFFFFFFUL;
        nv = (*p & ~(m << sh)) | ((v & m) << sh);
        /* the status register: a one written clears its bit, a zero leaves it */
        if (fake_w1c_status && (fake_cf8 & 0xFC) == 4)
            nv = (nv & 0xFFFFUL) | (*p & 0xFFFF0000UL & ~(((v & m) << sh) & (m << sh)));
        *p = nv;
        return;
    }
    if (port == 0xE9) {
        if (fake_e9_len < sizeof(fake_e9) - 1) fake_e9[fake_e9_len++] = (char)v;
        fake_e9[fake_e9_len] = 0;
        return;
    }
    if (port == fake_com_base) {
        if (fake_com_len < sizeof(fake_com) - 1) fake_com[fake_com_len++] = (char)v;
        fake_com[fake_com_len] = 0;
        return;
    }
}

/* external, as the real ones are declared: the helpers use some of them only */
u8 inb(u16 port) { return (u8)fake_in(port, 1); }
u16 inw(u16 port) { return (u16)fake_in(port, 2); }
u32 inl(u16 port) { return fake_in(port, 4); }
void outb(u16 port, u8 v) { fake_out(port, 1, v); }
void outw(u16 port, u16 v) { fake_out(port, 2, v); }
void outl(u16 port, u32 v) { fake_out(port, 4, v); }

#endif
