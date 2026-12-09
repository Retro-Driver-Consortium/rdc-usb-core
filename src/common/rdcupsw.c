/*
 * Intel port switchover on one caller-owned PCI function (record 0106).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcupsw.h"

#define PSW_VENDOR_DEVICE  0x00UL
#define PSW_CLASS          0x08UL
#define PSW_SUBSYSTEM      0x2CUL

/* Local register definitions in xhci_psw.h. */
#define PSW_USB3_MASK      0xDCUL
#define PSW_USB2_MASK      0xD4UL
#define PSW_USB3_ROUTE     0xD8UL
#define PSW_USB2_ROUTE     0xD0UL
#define PSW_USB3_PENDING       1UL
#define PSW_USB2_PENDING       2UL
#define PSW_ALL_ONES  0xFFFFFFFFUL

RDCU_BOOL RdcuPswEligible(const RDCU_PSW_ID *id)
{
    if (id == RDCU_NULL || id->Class != RDCU_PCI_CLASS_XHCI ||
        (id->VendorDevice & 0xFFFFUL) != 0x8086UL ||
        id->Subsystem == PSW_ALL_ONES || id->Subsystem == 0x90A8104DUL) {
        return RDCU_FALSE;
    }
    switch (id->VendorDevice >> 16) {
    case 0x1E31:
    case 0x8C31:
    case 0x9C31:
    case 0x8CB1:
    case 0x9CB1:
    case 0x8D31:
        return RDCU_TRUE;
    }
    return RDCU_FALSE;
}

/* All internal helpers run in the caller's serialized work context. */
static RDCU_STATUS pswResult(RDCU_U32 *reason, RDCU_U32 why, RDCU_STATUS status)
{
    if (reason != RDCU_NULL) {
        *reason = why;
    }
    return status;
}

static RDCU_BOOL pswValid(const RDCU_PSW_IO *io, const RDCU_PSW_STATE *state)
{
    return io != RDCU_NULL && io->Read != RDCU_NULL &&
           io->Write != RDCU_NULL && state != RDCU_NULL;
}

static RDCU_STATUS pswReadFull(const RDCU_PSW_IO *io, RDCU_U32 offset,
                               RDCU_U32 *value)
{
    RDCU_STATUS status;
    RDCU_U32 moved;

    moved = 0;
    *value = PSW_ALL_ONES;
    status = io->Read(io->Context, offset, value, &moved);
    if (status == RDCU_E_GONE) {
        return status;
    }
    if (status != RDCU_OK || moved != 4) {
        return RDCU_E_IO;
    }
    if (offset == PSW_VENDOR_DEVICE && *value == PSW_ALL_ONES) {
        return RDCU_E_GONE;
    }
    return RDCU_OK;
}

static RDCU_STATUS pswRead(const RDCU_PSW_IO *io, RDCU_U32 offset,
                           RDCU_U32 *value)
{
    RDCU_STATUS status;

    status = pswReadFull(io, offset, value);
    return status == RDCU_OK && *value == PSW_ALL_ONES ? RDCU_E_IO : status;
}

static RDCU_STATUS pswReadId(const RDCU_PSW_IO *io, RDCU_PSW_ID *id)
{
    RDCU_STATUS status;

    status = pswRead(io, PSW_VENDOR_DEVICE, &id->VendorDevice);
    if (status == RDCU_OK) {
        status = pswRead(io, PSW_CLASS, &id->Class);
    }
    if (status == RDCU_OK) {
        id->Class >>= 8;
        status = pswRead(io, PSW_SUBSYSTEM, &id->Subsystem);
    }
    return status;
}

static RDCU_STATUS pswConfirm(const RDCU_PSW_IO *io, const RDCU_PSW_ID *id)
{
    RDCU_PSW_ID live;
    RDCU_STATUS status;

    status = pswReadId(io, &live);
    if (status == RDCU_OK &&
        (id->VendorDevice != live.VendorDevice || id->Class != live.Class ||
         id->Subsystem != live.Subsystem)) {
        return RDCU_E_IO;
    }
    return status;
}

static RDCU_STATUS pswWrite(const RDCU_PSW_IO *io, RDCU_U32 offset,
                            RDCU_U32 wanted)
{
    RDCU_STATUS status;
    RDCU_U32 moved, live;
    RDCU_BOOL accepted;

    moved = 0;
    status = io->Write(io->Context, offset, wanted, &moved);
    if (status == RDCU_E_GONE) {
        return status;
    }
    accepted = (status == RDCU_OK && moved == 4) ||
               (status == RDCU_E_PCI_UNCOUNTED && moved == 0);
    status = pswReadFull(io, offset, &live);
    if (status == RDCU_OK && (!accepted || live != wanted)) {
        return RDCU_E_IO;
    }
    return status;
}

static RDCU_STATUS pswMasks(const RDCU_PSW_IO *io, RDCU_U32 *usb3,
                            RDCU_U32 *usb2)
{
    RDCU_STATUS status;

    status = pswRead(io, PSW_USB3_MASK, usb3);
    if (status == RDCU_OK) {
        status = pswRead(io, PSW_USB2_MASK, usb2);
    }
    return status;
}

static RDCU_STATUS pswRoutes(const RDCU_PSW_IO *io, RDCU_U32 *usb3,
                             RDCU_U32 *usb2)
{
    RDCU_STATUS status;

    status = pswRead(io, PSW_USB3_ROUTE, usb3);
    if (status == RDCU_OK) {
        status = pswRead(io, PSW_USB2_ROUTE, usb2);
    }
    return status;
}

static RDCU_STATUS pswGone(RDCU_PSW_STATE *state, RDCU_U32 *reason)
{
    state->Pending = 0;
    state->Active = RDCU_FALSE;
    return pswResult(reason, RDCU_PSW_GONE, RDCU_E_GONE);
}

static RDCU_STATUS pswRestoreReg(const RDCU_PSW_IO *io, RDCU_PSW_STATE *state,
                                 RDCU_U32 offset, RDCU_U32 mask,
                                 RDCU_U32 saved, RDCU_U32 bit)
{
    RDCU_STATUS status;
    RDCU_U32 live, wanted;

    if (!(state->Pending & bit)) {
        return RDCU_OK;
    }
    status = pswConfirm(io, &state->Id);
    if (status != RDCU_OK) {
        return status;
    }
    status = pswReadFull(io, offset, &live);
    if (status != RDCU_OK) {
        return status;
    }
    wanted = (live & ~mask) | (saved & mask);
    /* The live read can race replacement, even when no write is needed
     * to discharge this register. */
    status = pswConfirm(io, &state->Id);
    if (status == RDCU_OK && live != wanted) {
        status = pswWrite(io, offset, wanted);
    }
    if (status == RDCU_OK) {
        state->Pending &= ~bit;
    }
    return status;
}

/* Internal rollback uses the halt proof already required by Apply. */
static RDCU_STATUS pswRestore(const RDCU_PSW_IO *io, RDCU_PSW_STATE *state,
                              RDCU_U32 *reason)
{
    RDCU_STATUS status;

    status = pswRestoreReg(io, state, PSW_USB3_ROUTE, state->Usb3Mask,
                           state->Usb3Saved, PSW_USB3_PENDING);
    if (status != RDCU_E_GONE) {
        status = pswRestoreReg(io, state, PSW_USB2_ROUTE, state->Usb2Mask,
                               state->Usb2Saved, PSW_USB2_PENDING);
    }
    if (status == RDCU_E_GONE) {
        return pswGone(state, reason);
    }
    if (state->Pending) {
        return pswResult(reason, RDCU_PSW_RESTORE, RDCU_E_IO);
    }
    state->Active = RDCU_FALSE;
    return pswResult(reason, RDCU_PSW_MATCHED, RDCU_OK);
}

static RDCU_STATUS pswRouteReg(const RDCU_PSW_IO *io, RDCU_PSW_STATE *state,
                               RDCU_U32 offset, RDCU_U32 live, RDCU_U32 mask,
                               RDCU_U32 bit, RDCU_BOOL *dispatched)
{
    RDCU_STATUS status;
    RDCU_U32 wanted;

    wanted = live | mask;
    if (wanted == live && !*dispatched) {
        return RDCU_OK;
    }
    status = pswConfirm(io, &state->Id);
    if (status != RDCU_OK || wanted == live) {
        return status;
    }
    /* Even a failed transport can have delivered the write. */
    *dispatched = RDCU_TRUE;
    state->Pending |= bit;
    return pswWrite(io, offset, wanted);
}

static RDCU_STATUS pswRoute(const RDCU_PSW_IO *io, RDCU_PSW_STATE *state,
                            RDCU_U32 usb3, RDCU_U32 usb2, RDCU_BOOL *dispatched)
{
    RDCU_STATUS status;

    status = pswRouteReg(io, state, PSW_USB3_ROUTE, usb3, state->Usb3Mask,
                         PSW_USB3_PENDING, dispatched);
    if (status == RDCU_OK) {
        status = pswRouteReg(io, state, PSW_USB2_ROUTE, usb2, state->Usb2Mask,
                             PSW_USB2_PENDING, dispatched);
    }
    return status;
}

RDCU_STATUS RdcuPswApply(const RDCU_PSW_IO *io, RDCU_PSW_STATE *state,
                         RDCU_U32 *reason)
{
    RDCU_STATUS status;
    RDCU_BOOL dispatched;

    if (!pswValid(io, state)) {
        return pswResult(reason, RDCU_PSW_ARGUMENT, RDCU_E_PARAM);
    }
    if (state->Active || state->Pending) {
        return pswResult(reason, RDCU_PSW_BUSY, RDCU_E_FAILED);
    }
    status = pswReadId(io, &state->Id);
    if (status == RDCU_E_GONE) {
        return pswGone(state, reason);
    }
    if (status != RDCU_OK) {
        return pswResult(reason, RDCU_PSW_PREFLIGHT, RDCU_OK);
    }
    if (!RdcuPswEligible(&state->Id)) {
        return pswResult(reason, RDCU_PSW_INELIGIBLE, RDCU_OK);
    }
    status = pswMasks(io, &state->Usb3Mask, &state->Usb2Mask);
    if (status == RDCU_OK) {
        status = pswRoutes(io, &state->Usb3Saved, &state->Usb2Saved);
    }
    if (status == RDCU_E_GONE) {
        return pswGone(state, reason);
    }
    if (status != RDCU_OK) {
        return pswResult(reason, RDCU_PSW_PREFLIGHT, RDCU_OK);
    }

    dispatched = RDCU_FALSE;
    status = pswRoute(io, state, state->Usb3Saved, state->Usb2Saved, &dispatched);
    if (status == RDCU_OK) {
        state->Active = RDCU_TRUE;
        return pswResult(reason, dispatched ? RDCU_PSW_CHANGED : RDCU_PSW_MATCHED,
                         RDCU_OK);
    }
    if (status == RDCU_E_GONE) {
        return pswGone(state, reason);
    }
    if (!dispatched) {
        return pswResult(reason, RDCU_PSW_IDENTITY, RDCU_OK);
    }
    status = pswRestore(io, state, reason);
    if (status == RDCU_E_GONE) {
        return status;
    }
    if (status != RDCU_OK) {
        return RDCU_E_FAILED;
    }
    return pswResult(reason, RDCU_PSW_MUTATION, RDCU_E_IO);
}

RDCU_STATUS RdcuPswReapply(const RDCU_PSW_IO *io, RDCU_PSW_STATE *state,
                           RDCU_U32 *reason)
{
    RDCU_STATUS status;
    RDCU_U32 mask3, mask2, usb3, usb2;
    RDCU_BOOL dispatched;

    if (!pswValid(io, state)) {
        return pswResult(reason, RDCU_PSW_ARGUMENT, RDCU_E_PARAM);
    }
    if (!state->Active) {
        if (state->Pending) {
            return pswResult(reason, RDCU_PSW_BUSY, RDCU_E_FAILED);
        }
        return pswResult(reason, RDCU_PSW_INACTIVE, RDCU_OK);
    }
    status = pswConfirm(io, &state->Id);
    if (status != RDCU_OK) {
        if (status == RDCU_E_GONE) {
            return pswGone(state, reason);
        }
        return pswResult(reason, RDCU_PSW_IDENTITY, status);
    }
    status = pswMasks(io, &mask3, &mask2);
    if (status == RDCU_OK &&
        (mask3 != state->Usb3Mask || mask2 != state->Usb2Mask)) {
        return pswResult(reason, RDCU_PSW_MASK_CHANGED, RDCU_E_IO);
    }
    if (status == RDCU_OK) {
        status = pswRoutes(io, &usb3, &usb2);
    }
    if (status == RDCU_E_GONE) {
        return pswGone(state, reason);
    }
    if (status != RDCU_OK) {
        return pswResult(reason, RDCU_PSW_PREFLIGHT, status);
    }
    dispatched = RDCU_FALSE;
    status = pswRoute(io, state, usb3, usb2, &dispatched);
    if (status == RDCU_E_GONE) {
        return pswGone(state, reason);
    }
    if (status != RDCU_OK) {
        return pswResult(reason, dispatched ? RDCU_PSW_MUTATION :
                                               RDCU_PSW_IDENTITY, status);
    }
    return pswResult(reason, dispatched ? RDCU_PSW_CHANGED : RDCU_PSW_MATCHED,
                     RDCU_OK);
}

RDCU_STATUS RdcuPswRestore(const RDCU_PSW_IO *io, RDCU_PSW_STATE *state,
                           RDCU_U32 *reason)
{
    if (!pswValid(io, state)) {
        return pswResult(reason, RDCU_PSW_ARGUMENT, RDCU_E_PARAM);
    }
    if (state->Pending && io->HaltedOrFenced != RDCU_TRUE) {
        return pswResult(reason, RDCU_PSW_UNSAFE, RDCU_E_FAILED);
    }
    return pswRestore(io, state, reason);
}
