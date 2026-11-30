; rdcvvtd.asm - the VxD helpers: the wrappers of VTD_Get_Real_Time,
; Cancel_Global_Event and VPICD_Get_IRQ_Complete_Status, the three services the
; helpers call that WINUSB's entry file does not wrap.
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
; scripts/arrival/vxdhost-ranges.json; written new there by that repository's
; design record 0003, section 9. An object of its own (design record 0035, section
; 5.4): the switch beside them is assembled for the host tests, these are not. The
; service numbers are the host's include's, generated from its kit at each build
; (record 0035, question 73).

        bits 32

%include "vxdsvc.inc"

segment _LTEXT public class=CODE use32 align=16

global _vtd_real_time
global _vmm_cancel_event
global _vpicd_irq_status

; u32 vtd_real_time(void): VTD_Get_Real_Time's count in EDX:EAX, the low dword
; returned. VTD changes EAX and EDX, which __cdecl leaves to the callee.
_vtd_real_time:
        int 20h
        dd SVC_VTD_VTD_Get_Real_Time
        ret

; void vmm_cancel_event(u32 h): Cancel_Global_Event, the handle in ESI.
_vmm_cancel_event:
        push esi
        mov esi, [esp+8]
        int 20h
        dd SVC_VMM_Cancel_Global_Event
        pop esi
        ret

; u32 vpicd_irq_status(u32 irq): VPICD_Get_IRQ_Complete_Status, the IRQ's number
; in EAX, its status returned from ECX (written new: question 940). The service
; uses ECX and the flags, which __cdecl leaves to the callee; its carry, whether
; the IRQ is virtualized, is not read.
_vpicd_irq_status:
        mov eax, [esp+4]
        int 20h
        dd SVC_VPICD_VPICD_Get_IRQ_Complete_Status
        mov eax, ecx
        ret
