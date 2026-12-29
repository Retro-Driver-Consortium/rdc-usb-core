/*
 * rdcucore.h - the table of a core's entries and the head of the handles a
 * core gives out, private to the front in src/common and to the cores
 * (host contract 0.10, the device layer's members 0.11, the log's part
 * 0.15, the isochronous slice's 0.16, the one-transfer cancel's 0.18, the
 * configuration's selection 0.23;
 * design record 0057, sections 4 and 5, questions 555 and 556; record
 * 0056, question 487; record 0060, section 3; record 0063, section 4.5;
 * record 0065, question 1357; record 0071, question 1449). A host includes rdcuhost.h alone: it names
 * the cores' tables (RdcuCoreUhci and the others) in the RdcuCoreList it
 * defines and reads neither a table nor a head. The front,
 * src/common/rdcufront.c (record 0056's step 5a), reads the tables; no
 * core fills one yet.
 *
 * C89, ASCII. Includes rdcuhost.h and nothing else.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUCORE_H
#define RDCUCORE_H

#include "rdcuhost.h"

/* One core's entries. Each member has the form, the context and the
   answers of the entry of rdcuhost.h it is named after (the entry less its
   prefix Rdcu); the front calls it for that entry. Version is the
   RDCU_CONTRACT_VERSION the core was built for, and the front takes a
   table whose Version is not its own as no table; Class is the
   RDCU_PCI_CLASS_* the core serves. A table is const, defined once by its
   core, and never written. No member is RDCU_NULL except PipeOpen,
   PipeClose, DevSelectAlt, PipeReset and DevReset (0.11), and CtlFrame
   and PipeIsoInfo (0.16, below), which a core
   that has no such entry yet leaves RDCU_NULL, the front then answering
   RDCU_E_NOT_SUPPLIED with nothing done (record 0057, sections 5 and 6;
   question 1118), and XferCancelOne (0.18, below), which the front then
   answers RDCU_FALSE with nothing done, and DevSelectConfig (0.23, below),
   answered RDCU_E_NOT_SUPPLIED, and CtlBiosRecord (0.25, below),
   answered RDCU_E_NOT_SUPPLIED, and CtlDmaNeed (0.43, below), answered
   with the class's worst case. */
typedef struct RdcuLogPart RDCU_LOG_PART;

struct RdcuCore {
    RDCU_U32    Version;
    RDCU_U32    Class;

    /* A controller's entries */
    RDCU_STATUS (*CtlCreate)(RDCU_HOST *host, const RDCU_PCI_ID *id,
                             RDCU_CTL **ctl);
    RDCU_STATUS (*CtlStart)(RDCU_CTL *ctl, const RDCU_START *start,
                            RDCU_STARTED *started);
    RDCU_BOOL   (*CtlInterrupt)(RDCU_CTL *ctl);
    RDCU_STATUS (*CtlDelivery)(RDCU_CTL *ctl, RDCU_U32 mode);
    void        (*CtlDeferred)(RDCU_CTL *ctl);
    RDCU_U32    (*CtlWork)(RDCU_CTL *ctl, RDCU_U32 *not_before);
    RDCU_STATUS (*CtlSuspend)(RDCU_CTL *ctl);
    RDCU_STATUS (*CtlResume)(RDCU_CTL *ctl);
    RDCU_BOOL   (*CtlStop)(RDCU_CTL *ctl, RDCU_BOOL gone);
    RDCU_BOOL   (*CtlHalt)(RDCU_CTL *ctl);
    void        (*CtlClose)(RDCU_CTL *ctl);
    void        (*CtlRelease)(RDCU_CTL *ctl);
    RDCU_STATUS (*CtlBiosReturn)(RDCU_CTL *ctl, RDCU_U32 *outcome);
    void        (*CtlDestroy)(RDCU_CTL *ctl);
    RDCU_BOOL   (*CtlShutdown)(RDCU_CTL *ctl);
    RDCU_STATUS (*CtlSnapshot)(RDCU_CTL *ctl, void *buffer, RDCU_SIZE max,
                               RDCU_SIZE *bytes);

    /* A pipe's */
    RDCU_STATUS (*XferSubmit)(RDCU_PIPE *pipe, RDCU_XFER *xfer);
    RDCU_U32    (*XferCancelRequest)(RDCU_PIPE *pipe);
    RDCU_STATUS (*XferCancel)(RDCU_PIPE *pipe);
    RDCU_STATUS (*PipeClose)(RDCU_PIPE *pipe);
    RDCU_STATUS (*PipeReset)(RDCU_PIPE *pipe);

    /* A device's */
    RDCU_U32    (*DevControl)(RDCU_DEV *dev, const RDCU_U8 *setup,
                              RDCU_U32 length, RDCU_U32 policy,
                              RDCU_U32 *bytes);
    RDCU_U32    (*DevControlData)(RDCU_DEV *dev, void *buffer, RDCU_U32 max);
    RDCU_STATUS (*DevInfo)(RDCU_DEV *dev, RDCU_DEV_INFO *info);
    RDCU_PIPE  *(*DevPipe0)(RDCU_DEV *dev);
    RDCU_STATUS (*PipeOpen)(RDCU_DEV *dev, const RDCU_U8 *endpoint,
                            RDCU_PIPE **pipe);
    RDCU_STATUS (*DevSelectAlt)(RDCU_DEV *dev, RDCU_U32 interface_number,
                                RDCU_U32 alternate);
    RDCU_STATUS (*DevReset)(RDCU_DEV *dev, RDCU_U32 kind);

    /* The log's part (0.15; design record 0060, section 3, question
       1177): LogEntries, the directory entries the part writes for one
       controller, 0 for a core with no part, whose two functions are then
       RDCU_NULL; a table written before these members, with fewer
       initializers, has them so (C89 zeroes the members an initializer
       leaves out). LogPart writes one controller's entries and sections
       (RDCU_LOG_PART below), in the context of RdcuLogExport, taking that
       controller's lock and no other. LogClear clears its notes, in the
       context of RdcuLogClear; for a core with a part but no notes,
       RDCU_NULL, or one that clears nothing and counts the clear (the
       UHCI, OHCI and EHCI cores; 0.24, record 0072, section 4). Only the
       xHCI core's part (Class RDCU_PCI_CLASS_XHCI, LogEntries not 0)
       serves notes a cursor may name. Read by src/common/usblogx.c's
       contract build alone. */
    RDCU_U32    LogEntries;
    RDCU_STATUS (*LogPart)(RDCU_CTL *ctl, RDCU_LOG_PART *part);
    RDCU_STATUS (*LogClear)(RDCU_CTL *ctl);

    /* The isochronous slice (0.16; design record 0063, section 4.5,
       question 1319): RDCU_NULL in a core until its own step of that
       record, the front then answering RDCU_E_NOT_SUPPLIED with nothing
       done; a table written before these members, with fewer
       initializers, has them so (C89 zeroes the members an initializer
       leaves out). */
    RDCU_STATUS (*CtlFrame)(RDCU_CTL *ctl, RDCU_FRAME *now);
    RDCU_STATUS (*PipeIsoInfo)(RDCU_PIPE *pipe, RDCU_ISO_INFO *info);

    /* The one-transfer cancel (0.18; design record 0065, question 1357):
       every core of this repository fills it; a table written before this
       member, with fewer initializers, has it RDCU_NULL (C89 zeroes the
       members an initializer leaves out), the front then answering
       RDCU_FALSE. */
    RDCU_BOOL   (*XferCancelOne)(RDCU_PIPE *pipe, RDCU_XFER *xfer);

    /* The configuration's selection (0.23; design record 0071, question
       1449): RDCU_NULL in a core that does not offer it, the front then
       answering RDCU_E_NOT_SUPPLIED with nothing done; a table written
       before this member, with fewer initializers, has it so (C89 zeroes
       the members an initializer leaves out). The shared layer's cores
       give it since record 0071, section 10, their devices still
       configured at enumeration. */
    RDCU_STATUS (*DevSelectConfig)(RDCU_DEV *dev, const RDCU_U8 *config,
                                   RDCU_U32 length, const RDCU_U8 *select,
                                   RDCU_U32 count);

    /* The firmware's record (0.25; design record 0073, section 3):
       RDCU_NULL in a core that does not offer it, the front then
       answering RDCU_E_NOT_SUPPLIED with nothing written; a table written
       before this member, with fewer initializers, has it so (C89 zeroes
       the members an initializer leaves out). Every core of this
       repository gives it. */
    RDCU_STATUS (*CtlBiosRecord)(RDCU_CTL *ctl, RDCU_BIOS_RECORD *out);

    /* Optional DMA sizing query (record 0116). The front gives the class
       worst case when the table leaves this member out. */
    RDCU_STATUS (*CtlDmaNeed)(RDCU_CTL *ctl, RDCU_DMA_NEED *need);

    /* Bulk streams (0.49; record 0123): RDCU_NULL in a core without them,
       the front then answering RDCU_E_NOT_SUPPLIED with nothing done (a
       table written before these members has them so). */
    RDCU_STATUS (*StreamsQuery)(RDCU_PIPE *pipe, RDCU_U32 *count,
                                RDCU_U32 *answer);
    RDCU_STATUS (*StreamsOpen)(RDCU_PIPE *pipe, RDCU_U32 count,
                               RDCU_U32 declaration, RDCU_PIPE **streams,
                               RDCU_U32 *answer);
    RDCU_STATUS (*StreamsClose)(RDCU_PIPE *pipe);
};

/* One controller's ask and answer of the export (design record 0060,
   section 3): private to the front, the export and the cores. In: Mode
   (RDCU_LOG_*); Instance, the host's index of the controller; HasCursor,
   CurEpoch and CurNext, its notes' cursor when the ask gives one; Image,
   the caller's buffer, RDCU_NULL for an ask with no room (the header-only
   answer), when the part writes nothing and answers Needed alone; Max, the
   bytes of Image; EntryAt, the offset of the controller's first directory
   entry; At, the offset where its first section goes, 4-aligned. Out: End,
   the offset past its last section written (padding included; At when it
   wrote none); Needed, the bytes its sections take whole, padding
   included; Cut, nonzero when a section of it was shortened or left out
   for Max. A part writes nothing at or past Max, and writes its LogEntries
   entries whatever room its sections find. */
struct RdcuLogPart {
    RDCU_U32        Mode;
    RDCU_U32        Instance;
    RDCU_U32        HasCursor;
    RDCU_U32        CurEpoch;
    RDCU_U32        CurNext;
    unsigned char  *Image;
    RDCU_U32        Max;
    RDCU_U32        EntryAt;
    RDCU_U32        At;
    RDCU_U32        End;
    RDCU_U32        Needed;
    RDCU_U32        Cut;
};

/* The heads (rdcuhost.h, the handles; question 555). A core's state for a
   controller begins with an RDCU_CTL_HEAD, whose Core is the core's own
   table, set by its CtlCreate before the state is given out and not
   changed until CtlDestroy; the RDCU_CTL pointer the core gives out is the
   address of that head. A device's and a pipe's records begin with an
   RDCU_OBJ_HEAD, whose Ctl is their controller's RDCU_CTL, set before the
   record is given out and not changed while it is. For the shared layer's
   cores the heads are the first members of USB_HC, USB_DEV and USB_PIPE
   in the contract build alone (record 0056, section 3); for the xHCI
   core, of XHCI_CORE and its device and pipe records (record 0057,
   section 6). Read in any context: a head does not change while its
   handle is valid. */
typedef struct RdcuCtlHead {
    const RDCU_CORE    *Core;
} RDCU_CTL_HEAD;

typedef struct RdcuObjHead {
    RDCU_CTL           *Ctl;
} RDCU_OBJ_HEAD;

#define RDCU_CTL_CORE(ctl) \
    (((const RDCU_CTL_HEAD *)(const void *)(ctl))->Core)
#define RDCU_DEV_CTL(dev) \
    (((const RDCU_OBJ_HEAD *)(const void *)(dev))->Ctl)
#define RDCU_PIPE_CTL(pipe) \
    (((const RDCU_OBJ_HEAD *)(const void *)(pipe))->Ctl)

#endif /* RDCUCORE_H */
