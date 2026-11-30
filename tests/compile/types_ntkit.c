/*
 * types_ntkit.c - a compile-only check of the base types (rdcutypes.h,
 * design record 0026) as an NT host file meets them: the kit's ntddk.h
 * first, then rdcutypes.h, the shared layer's usbnt.h and the contract, with no clash
 * of types; the header's width checks then hold the kit's types. Nothing is
 * linked or run.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <ntddk.h>
#include "rdcutypes.h"
#include "usbnt.h"
#include "rdcuhost.h"

OS_ASSERT(BooleanIsNotRdcuBool, sizeof(BOOLEAN) != sizeof(RDCU_BOOL));

/* A base type and a kit type in one unit. */
VOID TypesNtkitProbe(PUCHAR Buf, PULONG Len, KIRQL Level)
{
    if (Buf != NULL && Len != NULL) {
        *Len = (ULONG)Buf[0] + (ULONG)Level;
    }
}

/* The wide character as the kit gives it, which rdcutypes.h then leaves
   alone (design record 0051, section 4.1). */
ULONG TypesNtkitWide(PCWSTR Text)
{
    WCHAR c;

    c = (Text != NULL) ? Text[0] : (WCHAR)0;
    return (ULONG)c;
}
