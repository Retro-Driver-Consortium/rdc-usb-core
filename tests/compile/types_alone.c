/*
 * types_alone.c - a compile-only check of the base types (rdcutypes.h,
 * design record 0026) as a class core includes them: the header alone and
 * twice, then the shared layer's usbnt.h and the contract after it, with no
 * operating system header; BOOLEAN one byte beside the contract's 32-bit
 * RDCU_BOOL; WCHAR and PCWSTR (design record 0051, section 4.1). Nothing
 * is linked or run.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcutypes.h"
#include "rdcutypes.h"
#include "usbnt.h"
#include "rdcuhost.h"

OS_ASSERT(BooleanIsNotRdcuBool, sizeof(BOOLEAN) != sizeof(RDCU_BOOL));
OS_ASSERT(UlongIsRdcuU32, sizeof(ULONG) == sizeof(RDCU_U32));
OS_ASSERT(PvoidIsRdcuUptr, sizeof(PVOID) == sizeof(RDCU_UPTR));

VOID TypesAloneProbe(PUCHAR Buf, PULONG Len, BOOLEAN Flag)
{
    if (Buf != NULL && Len != NULL && Flag != FALSE) {
        *Len = (ULONG)Buf[0] + (ULONG)(USHORT)(SHORT)(CHAR)Buf[1] + (ULONG)(LONG)TRUE;
    }
}

ULONG TypesAloneWide(PCWSTR Text)
{
    WCHAR c;

    c = (Text != NULL) ? Text[0] : (WCHAR)0;
    return (ULONG)c;
}
