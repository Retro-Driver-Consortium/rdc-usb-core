; rdcvsvc.asm - the VxD helpers: the time-out's, the global event's and the
; deadline's thunks, and the VMM service wrappers callable from C (cdecl).
;
; Adapted from WINUSB 1.2's src/vxd/vxdent.asm, https://github.com/ages2001/WINUSB,
; WINUSB 1.2 snapshot, which carries no notice of its
; own. Its source lines and pins are in docs/provenance/vxd-ranges.json
; (design record 0035, section 7). The service
; numbers come from vxdsvc.inc, which each host generates from its kit at each
; build (record 0035, question 73); this repository's build assembles the file
; against an include of placeholder numbers made from services.txt, a compile
; check only.
;
; RDCV_WIN3: the wrappers of Get_System_Time and _PageFree, which only a host for
; Windows 3.x calls, so that no other host links them (record 0035, section 5.4).
        bits 32

%include "vxdsvc.inc"


%macro VMMCALL 1
        int 20h
        dd %1
%endmacro

segment _LTEXT public class=CODE use32 align=16

extern _vxd_timer
extern _vxd_event
extern _vxd_defer

global _thk_timer
_thk_timer:
        pushad
        cld                     ; C code assumes DF = 0
        push ebp
        push ebx
        call _vxd_timer
        add esp, 8
        popad
        ret

global _thk_event
_thk_event:
        pushad
        cld                     ; C code assumes DF = 0
        push ebp
        push ebx
        call _vxd_event
        add esp, 8
        popad
        ret

; the deadline's one-shot time-out (record 0035, section 3.9): the time-out's
; thunk with a target of its own
global _thk_defer
_thk_defer:
        pushad
        cld                     ; C code assumes DF = 0
        push ebp
        push ebx
        call _vxd_defer
        add esp, 8
        popad
        ret

; u32 vmm_version(void): 0300h Windows 3.0, 030Ah Windows 3.1
global _vmm_version
_vmm_version:
        push ecx
        push esi
        VMMCALL SVC_VMM_Get_VMM_Version
        movzx eax, ax
        pop esi
        pop ecx
        ret

%ifdef RDCV_WIN3
; u32 vmm_system_time(void): Get_System_Time, milliseconds in EAX
global _vmm_system_time
_vmm_system_time:
        VMMCALL SVC_VMM_Get_System_Time
        ret
%endif

; u32 vmm_page_alloc(u32 npages, u32 alignmask, u32 maxphyspg, u32 flags, u32 *phys, u32 *lin)
global _vmm_page_alloc
_vmm_page_alloc:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword [ebp+20]     ; flags
        push dword [ebp+24]     ; PhysAddr ptr
        push dword [ebp+16]     ; maxPhys
        push dword 0            ; minPhys
        push dword [ebp+12]     ; AlignMask
        push dword 0            ; VM
        push dword 1            ; PG_SYS
        push dword [ebp+8]      ; nPages
        VMMCALL SVC_VMM_PageAllocate
        add esp, 32
        mov ecx, [ebp+28]
        mov [ecx], edx
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

%ifdef RDCV_WIN3
; void vmm_page_free(u32 handle): _PageFree
global _vmm_page_free
_vmm_page_free:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword 0
        push dword [ebp+8]
        VMMCALL SVC_VMM_PageFree
        add esp, 8
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
%endif

; u32 vmm_map_phys(u32 phys, u32 len)
global _vmm_map_phys
_vmm_map_phys:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword 0
        push dword [ebp+12]
        push dword [ebp+8]
        VMMCALL SVC_VMM_MapPhysToLinear
        add esp, 12
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; u32 vmm_set_timeout(u32 ms, void *func, u32 ref) -> handle
global _vmm_set_timeout
_vmm_set_timeout:
        push ebx
        push esi
        push edi
        mov eax, [esp+16]
        mov esi, [esp+20]
        mov edx, [esp+24]
        VMMCALL SVC_VMM_Set_Global_Time_Out
        mov eax, esi
        pop edi
        pop esi
        pop ebx
        ret

; void vmm_cancel_timeout(u32 h)
global _vmm_cancel_timeout
_vmm_cancel_timeout:
        push esi
        mov esi, [esp+8]
        VMMCALL SVC_VMM_Cancel_Time_Out
        pop esi
        ret

; u32 vmm_global_event(void *func, u32 ref)
global _vmm_global_event
_vmm_global_event:
        push ebx
        push esi
        push edi
        mov esi, [esp+16]
        mov edx, [esp+20]
        VMMCALL SVC_VMM_Schedule_Global_Event
        mov eax, esi
        pop edi
        pop esi
        pop ebx
        ret
