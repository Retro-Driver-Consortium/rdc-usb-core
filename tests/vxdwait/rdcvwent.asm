; rdcvwent.asm - the test VxD of the VxD helpers' waits (tests/vxdwait): its
; DDB, its control entry, and the bounds of its uninitialized data.
;
; Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
;
; Written new (design record 0035, section 13, question 1219). Test code: no image
; of a release is built from it. The DDB's fields are VxD_Desc_Block's, in the
; order the Windows 3.0 and 3.1 kits' VMM.INC give them, with the Windows 3.1
; kit's SDK version, 030Ah, so that one image is offered to Windows 3.0, 3.1, 95
; and 98 SE; the registers of a control message are those kits' (EAX the message,
; EBX the VM handle, the carry set to fail it).
        bits 32

segment _LTEXT public class=CODE use32 align=16
segment _LDATA public class=CODE use32 align=16

extern _vwt_control

segment _LDATA
global RDCVWT_DDB
RDCVWT_DDB:
        dd 0                    ; DDB_Next
        dw 030Ah                ; DDB_SDK_Version
        dw 0                    ; DDB_Req_Device_Number: Undefined_Device_ID
        db 1, 0                 ; DDB_Dev_Major_Version, DDB_Dev_Minor_Version
        dw 0                    ; DDB_Flags
        db 'RDCVWT  '           ; DDB_Name
        dd 080000000h           ; DDB_Init_Order: Undefined_Init_Order
        dd Control              ; DDB_Control_Proc
        dd 0                    ; DDB_V86_API_Proc
        dd 0                    ; DDB_PM_API_Proc
        dd 0                    ; DDB_V86_API_CSIP
        dd 0                    ; DDB_PM_API_CSIP
        dd 0                    ; DDB_Reference_Data
        dd 0                    ; DDB_Service_Table_Ptr
        dd 0                    ; DDB_Service_Table_Size

; The C data, in the order the group keeps them, with the uninitialized data
; between two labels: this object is linked first, so that its _BSS opens the
; group's and ZZBSS follows every other object's.
segment CONST public class=DATA use32 align=4
segment CONST2 public class=DATA use32 align=4
segment _DATA public class=DATA use32 align=4
segment _BSS public class=BSS use32 align=16
bss_begin:
segment ZZBSS public class=BSS use32 align=16
bss_end:
group DGROUP CONST CONST2 _DATA _BSS ZZBSS

segment _LTEXT

; The control entry: every register kept, the carry set when the C side answers
; 1. At Sys_Critical_Init (EAX 0), the first message, the uninitialized data is
; zeroed before any C code runs, so that nothing rests on what the loader left
; in its pages.
Control:
        test eax, eax
        jnz .call
        pushad
        cld
        mov edi, bss_begin
        mov ecx, bss_end
        sub ecx, edi
        xor eax, eax
        rep stosb
        popad
.call:
        pushad
        cld                     ; the C code assumes DF clear
        push ebx
        push eax
        call _vwt_control
        add esp, 8
        bt eax, 0
        popad
        ret
