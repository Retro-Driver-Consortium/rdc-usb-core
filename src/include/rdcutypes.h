/*
 * rdcutypes.h - the base types of rdc-usb-core's cores and of the class
 * cores that embed beside them: the NT-named scalar and pointer types and
 * TRUE, FALSE, NULL and VOID, and nothing else (design record 0026); the
 * wide character WCHAR and its constant pointer PCWSTR, which the USB4
 * connection manager's files take (design record 0051, section 4.1). No
 * operating system header, no controller object, no host service: a class
 * core includes this file alone; usbhsvc.h includes it for the shared
 * layer's types (the interim seam's usbos.h did, until record 0056, step
 * 11).
 *
 * A host file that includes its kit's ntdef.h (through ntddk.h) before this
 * file keeps the kit's types, which are the same names of the same widths;
 * C89 does not allow a typedef twice. Every kit read defines _NTDEF_ in
 * ntdef.h. A kit header included after this file is not provided for.
 *
 * BOOLEAN is one byte, as the kits have it. It is not the contract's
 * RDCU_BOOL (rdcuhost.h), a 32-bit value; the two are not interchangeable.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUTYPES_H
#define RDCUTYPES_H

#if !defined(_NTDEF_)

typedef unsigned char   UCHAR;
typedef unsigned short  USHORT;
typedef unsigned long   ULONG;
typedef char            CHAR;
typedef short           SHORT;
typedef long            LONG;
typedef unsigned char   BOOLEAN;
typedef void           *PVOID;
typedef unsigned char  *PUCHAR;
typedef unsigned long  *PULONG;
typedef unsigned short  WCHAR;
typedef const WCHAR    *PCWSTR;
/* WCHAR's width where this header defines it. A kit's WCHAR is the kit's,
   two bytes on every kit read, and is not asserted below, so that a unit
   that includes its kit header first meets no name new to it (design
   record 0051, question 401). The form of RDCU_TYPES_ASSERT, below. */
typedef char rdcu_types_WcharIs16[(sizeof(WCHAR) == 2) ? 1 : -1];

#ifndef VOID
#define VOID void
#endif

#ifndef TRUE
#define TRUE  1
#define FALSE 0
#endif
#ifndef NULL
#define NULL  ((void *)0)
#endif

#endif /* !_NTDEF_ */

/* The widths, whichever header defined the types: long is 32 bits on the
   four toolchains (amd64 Windows is LLP64), so an LP64 build stops here.
   A negative array size stops the compile. */
#define RDCU_TYPES_ASSERT(name, cond)   typedef char rdcu_types_##name[(cond) ? 1 : -1]

RDCU_TYPES_ASSERT(UcharIs8, sizeof(UCHAR) == 1);
RDCU_TYPES_ASSERT(UshortIs16, sizeof(USHORT) == 2);
RDCU_TYPES_ASSERT(UlongIs32, sizeof(ULONG) == 4);
RDCU_TYPES_ASSERT(CharIs8, sizeof(CHAR) == 1);
RDCU_TYPES_ASSERT(ShortIs16, sizeof(SHORT) == 2);
RDCU_TYPES_ASSERT(LongIs32, sizeof(LONG) == 4);
RDCU_TYPES_ASSERT(BooleanIs8, sizeof(BOOLEAN) == 1);
RDCU_TYPES_ASSERT(PucharIsPointerWide, sizeof(PUCHAR) == sizeof(PVOID));
RDCU_TYPES_ASSERT(PulongIsPointerWide, sizeof(PULONG) == sizeof(PVOID));
#if defined(_WIN64)
RDCU_TYPES_ASSERT(PvoidIs64, sizeof(PVOID) == 8);
#else
RDCU_TYPES_ASSERT(PvoidIs32, sizeof(PVOID) == 4);
#endif

#endif /* RDCUTYPES_H */
