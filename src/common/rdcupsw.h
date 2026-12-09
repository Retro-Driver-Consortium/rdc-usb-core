/*
 * Intel port switchover on one caller-owned PCI function (record 0106).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#ifndef RDCUPSW_H
#define RDCUPSW_H

#include "rdcuhost.h"

typedef struct _RDCU_PSW_IO {
    void *Context;
    RDCU_STATUS (*Read)(void *Context, RDCU_U32 Offset,
                        RDCU_U32 *Value, RDCU_U32 *Moved);
    RDCU_STATUS (*Write)(void *Context, RDCU_U32 Offset,
                         RDCU_U32 Value, RDCU_U32 *Moved);
    RDCU_BOOL HaltedOrFenced;   /* caller's current proof for Restore */
} RDCU_PSW_IO;

typedef struct _RDCU_PSW_ID {
    RDCU_U32 VendorDevice;
    RDCU_U32 Class;
    RDCU_U32 Subsystem;
} RDCU_PSW_ID;

typedef struct _RDCU_PSW_STATE {
    RDCU_PSW_ID Id;
    RDCU_U32 Usb3Mask, Usb3Saved;
    RDCU_U32 Usb2Mask, Usb2Saved;
    RDCU_U32 Pending;          /* one bit per register dispatched */
    RDCU_BOOL Active;          /* baseline valid for this run */
} RDCU_PSW_STATE;

#define RDCU_PSW_MATCHED       0UL
#define RDCU_PSW_CHANGED       1UL
#define RDCU_PSW_INELIGIBLE    2UL
#define RDCU_PSW_PREFLIGHT     3UL
#define RDCU_PSW_BUSY          4UL
#define RDCU_PSW_IDENTITY      5UL
#define RDCU_PSW_MASK_CHANGED  6UL
#define RDCU_PSW_MUTATION      7UL
#define RDCU_PSW_RESTORE       8UL
#define RDCU_PSW_UNSAFE        9UL
#define RDCU_PSW_GONE         10UL
#define RDCU_PSW_INACTIVE     11UL
#define RDCU_PSW_ARGUMENT     12UL

/* Pure predicate, any context. Class is the PCI class DWORD shifted by 8. */
RDCU_BOOL RdcuPswEligible(const RDCU_PSW_ID *Id);

/* All three calls require serialized work, with no contract lock held
 * across callbacks. Callbacks and initially zero state belong to the
 * same owned instance. Reason may be null. Apply requires verified
 * takeover and halt. Reapply requires the controller down before resume.
 * Restore requires the caller's halt/fence assertion for pending work. */
RDCU_STATUS RdcuPswApply(const RDCU_PSW_IO *Io, RDCU_PSW_STATE *State,
                         RDCU_U32 *Reason);
RDCU_STATUS RdcuPswReapply(const RDCU_PSW_IO *Io, RDCU_PSW_STATE *State,
                           RDCU_U32 *Reason);
RDCU_STATUS RdcuPswRestore(const RDCU_PSW_IO *Io, RDCU_PSW_STATE *State,
                           RDCU_U32 *Reason);

#endif
