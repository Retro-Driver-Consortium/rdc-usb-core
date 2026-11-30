/*
 * xhci_types.h - the types the xHCI core's files use beyond the base types
 * of src/include/rdcutypes.h (design record 0048, section 6). No operating
 * system header. A host file that includes its kit's ntdef.h (through
 * ntddk.h) first keeps the kit's names, under the same guard as
 * rdcutypes.h's; every kit read defines _NTDEF_ there.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 *
 * XHCI_C_ASSERT and XHCI_FIELD_OFFSET are xHCI98's
 * src/xhci_compat.h in the 3.6.0.0 snapshot (docs/legal-provenance.md).
 */

#ifndef XHCI_TYPES_H
#define XHCI_TYPES_H

#include "rdcutypes.h"

#if !defined(_NTDEF_)
#ifdef _WIN64
typedef unsigned __int64 ULONG_PTR;
#else
typedef unsigned long   ULONG_PTR;
#endif
typedef char *          PCHAR;
typedef unsigned short *PUSHORT;
/* The calling convention of the miniport interface's layouts
 * (xhci_usbport.h); nothing in the core calls through them. */
#define NTAPI __stdcall
#endif

#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(p) ((void)(p))
#endif

/* The controller lock's saved word (XhciControllerLockAcquire): the core's
 * own name, a UCHAR as both kits' KIRQL is. A macro, so that a unit that
 * includes a kit header first meets no name new to its compiler. */
#define XHCI_LOCK_WORD UCHAR

/*
 * C89 compile-time assertion. A false condition declares an array of negative
 * size, which MSVC 6.0 rejects with "C2118: negative subscript or subscript is
 * too large". The diagnostic carries the file and line but *not* the assert name,
 * so name each one after the property it states and keep it on its own line.
 */
#define XHCI_C_ASSERT(name, cond) \
    typedef char xhci_assert_##name[(cond) ? 1 : -1]

/*
 * The byte offset of a member within a structure.
 *
 * Spelled here rather than taken from a kit's `FIELD_OFFSET` or from
 * `<stddef.h>`'s `offsetof`, so that every build has the same vocabulary.
 *
 * Used where an offset travels on the wire, so that the snapshot reader can
 * find a structure in a raw extension dump with no offset table: the snapshot
 * header's `RingOffset` and its HCD region's offsets, and the layout
 * assertions beside them (xhci_snap.c). Deriving each from the struct is what
 * keeps it from becoming a second copy of the layout that drifts.
 */
#define XHCI_FIELD_OFFSET(type, member) \
    ((ULONG)(ULONG_PTR)&(((type *)0)->member))

#endif /* XHCI_TYPES_H */
