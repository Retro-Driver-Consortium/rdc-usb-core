/*
 * contract_ntkit.c - a compile-only check of the host contract's first form
 * (src/include/rdcuhost.h) as an NT or WDM host file includes it: the kit's
 * ntddk.h first, then the shared layer's usbnt.h (record 0008; on the
 * contract alone since record 0056, step 11), then rdcuhost.h, rdcutbt.h and rdcustream.h, with no clash of types or names; and an
 * NT host's event wrapper and lock token asserted to fit the contract's
 * storage. It compiles or it does not; nothing is linked or run.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <ntddk.h>
#include "usbnt.h"
#include "rdcuhost.h"
#include "rdcutbt.h"
#include "rdcustream.h"

/* An NT host's view of RDCU_EVENT's storage: a KEVENT and a Signaled word,
   as the interim seam's NT host kept for OS_EVENT. */
typedef struct _NT_RDCU_EVENT {
    KEVENT          Event;
    volatile LONG   Signaled;
} NT_RDCU_EVENT;

typedef struct _NT_RDCU_EVENT_PROBE {
    char            c;
    NT_RDCU_EVENT   t;
} NT_RDCU_EVENT_PROBE;

typedef struct _RDCU_EVENT_PROBE {
    char            c;
    RDCU_EVENT      t;
} RDCU_EVENT_PROBE;

RDCU_C_ASSERT(NtEventFits, sizeof(NT_RDCU_EVENT) <= sizeof(RDCU_EVENT));
RDCU_C_ASSERT(NtEventAlignFits,
              FIELD_OFFSET(NT_RDCU_EVENT_PROBE, t) <= FIELD_OFFSET(RDCU_EVENT_PROBE, t));

/* The lock token carries the KIRQL KeAcquireSpinLock returns. */
RDCU_C_ASSERT(NtTokenHoldsKirql, sizeof(RDCU_TOKEN) >= sizeof(KIRQL));

/* The contract's widths are the kit's. */
RDCU_C_ASSERT(U32IsUlong, sizeof(RDCU_U32) == sizeof(ULONG));
RDCU_C_ASSERT(UptrIsPointer, sizeof(RDCU_UPTR) == sizeof(PVOID));

/* The shared layer's statuses (usbnt.h) and the contract's keep the same
   values where they name the same thing. */
RDCU_C_ASSERT(StallSame, RDCU_E_STALL == USB_ERR_STALL);
RDCU_C_ASSERT(NoMemSame, RDCU_E_NOMEM == USB_ERR_NOMEM);
RDCU_C_ASSERT(BusySame, RDCU_E_BUSY == USB_ERR_BUSY);

/* The NT host's opt-in is part of the shared 0.41 contract. */
RDCU_C_ASSERT(NtIntxOwned, RDCU_CAP_INTX_OWNED == 0x00000020UL);

RDCU_TOKEN NtKitLockProbe(PKSPIN_LOCK lock)
{
    KIRQL irql;

    KeAcquireSpinLock(lock, &irql);
    return (RDCU_TOKEN)irql;
}
