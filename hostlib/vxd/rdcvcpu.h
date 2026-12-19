/* rdcvcpu.h - the VxD helpers: port I/O and the processor helpers.

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuhost.h
     SHA-256 b6e5bb721ae8fad8eb92c563ca9bc2a45a250ed35d7ae3d742c0dec21a60708d
     Git blob 4b6c5d335f3ad15e0d8bf41f6f7db03ba40b2b2d

   Moved from rdc-usb-windows's src/vxd/rdcuhost.h, lines 17 to 39 in the
   record 0035 snapshot. Every line is placed in
   scripts/arrival/vxdhost-ranges.json (design record 0035, section 2). Open Watcom
   inline code (#pragma aux), as WINUSB 1.2's src/core/core.h writes its own;
   rdc-usb-windows's record 0003, section 9, covers it as that host's own
   assembly. That inline code was unchanged in the original move.

   The only file of hostlib/vxd that reaches the processor directly. The host tests
   (tests/host/vxdfake/rdcvcpu.h) give the same names on a model, with the same
   include guard, so that this file is skipped where the fake is included first. */
#ifndef RDCVCPU_H
#define RDCVCPU_H

/* ---- port I/O and processor helpers ---- */
u8 inb(u16 port);
#pragma aux inb = "in al,dx" parm [dx] value [al] modify exact [al];
u16 inw(u16 port);
#pragma aux inw = "in ax,dx" parm [dx] value [ax] modify exact [ax];
u32 inl(u16 port);
#pragma aux inl = "in eax,dx" parm [dx] value [eax] modify exact [eax];
void outb(u16 port, u8 v);
#pragma aux outb = "out dx,al" parm [dx] [al] modify exact [];
void outw(u16 port, u16 v);
#pragma aux outw = "out dx,ax" parm [dx] [ax] modify exact [];
void outl(u16 port, u32 v);
#pragma aux outl = "out dx,eax" parm [dx] [eax] modify exact [];

/* EFLAGS, then interrupts off; and EFLAGS put back (IF as it was) */
u32 cpu_save_cli(void);
#pragma aux cpu_save_cli = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
void cpu_restore(u32 flags);
#pragma aux cpu_restore = "push eax" "popfd" parm [eax] modify exact [];
u32 cpu_flags(void);
#pragma aux cpu_flags = "pushfd" "pop eax" value [eax] modify exact [eax];
u32 cpu_esp(void);
#pragma aux cpu_esp = "mov eax,esp" value [eax] modify exact [eax];

/* the processor's time-stamp counter (written new, design record 0035, section
   13, question 1258): the bits of EFLAGS that change when its ID bit (21) is
   flipped, put back after, 200000h where CPUID is there; CPUID's leaf 1, its
   features in EDX (bit 4 the counter), asked only where CPUID is there; and the
   counter read into t[0] (low) and t[1] (high) by RDTSC, asked only where it is
   there. CPUID and RDTSC are written as their bytes (0Fh A2h, 0Fh 31h). */
u32 cpu_id_flip(void);
#pragma aux cpu_id_flip = "pushfd" "pop eax" "mov ecx,eax" "xor eax,200000h" "push eax" "popfd" "pushfd" "pop eax" \
    "push ecx" "popfd" "xor eax,ecx" value [eax] modify exact [eax ecx];
u32 cpu_id1_edx(void);
#pragma aux cpu_id1_edx = "push ebx" "mov eax,1" 0x0f 0xa2 "pop ebx" value [edx] modify exact [eax ecx edx];
/* Any IF or lock state after the caller verifies the TSC feature bit. */
void cpu_tsc(u32 *t);
#pragma aux cpu_tsc = 0x0f 0x31 "mov [ebx],eax" "mov [ebx+4],edx" parm [ebx] modify exact [eax edx];


#ifdef RDCV_WIN3
#define RDCV_CPU_CLOCK_CPUID
/* IF-enabled control after the EFLAGS.ID probe and the relevant leaf-limit
   check and before taking a contract lock. Use subleaf zero. The helper
   compares the observed values with its recorded configuration table. */
void cpu_clock_cpuid(u32 leaf, u32 *regs);
#pragma aux cpu_clock_cpuid = "xor ecx,ecx" 0x0f 0xa2 "mov [esi],eax" "mov [esi+4],ebx" \
    "mov [esi+8],ecx" "mov [esi+12],edx" parm [eax] [esi] modify exact [eax ebx ecx edx];
#endif

#endif
