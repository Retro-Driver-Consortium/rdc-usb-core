/*
 * hsvc_contract.c - a compile-only check of src/include/usbhsvc.h, its one
 * form on the host contract since the interim seam's end (design record
 * 0056, section 3 and step 11): every name of hsvc_use.h on RdcuSvc*.
 * build-usb.ps1 links its object alone and finds every name it leaves
 * unresolved a service of rdcuhost.h, so that a seam service left in it is
 * a failure.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "usbnt.h"

#if !defined(RDCUHOST_H)
#error usbnt.h includes rdcuhost.h, through usbhsvc.h and rdcucore.h
#endif

#include "hsvc_use.h"

ULONG HsUseSink;

/* A level is pointer-wide there, the lock's token (record 0056, section 2). */
OS_ASSERT(HsTokenIsPointerWide, sizeof(OS_IRQL) == sizeof(void *));
