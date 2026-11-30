/* test_vxd_switch.c - the VxD helpers' switch, rdcvswt.asm, assembled for the build
   host and run (design record 0035, section 9, test_vxd_switch.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. The same source as a VxD assembles, as -f win32: a fresh work stack
   built as rdcvexec.c's work_fresh builds it, started through rdcv_work_start,
   parked and resumed many times; EBX, ESI, EDI, EBP and the carry flag of EFLAGS
   kept on both sides; the canary at the stack's bottom intact; ESP back where it
   was on the caller's side; an interrupt's frames, stood in for by a deep call made
   on the work stack between switches, leaving the kept registers and the canary as
   they were. The thunk's return path (UD2) is never reached: the entry never
   returns. The registers are set and read around each switch in inline assembly,
   so that the compiler holds nothing in them across it. Exit 0 when every check
   holds. */
#include <stdio.h>
#include <string.h>

#ifdef _MSC_VER
#pragma warning(disable: 4731)  /* EBP changed by the inline assembly, which saves and restores it */
#endif

typedef unsigned long u32;

void __cdecl rdcv_switch(u32 *save, u32 sp);
void __cdecl rdcv_work_start(void);

#define STACK_DWORDS    4096
#define FILL            0x5A5A5A5AUL
#define CANARY          16
#define ROUNDS          5000

static u32 stk[STACK_DWORDS];
static u32 main_sp, work_sp;
static u32 rounds_run, entered;
static int fails;

/* the caller's side, read back after each switch */
static u32 m_ebx, m_esi, m_edi, m_ebp, m_esp0, m_esp1, m_cf;
/* the work side's */
static u32 w_ebx, w_esi, w_edi, w_ebp, w_cf, w_bad;

#define CHECK(c, what) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, what); fails++; } } while (0)

static u32 deep(u32 n)
{
    volatile u32 pad[64];
    u32 i;
    for (i = 0; i < 64; i++) pad[i] = n + i;
    return n == 0 ? pad[3] : deep(n - 1) + pad[5];
}

static int canary_ok(void)
{
    int i;
    for (i = 0; i < CANARY; i++)
        if (stk[i] != FILL) return 0;
    return 1;
}

/* the work side: set its own registers, switch back, check them on resume */
static void work_round(void)
{
    __asm {
        push ebx
        push esi
        push edi
        push ebp
        mov ebx, 0xA1A1A1A1
        mov esi, 0xA2A2A2A2
        mov edi, 0xA3A3A3A3
        mov ebp, 0xA4A4A4A4
        clc
        push dword ptr [main_sp]
        push offset work_sp
        call rdcv_switch
        lea esp, [esp+8]
        mov eax, 0
        adc eax, 0
        mov dword ptr [w_cf], eax
        mov dword ptr [w_ebx], ebx
        mov dword ptr [w_esi], esi
        mov dword ptr [w_edi], edi
        mov dword ptr [w_ebp], ebp
        pop ebp
        pop edi
        pop esi
        pop ebx
    }
}

void __cdecl rdcv_work_entry(void)
{
    entered++;
    for (;;) {
        rounds_run++;
        if (rounds_run % 7 == 0) deep(8);   /* an interrupt's frames on the work stack */
        work_round();
        if (w_ebx != 0xA1A1A1A1UL || w_esi != 0xA2A2A2A2UL || w_edi != 0xA3A3A3A3UL ||
            w_ebp != 0xA4A4A4A4UL || w_cf != 0)
            w_bad++;
    }
}

/* the caller's side: one switch onto the work stack and back */
static void main_round(void)
{
    __asm {
        push ebx
        push esi
        push edi
        push ebp
        mov dword ptr [m_esp0], esp
        mov ebx, 0x11111111
        mov esi, 0x22222222
        mov edi, 0x33333333
        mov ebp, 0x44444444
        stc
        push dword ptr [work_sp]
        push offset main_sp
        call rdcv_switch
        lea esp, [esp+8]
        mov eax, 0
        adc eax, 0
        mov dword ptr [m_cf], eax
        mov dword ptr [m_esp1], esp
        mov dword ptr [m_ebx], ebx
        mov dword ptr [m_esi], esi
        mov dword ptr [m_edi], edi
        mov dword ptr [m_ebp], ebp
        pop ebp
        pop edi
        pop esi
        pop ebx
    }
}

int main(void)
{
    u32 *p = stk + STACK_DWORDS, i, f;
    u32 bad = 0;
    for (i = 0; i < STACK_DWORDS; i++) stk[i] = FILL;
    f = 0;
    __asm {
        pushfd
        pop eax
        mov dword ptr [f], eax
    }
    *--p = 0;
    *--p = (u32)rdcv_work_start;
    *--p = 0;
    *--p = 0;
    *--p = 0;
    *--p = 0;
    *--p = (f & 0x200) | 2;
    work_sp = (u32)p;
    for (i = 0; i < ROUNDS; i++) {
        main_round();
        if (m_ebx != 0x11111111UL || m_esi != 0x22222222UL || m_edi != 0x33333333UL || m_ebp != 0x44444444UL ||
            m_cf != 1 || m_esp1 != m_esp0)
            bad++;
        if (rounds_run % 7 == 0) deep(8);   /* and on the caller's side */
    }
    CHECK(entered == 1, "the fresh stack started once, through rdcv_work_start");
    CHECK(rounds_run == ROUNDS, "parked and resumed each round");
    CHECK(bad == 0, "EBX, ESI, EDI, EBP and the carry flag kept, ESP back, on the caller's side");
    CHECK(w_bad == 0, "the same kept on the work side");
    CHECK(canary_ok(), "the canary at the work stack's bottom intact");
    CHECK(work_sp > (u32)stk && work_sp < (u32)(stk + STACK_DWORDS), "the work side's ESP on its stack");
    printf("test_vxd_switch: %u rounds, %d failures\n", (unsigned)rounds_run, fails);
    return fails ? 1 : 0;
}
