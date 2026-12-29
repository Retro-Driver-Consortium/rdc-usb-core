/*
 * rdcufront.c - the front of several cores (design record 0056, section
 * 6.1, G-b, question 487, its step 5; record 0057, sections 4 and 5): the
 * one definition of each entry of the host contract (src/include/rdcuhost.h)
 * given a controller, a device or a pipe, which calls the member of that
 * entry in the table of the core that made the handle (src/include/
 * rdcucore.h), and RdcuCtlCreate, which chooses the core by the
 * controller's class among the tables the image lists in RdcuCoreList.
 * RdcuCoreVersion is defined here too. The log's entries are
 * src/common/usblogx.c's; RdcuCoreHooks comes with the move of the hook
 * sites (rdcuhost.h, the test build's hooks).
 *
 * Until the interim seam's end (record 0056, step 11) the contract build's
 * alone, the seam build an empty unit (record 0056, section 1, "Buildable
 * at a pin"); now its one form.
 *
 * Context and lock: each entry's own, as rdcuhost.h states it; the front
 * adds none, takes no lock, never waits, and reads a handle's head and a
 * const table, which do not change while the handle is valid (rdcucore.h).
 *
 * C89, ASCII.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */


#include "rdcucore.h"

#define CTL_CORE(ctl)   RDCU_CTL_CORE(ctl)
#define DEV_CORE(dev)   RDCU_CTL_CORE(RDCU_DEV_CTL(dev))
#define PIPE_CORE(pipe) RDCU_CTL_CORE(RDCU_PIPE_CTL(pipe))

RDCU_U32 RdcuCoreVersion(void)
{
    return RDCU_CONTRACT_VERSION;
}

/* The first table of the image's list whose Version is this front's and
   whose Class is the identity's; a table of another version is taken as
   no table (rdcucore.h). *ctl is RDCU_NULL on every failure the front
   answers, before any core is asked; a core's create answers for its own. */
RDCU_STATUS RdcuCtlCreate(RDCU_HOST *host, const RDCU_PCI_ID *id,
                          RDCU_CTL **ctl)
{
    const RDCU_CORE *const *t;

    if (ctl == RDCU_NULL)
        return RDCU_E_PARAM;
    *ctl = RDCU_NULL;
    if (id == RDCU_NULL)
        return RDCU_E_PARAM;
    for (t = RdcuCoreList; *t != RDCU_NULL; t++) {
        if ((*t)->Version == RDCU_CONTRACT_VERSION && (*t)->Class == id->Class)
            return (*t)->CtlCreate(host, id, ctl);
    }
    return RDCU_E_NOT_SUPPLIED;
}

/* ---- A controller's ----------------------------------------------- */

/* Work context, no lock, serialized with the controller's lifecycle. */
RDCU_STATUS RdcuCtlDmaNeed(RDCU_CTL *ctl, RDCU_DMA_NEED *need)
{
    const RDCU_CORE *core;

    if (ctl == RDCU_NULL || need == RDCU_NULL)
        return RDCU_E_PARAM;
    core = CTL_CORE(ctl);
    if (core->CtlDmaNeed != RDCU_NULL)
        return core->CtlDmaNeed(ctl, need);

    need->Exact = RDCU_FALSE;
    if (core->Class == RDCU_PCI_CLASS_XHCI) {
        /* Up to 16 MiB of staging slabs, two 1,152-page allowances for
           the common run and boundary loss (including 1,023 scratchpad
           pages), and 256 pages for the control slab and other runs. */
        need->Base = 4096 + 2 * 1152 + 256;
        need->PerDevice = 64;
        need->PerBulkPipe = 64;
        need->PerIntPipe = 64;
        need->Align = 0x10000UL;  /* the enumeration configuration run */
        need->Boundary = 0x80000000UL;
        need->Margin = 128;
    } else {
        /* The shared-layer cores allocate the frame/schedule page and
           descriptor pages in page runs. Allow 64 runs at start. */
        need->Base = 64;
        /* A long configuration read may need a 64 KiB bounce run
           with its own 64 KiB alignment and boundary. */
        need->PerDevice = 40;
        need->PerBulkPipe = 8;
        need->PerIntPipe = 8;
        need->Align = 0x10000UL;
        need->Boundary = 0x10000UL;
        need->Margin = 16;
    }
    return RDCU_OK;
}

RDCU_STATUS RdcuCtlStart(RDCU_CTL *ctl, const RDCU_START *start,
                         RDCU_STARTED *started)
{
    return CTL_CORE(ctl)->CtlStart(ctl, start, started);
}

RDCU_BOOL RdcuCtlInterrupt(RDCU_CTL *ctl)
{
    return CTL_CORE(ctl)->CtlInterrupt(ctl);
}

RDCU_STATUS RdcuCtlDelivery(RDCU_CTL *ctl, RDCU_U32 mode)
{
    return CTL_CORE(ctl)->CtlDelivery(ctl, mode);
}

void RdcuCtlDeferred(RDCU_CTL *ctl)
{
    CTL_CORE(ctl)->CtlDeferred(ctl);
}

RDCU_U32 RdcuCtlWork(RDCU_CTL *ctl, RDCU_U32 *not_before)
{
    return CTL_CORE(ctl)->CtlWork(ctl, not_before);
}

RDCU_STATUS RdcuCtlSuspend(RDCU_CTL *ctl)
{
    return CTL_CORE(ctl)->CtlSuspend(ctl);
}

RDCU_STATUS RdcuCtlResume(RDCU_CTL *ctl)
{
    return CTL_CORE(ctl)->CtlResume(ctl);
}

RDCU_BOOL RdcuCtlStop(RDCU_CTL *ctl, RDCU_BOOL gone)
{
    return CTL_CORE(ctl)->CtlStop(ctl, gone);
}

RDCU_BOOL RdcuCtlHalt(RDCU_CTL *ctl)
{
    return CTL_CORE(ctl)->CtlHalt(ctl);
}

void RdcuCtlClose(RDCU_CTL *ctl)
{
    CTL_CORE(ctl)->CtlClose(ctl);
}

void RdcuCtlRelease(RDCU_CTL *ctl)
{
    CTL_CORE(ctl)->CtlRelease(ctl);
}

RDCU_STATUS RdcuCtlBiosReturn(RDCU_CTL *ctl, RDCU_U32 *outcome)
{
    return CTL_CORE(ctl)->CtlBiosReturn(ctl, outcome);
}

/* The firmware's record (0.25; record 0073, section 3): a core with no
   such entry answers RDCU_E_NOT_SUPPLIED, nothing written. */
RDCU_STATUS RdcuCtlBiosRecord(RDCU_CTL *ctl, RDCU_BIOS_RECORD *out)
{
    const RDCU_CORE *core = CTL_CORE(ctl);

    if (core->CtlBiosRecord == RDCU_NULL) {
        return RDCU_E_NOT_SUPPLIED;
    }
    return core->CtlBiosRecord(ctl, out);
}

/* The table is read before the core's destroy, which frees the head. */
void RdcuCtlDestroy(RDCU_CTL *ctl)
{
    const RDCU_CORE *core = CTL_CORE(ctl);

    core->CtlDestroy(ctl);
}

RDCU_BOOL RdcuCtlShutdown(RDCU_CTL *ctl)
{
    return CTL_CORE(ctl)->CtlShutdown(ctl);
}

RDCU_STATUS RdcuCtlSnapshot(RDCU_CTL *ctl, void *buffer, RDCU_SIZE max,
                            RDCU_SIZE *bytes)
{
    return CTL_CORE(ctl)->CtlSnapshot(ctl, buffer, max, bytes);
}

RDCU_STATUS RdcuCtlFrame(RDCU_CTL *ctl, RDCU_FRAME *now)
{
    const RDCU_CORE *core = CTL_CORE(ctl);

    if (core->CtlFrame == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->CtlFrame(ctl, now);
}

/* ---- A pipe's ----------------------------------------------------- */

RDCU_STATUS RdcuXferSubmit(RDCU_PIPE *pipe, RDCU_XFER *xfer)
{
    return PIPE_CORE(pipe)->XferSubmit(pipe, xfer);
}

RDCU_U32 RdcuXferCancelRequest(RDCU_PIPE *pipe)
{
    return PIPE_CORE(pipe)->XferCancelRequest(pipe);
}

/* A core whose table leaves the member out marks nothing (0.18). */
RDCU_BOOL RdcuXferCancelOne(RDCU_PIPE *pipe, RDCU_XFER *xfer)
{
    const RDCU_CORE *core = PIPE_CORE(pipe);

    if (core->XferCancelOne == RDCU_NULL)
        return RDCU_FALSE;
    return core->XferCancelOne(pipe, xfer);
}

RDCU_STATUS RdcuXferCancel(RDCU_PIPE *pipe)
{
    return PIPE_CORE(pipe)->XferCancel(pipe);
}

RDCU_STATUS RdcuPipeClose(RDCU_PIPE *pipe)
{
    const RDCU_CORE *core = PIPE_CORE(pipe);

    if (core->PipeClose == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->PipeClose(pipe);
}

RDCU_STATUS RdcuPipeReset(RDCU_PIPE *pipe)
{
    const RDCU_CORE *core = PIPE_CORE(pipe);

    if (core->PipeReset == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->PipeReset(pipe);
}

RDCU_STATUS RdcuPipeStreamsQuery(RDCU_PIPE *pipe, RDCU_U32 *count,
                                 RDCU_U32 *answer)
{
    const RDCU_CORE *core;

    if (pipe == RDCU_NULL)
        return RDCU_E_PARAM;
    core = PIPE_CORE(pipe);
    if (core->StreamsQuery == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->StreamsQuery(pipe, count, answer);
}

RDCU_STATUS RdcuPipeStreamsOpen(RDCU_PIPE *pipe, RDCU_U32 count,
                                RDCU_U32 declaration, RDCU_PIPE **streams,
                                RDCU_U32 *answer)
{
    const RDCU_CORE *core;

    if (pipe == RDCU_NULL)
        return RDCU_E_PARAM;
    core = PIPE_CORE(pipe);
    if (core->StreamsOpen == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->StreamsOpen(pipe, count, declaration, streams, answer);
}

RDCU_STATUS RdcuPipeStreamsClose(RDCU_PIPE *pipe)
{
    const RDCU_CORE *core;

    if (pipe == RDCU_NULL)
        return RDCU_E_PARAM;
    core = PIPE_CORE(pipe);
    if (core->StreamsClose == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->StreamsClose(pipe);
}

RDCU_STATUS RdcuPipeIsoInfo(RDCU_PIPE *pipe, RDCU_ISO_INFO *info)
{
    const RDCU_CORE *core = PIPE_CORE(pipe);

    if (core->PipeIsoInfo == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->PipeIsoInfo(pipe, info);
}

/* ---- A device's --------------------------------------------------- */

RDCU_U32 RdcuDevControl(RDCU_DEV *dev, const RDCU_U8 *setup,
                        RDCU_U32 length, RDCU_U32 policy, RDCU_U32 *bytes)
{
    return DEV_CORE(dev)->DevControl(dev, setup, length, policy, bytes);
}

RDCU_U32 RdcuDevControlData(RDCU_DEV *dev, void *buffer, RDCU_U32 max)
{
    return DEV_CORE(dev)->DevControlData(dev, buffer, max);
}

RDCU_STATUS RdcuDevInfo(RDCU_DEV *dev, RDCU_DEV_INFO *info)
{
    return DEV_CORE(dev)->DevInfo(dev, info);
}

RDCU_PIPE *RdcuDevPipe0(RDCU_DEV *dev)
{
    return DEV_CORE(dev)->DevPipe0(dev);
}

RDCU_STATUS RdcuPipeOpen(RDCU_DEV *dev, const RDCU_U8 *endpoint,
                         RDCU_PIPE **pipe)
{
    const RDCU_CORE *core = DEV_CORE(dev);

    if (core->PipeOpen == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->PipeOpen(dev, endpoint, pipe);
}

RDCU_STATUS RdcuDevSelectAlt(RDCU_DEV *dev, RDCU_U32 interface_number,
                             RDCU_U32 alternate)
{
    const RDCU_CORE *core = DEV_CORE(dev);

    if (core->DevSelectAlt == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->DevSelectAlt(dev, interface_number, alternate);
}

RDCU_STATUS RdcuDevReset(RDCU_DEV *dev, RDCU_U32 kind)
{
    const RDCU_CORE *core = DEV_CORE(dev);

    if (core->DevReset == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->DevReset(dev, kind);
}

RDCU_STATUS RdcuDevSelectConfig(RDCU_DEV *dev, const RDCU_U8 *config,
                                RDCU_U32 length, const RDCU_U8 *select,
                                RDCU_U32 count)
{
    const RDCU_CORE *core = DEV_CORE(dev);

    if (core->DevSelectConfig == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->DevSelectConfig(dev, config, length, select, count);
}

