; rdcvswt.asm - the VxD helpers: the work stack's switch and the fresh stack's thunk.
;
; Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
;
; Source fingerprints for the rdc-usb-windows files as moved:
; src/vxd/rdcuswt.asm
;   SHA-256 1ccbbc07d13066b0d661a9eb400592eec6aaa5fb024b3f4ec170969ea4594668
;   Git blob a30b7192ecb1b6b5e78355b5584782e65863c399
;
; Moved from rdc-usb-windows's src/vxd/rdcuswt.asm (record 0035
; snapshot), every line placed in
; scripts/arrival/vxdhost-ranges.json: the names rdcv_, the thunk's call the
; helpers' C entry. Written new there by that repository's design record 0003,
; section 9, which covers it as new assembly, and moved by design record 0035,
; section 2. The two service wrappers that file also held are rdcvvtd.asm's, so
; that the host tests can assemble this file alone. The switch is the one
; rdc-usb-core's record 0007, section 4.6, states for every host with no thread
; ("The switch's ABI"), the same as rdc-usb-dos's src/dos/rdcuswt.asm:
;
; void __cdecl rdcv_switch(u32 *save, u32 sp)
;   __cdecl on both sides (rdcvlib.h declares it so): the arguments on the stack,
;   EAX, ECX and EDX the callee's to change, EBX, ESI, EDI and EBP kept. It pushes
;   EBP, EBX, ESI, EDI and EFLAGS on the stack it leaves, stores ESP through save,
;   loads sp, and pops the same from the stack it arrives on. DS, ES, FS, GS and SS
;   are VMM's flat ring 0 selectors on both sides and are not touched; DF is clear on
;   both sides (the thunks clear it on every entry, and the compiled code keeps it
;   clear). IF is whatever the side arrived at saved: the pump's, or the fresh
;   stack's (rdcvexec.c, work_fresh).
;
; rdcv_work_start
;   The return address of a fresh work stack's frame: it calls the helpers' C entry,
;   which calls the host's work body, which never returns; if it did, UD2 raises an
;   invalid opcode fault in ring 0, which Windows reports, rather than run on.
;
; Assembled by NASM as -f obj for a VxD and as -f win32 for the host tests, the
; same source.

        bits 32

%include "vxdsvc.inc"

segment _LTEXT public class=CODE use32 align=16

global _rdcv_switch
global _rdcv_work_start
extern _rdcv_work_entry

_rdcv_switch:
        mov eax, [esp+4]                ; save
        mov edx, [esp+8]                ; sp
        push ebp
        push ebx
        push esi
        push edi
        pushfd
        mov [eax], esp
        mov esp, edx
        popfd
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

_rdcv_work_start:
        call _rdcv_work_entry
        ud2
