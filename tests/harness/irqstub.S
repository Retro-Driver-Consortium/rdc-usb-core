/*
 * irqstub.S - the entry stubs and table loads of the harness's interrupt
 * configurations (rdc-usb-core design record 0049, section 3.2). Written
 * new here; not from WINUSB 1.4. Linked only into the images built for the
 * interrupt configurations (run_harness.py, "-irq" images).
 *
 * The multiboot loader leaves GDTR undefined (Multiboot 0.6.96, section
 * 3.2, "Machine state"), and an interrupt gate loads CS from its selector
 * through the GDT, so the harness loads a flat GDT of its own before its
 * IDT. Each of the 48 vectors 00h to 2Fh (the processor's exceptions, then
 * the two 8259s remapped to 20h to 2Fh) enters a stub that pushes a dummy
 * error code where the processor pushes none, then its vector, and joins
 * one common path: the general registers saved, the direction flag
 * cleared, HarnessIrqEntry(vector, error code, eip) called by the C
 * convention, the registers restored and IRET. An interrupt gate clears IF,
 * so no stub is entered inside another.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

    .section .text

/* void HarnessLoadGdt(const void *Gdtr): selectors 08h code, 10h data */
    .globl HarnessLoadGdt
HarnessLoadGdt:
    movl 4(%esp), %eax
    lgdt (%eax)
    ljmp $0x08, $1f
1:  movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    ret

/* void HarnessLoadIdt(const void *Idtr) */
    .globl HarnessLoadIdt
HarnessLoadIdt:
    movl 4(%esp), %eax
    lidt (%eax)
    ret

/* the vectors whose exception pushes an error code: 8, 10 to 14, 17 */
#define STUB_NOERR(n) \
    .globl HarnessVec##n; HarnessVec##n: pushl $0; pushl $(n); jmp IrqCommon
#define STUB_ERR(n) \
    .globl HarnessVec##n; HarnessVec##n: pushl $(n); jmp IrqCommon

STUB_NOERR(0)
STUB_NOERR(1)
STUB_NOERR(2)
STUB_NOERR(3)
STUB_NOERR(4)
STUB_NOERR(5)
STUB_NOERR(6)
STUB_NOERR(7)
STUB_ERR(8)
STUB_NOERR(9)
STUB_ERR(10)
STUB_ERR(11)
STUB_ERR(12)
STUB_ERR(13)
STUB_ERR(14)
STUB_NOERR(15)
STUB_NOERR(16)
STUB_ERR(17)
STUB_NOERR(18)
STUB_NOERR(19)
STUB_NOERR(20)
STUB_NOERR(21)
STUB_NOERR(22)
STUB_NOERR(23)
STUB_NOERR(24)
STUB_NOERR(25)
STUB_NOERR(26)
STUB_NOERR(27)
STUB_NOERR(28)
STUB_NOERR(29)
STUB_NOERR(30)
STUB_NOERR(31)
STUB_NOERR(32)
STUB_NOERR(33)
STUB_NOERR(34)
STUB_NOERR(35)
STUB_NOERR(36)
STUB_NOERR(37)
STUB_NOERR(38)
STUB_NOERR(39)
STUB_NOERR(40)
STUB_NOERR(41)
STUB_NOERR(42)
STUB_NOERR(43)
STUB_NOERR(44)
STUB_NOERR(45)
STUB_NOERR(46)
STUB_NOERR(47)

/* the stack at entry: vector, error code, EIP, CS, EFLAGS. The frame is
   kept and its address held in EBX, which the C convention preserves; the
   call is made with ESP aligned to 16, as the i386 System V ABI that GCC
   assumes requires at a call (an interrupt arrives at any alignment) */
IrqCommon:
    pushal
    cld
    movl %esp, %ebx
    andl $-16, %esp
    subl $4, %esp
    pushl 40(%ebx)
    pushl 36(%ebx)
    pushl 32(%ebx)
    call HarnessIrqEntry
    movl %ebx, %esp
    popal
    addl $8, %esp
    iret

/* the stubs' addresses, in vector order, for the IDT */
    .section .rodata
    .align 4
    .globl HarnessVecTable
HarnessVecTable:
    .long HarnessVec0, HarnessVec1, HarnessVec2, HarnessVec3
    .long HarnessVec4, HarnessVec5, HarnessVec6, HarnessVec7
    .long HarnessVec8, HarnessVec9, HarnessVec10, HarnessVec11
    .long HarnessVec12, HarnessVec13, HarnessVec14, HarnessVec15
    .long HarnessVec16, HarnessVec17, HarnessVec18, HarnessVec19
    .long HarnessVec20, HarnessVec21, HarnessVec22, HarnessVec23
    .long HarnessVec24, HarnessVec25, HarnessVec26, HarnessVec27
    .long HarnessVec28, HarnessVec29, HarnessVec30, HarnessVec31
    .long HarnessVec32, HarnessVec33, HarnessVec34, HarnessVec35
    .long HarnessVec36, HarnessVec37, HarnessVec38, HarnessVec39
    .long HarnessVec40, HarnessVec41, HarnessVec42, HarnessVec43
    .long HarnessVec44, HarnessVec45, HarnessVec46, HarnessVec47
