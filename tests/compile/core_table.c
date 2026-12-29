/*
 * core_table.c - a compile-only check of the cores' side of the front of
 * several cores (src/include/rdcucore.h, host contract 0.10, design record
 * 0057, section 4): a core's table filled with the entries as rdcuhost.h
 * declares them, so that each compiler checks every member's form against
 * its entry's; a controller's state and a device's record each beginning
 * with its head; and the front's reads of the heads, down to a member's
 * call. Nothing is linked or run here; the front itself is
 * src/common/rdcufront.c (record 0056, step 5a), run by
 * tests/host/test_front.c.
 *
 * Built by tests/compile/build-contract.ps1.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcucore.h"

/* A core's state and a record, as the head rule has them. */
typedef struct CheckState {
    RDCU_CTL_HEAD   Head;
    RDCU_U32        Word;
} CHECK_STATE;

typedef struct CheckRec {
    RDCU_OBJ_HEAD   Head;
    RDCU_U32        Word;
} CHECK_REC;

RDCU_C_ASSERT(CtlHeadFirst, RDCU_OFFSET(CHECK_STATE, Head) == 0);
RDCU_C_ASSERT(ObjHeadFirst, RDCU_OFFSET(CHECK_REC, Head) == 0);
RDCU_C_ASSERT(CtlHeadIsOnePointer, sizeof(RDCU_CTL_HEAD) == sizeof(void *));
RDCU_C_ASSERT(ObjHeadIsOnePointer, sizeof(RDCU_OBJ_HEAD) == sizeof(void *));
RDCU_C_ASSERT(TableVersionFirst, RDCU_OFFSET(RDCU_CORE, Version) == 0);
RDCU_C_ASSERT(TableClassSecond, RDCU_OFFSET(RDCU_CORE, Class) == 4);
RDCU_C_ASSERT(TableEntriesAfterWords, RDCU_OFFSET(RDCU_CORE, CtlCreate) == 8);
RDCU_C_ASSERT(TableEntriesCounted,
              RDCU_OFFSET(RDCU_CORE, LogEntries) == 8 + 28 * sizeof(void (*)(void)));
/* the log's part (0.15; design record 0060, section 3): LogEntries, then
   its two functions, after the device layer's */
RDCU_C_ASSERT(TableLogPartAfter,
              RDCU_OFFSET(RDCU_CORE, LogPart) > RDCU_OFFSET(RDCU_CORE, LogEntries));
RDCU_C_ASSERT(TableLogClearAfter,
              RDCU_OFFSET(RDCU_CORE, LogClear) > RDCU_OFFSET(RDCU_CORE, LogPart));
/* the isochronous slice's two (0.16; design record 0063, section 4.5),
   after the log's part */
RDCU_C_ASSERT(TableIsoAfter,
              RDCU_OFFSET(RDCU_CORE, CtlFrame) == RDCU_OFFSET(RDCU_CORE, LogClear) + sizeof(void (*)(void)));
RDCU_C_ASSERT(TableIsoPair,
              RDCU_OFFSET(RDCU_CORE, PipeIsoInfo) > RDCU_OFFSET(RDCU_CORE, CtlFrame));
/* the one-transfer cancel (0.18; design record 0065, question 1357),
   after the isochronous slice */
RDCU_C_ASSERT(TableCancelOneAfter,
              RDCU_OFFSET(RDCU_CORE, XferCancelOne) > RDCU_OFFSET(RDCU_CORE, PipeIsoInfo));
/* the configuration's selection (0.23; design record 0071, question
   1449), after the one-transfer cancel */
RDCU_C_ASSERT(TableSelectConfigAfter,
              RDCU_OFFSET(RDCU_CORE, DevSelectConfig) == RDCU_OFFSET(RDCU_CORE, XferCancelOne) + sizeof(void (*)(void)) &&
              RDCU_OFFSET(RDCU_CORE, CtlBiosRecord) == RDCU_OFFSET(RDCU_CORE, DevSelectConfig) + sizeof(void (*)(void)));

/* The firmware record (0.25; design record 0073). */
RDCU_C_ASSERT(BiosRecordVersion, RDCU_OFFSET(RDCU_BIOS_RECORD, Version) == 0);
RDCU_C_ASSERT(BiosRecordSizeOffset, RDCU_OFFSET(RDCU_BIOS_RECORD, Size) == 4);
RDCU_C_ASSERT(BiosRecordId, RDCU_OFFSET(RDCU_BIOS_RECORD, Id) == 8);
RDCU_C_ASSERT(BiosRecordOwed, RDCU_OFFSET(RDCU_BIOS_RECORD, Owed) == 24);
RDCU_C_ASSERT(BiosRecordOffered, RDCU_OFFSET(RDCU_BIOS_RECORD, Offered) == 28);
RDCU_C_ASSERT(BiosRecordCmdValid, RDCU_OFFSET(RDCU_BIOS_RECORD, CmdValid) == 32);
RDCU_C_ASSERT(BiosRecordPciCmd, RDCU_OFFSET(RDCU_BIOS_RECORD, PciCmd) == 36);
RDCU_C_ASSERT(BiosRecordLegsup, RDCU_OFFSET(RDCU_BIOS_RECORD, Legsup) == 40);
RDCU_C_ASSERT(BiosRecordReserved, RDCU_OFFSET(RDCU_BIOS_RECORD, Reserved) == 44);
RDCU_C_ASSERT(BiosRecordSize, sizeof(RDCU_BIOS_RECORD) == 56);
RDCU_C_ASSERT(StartFirmwareLast, sizeof(RDCU_START) ==
              RDCU_OFFSET(RDCU_START, Firmware) + sizeof(const RDCU_BIOS_RECORD *));
RDCU_C_ASSERT(TableDmaNeedAfter,
              RDCU_OFFSET(RDCU_CORE, CtlDmaNeed) ==
              RDCU_OFFSET(RDCU_CORE, CtlBiosRecord) + sizeof(void (*)(void)));
/* the streams' three (0.49; design record 0123), last */
RDCU_C_ASSERT(TableStreamsAfter,
              RDCU_OFFSET(RDCU_CORE, StreamsQuery) ==
              RDCU_OFFSET(RDCU_CORE, CtlDmaNeed) + sizeof(void (*)(void)));
RDCU_C_ASSERT(TableStreamsLast, sizeof(RDCU_CORE) ==
              RDCU_OFFSET(RDCU_CORE, StreamsClose) + sizeof(void (*)(void)));

RDCU_C_ASSERT(PartModeFirst, RDCU_OFFSET(RDCU_LOG_PART, Mode) == 0);
RDCU_C_ASSERT(LogCoreKinds, RDCU_LOG_CORE_XHCI == 1 && RDCU_LOG_CORE_UHCI == 2 &&
              RDCU_LOG_CORE_OHCI == 3 && RDCU_LOG_CORE_EHCI == 4);
RDCU_C_ASSERT(LogIdentNone, RDCU_LOG_IDENT_NONE == 0xFFFFFFFFUL);
/* the snapshot's image and the kinds of 0.24 (design record 0072) */
RDCU_C_ASSERT(SnapHeader, RDCU_SNAP_MAGIC == 0x4E534452UL && RDCU_SNAP_HEADER_BYTES == 4UL * RDCU_SNAPH_WORDS &&
              RDCU_SNAPH_CLOCK_MS == RDCU_SNAPH_WORDS - 1);
RDCU_C_ASSERT(SnapBodyHead, RDCU_SNAPB_PIPE_WORDS == RDCU_SNAPB_WORDS - 1 && RDCU_SNAPS_IRQ_STALE_MS == RDCU_SNAPS_WORDS - 1 &&
              RDCU_SNAPD_KEPT_IFS == RDCU_SNAPD_WORDS - 1 && RDCU_SNAPP_GATE == RDCU_SNAPP_WORDS - 1 &&
              RDCU_SNAPT_RETRIES == RDCU_SNAPT_WORDS - 1);
RDCU_C_ASSERT(SnapCounters, RDCU_CTLC_PORT_CHANGES == RDCU_CTLC_WORDS - 1 && RDCU_CTLC_WORDS == 17);
RDCU_C_ASSERT(LogKinds024, RDCU_LOG_KIND_CTL_COUNTERS == 8UL && RDCU_LOG_KIND_HOST_STATE == 9UL &&
              RDCU_LOG_KIND_CTL_PORTS == 10UL);

RDCU_STATUS CheckLogPart(RDCU_CTL *ctl, RDCU_LOG_PART *part);
RDCU_STATUS CheckLogClear(RDCU_CTL *ctl);

/* Every member given the entry it is named after: a member whose form
   differs from its entry's stops the compile, warnings being errors. */
const RDCU_CORE CheckTable = {
    RDCU_CONTRACT_VERSION,
    RDCU_PCI_CLASS_EHCI,
    RdcuCtlCreate,
    RdcuCtlStart,
    RdcuCtlInterrupt,
    RdcuCtlDelivery,
    RdcuCtlDeferred,
    RdcuCtlWork,
    RdcuCtlSuspend,
    RdcuCtlResume,
    RdcuCtlStop,
    RdcuCtlHalt,
    RdcuCtlClose,
    RdcuCtlRelease,
    RdcuCtlBiosReturn,
    RdcuCtlDestroy,
    RdcuCtlShutdown,
    RdcuCtlSnapshot,
    RdcuXferSubmit,
    RdcuXferCancelRequest,
    RdcuXferCancel,
    RdcuPipeClose,
    RdcuPipeReset,
    RdcuDevControl,
    RdcuDevControlData,
    RdcuDevInfo,
    RdcuDevPipe0,
    RdcuPipeOpen,
    RdcuDevSelectAlt,
    RdcuDevReset,
    4,
    CheckLogPart,
    CheckLogClear,
    RdcuCtlFrame,
    RdcuPipeIsoInfo,
    RdcuXferCancelOne,
    RdcuDevSelectConfig,
    RdcuCtlBiosRecord,
    RdcuCtlDmaNeed,
    RdcuPipeStreamsQuery,
    RdcuPipeStreamsOpen,
    RdcuPipeStreamsClose
};

/* A table of a core with no device layer's pipes yet (0.11; record 0057,
   section 6): the five members that may be RDCU_NULL left so; and with
   no part of the log's export (0.15), no isochronous slice (0.16), no
   one-transfer cancel (0.18), no configuration's selection (0.23), no
   firmware record (0.25), no DMA need query (0.43) and no streams (0.49). C89 zeroes the
   omitted members. */
const RDCU_CORE CheckTableShort = {
    RDCU_CONTRACT_VERSION,
    RDCU_PCI_CLASS_XHCI,
    RdcuCtlCreate,
    RdcuCtlStart,
    RdcuCtlInterrupt,
    RdcuCtlDelivery,
    RdcuCtlDeferred,
    RdcuCtlWork,
    RdcuCtlSuspend,
    RdcuCtlResume,
    RdcuCtlStop,
    RdcuCtlHalt,
    RdcuCtlClose,
    RdcuCtlRelease,
    RdcuCtlBiosReturn,
    RdcuCtlDestroy,
    RdcuCtlShutdown,
    RdcuCtlSnapshot,
    RdcuXferSubmit,
    RdcuXferCancelRequest,
    RdcuXferCancel,
    RDCU_NULL,
    RDCU_NULL,
    RdcuDevControl,
    RdcuDevControlData,
    RdcuDevInfo,
    RdcuDevPipe0,
    RDCU_NULL,
    RDCU_NULL,
    RDCU_NULL
};

RDCU_CTL *CheckGive(CHECK_STATE *state);
void CheckGiveRec(CHECK_REC *rec, RDCU_CTL *ctl);
RDCU_BOOL CheckInterrupt(RDCU_CTL *ctl);
RDCU_STATUS CheckSubmit(RDCU_PIPE *pipe, RDCU_XFER *xfer);
RDCU_U32 CheckControl(RDCU_DEV *dev, const RDCU_U8 *setup, RDCU_U32 *bytes);
const RDCU_CORE *CheckMatch(const RDCU_PCI_ID *id);
RDCU_STATUS CheckPipeOpen(RDCU_DEV *dev, const RDCU_U8 *endpoint,
                          RDCU_PIPE **pipe);
RDCU_STATUS CheckExportPart(RDCU_CTL *ctl, RDCU_LOG_PART *part);

/* A core's create: the head set before the state is given out. */
RDCU_CTL *CheckGive(CHECK_STATE *state)
{
    state->Head.Core = &CheckTable;
    state->Word = 0;
    return (RDCU_CTL *)(void *)&state->Head;
}

void CheckGiveRec(CHECK_REC *rec, RDCU_CTL *ctl)
{
    rec->Head.Ctl = ctl;
    rec->Word = 0;
}

/* The front: one load for a controller, two for a pipe or a device. */
RDCU_BOOL CheckInterrupt(RDCU_CTL *ctl)
{
    return RDCU_CTL_CORE(ctl)->CtlInterrupt(ctl);
}

RDCU_STATUS CheckSubmit(RDCU_PIPE *pipe, RDCU_XFER *xfer)
{
    return RDCU_CTL_CORE(RDCU_PIPE_CTL(pipe))->XferSubmit(pipe, xfer);
}

RDCU_U32 CheckControl(RDCU_DEV *dev, const RDCU_U8 *setup, RDCU_U32 *bytes)
{
    return RDCU_CTL_CORE(RDCU_DEV_CTL(dev))->DevControl(dev, setup, 0,
                                                        RDCU_CTL_POLICY_RECOVER,
                                                        bytes);
}

/* The front for a member a core may leave RDCU_NULL (0.11). */
RDCU_STATUS CheckPipeOpen(RDCU_DEV *dev, const RDCU_U8 *endpoint,
                          RDCU_PIPE **pipe)
{
    const RDCU_CORE *core = RDCU_CTL_CORE(RDCU_DEV_CTL(dev));

    if (core->PipeOpen == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->PipeOpen(dev, endpoint, pipe);
}

/* The front's match over the image's list, as RdcuCtlCreate states it. */
const RDCU_CORE *CheckMatch(const RDCU_PCI_ID *id)
{
    const RDCU_CORE *const *t;

    for (t = RdcuCoreList; *t != RDCU_NULL; t++) {
        if ((*t)->Version == RDCU_CONTRACT_VERSION && (*t)->Class == id->Class)
            return *t;
    }
    return RDCU_NULL;
}

/* The export's call of a controller's part, through its head (0.15). */
RDCU_STATUS CheckExportPart(RDCU_CTL *ctl, RDCU_LOG_PART *part)
{
    const RDCU_CORE *core = RDCU_CTL_CORE(ctl);

    if (core->LogEntries == 0 || core->LogPart == RDCU_NULL)
        return RDCU_E_NOT_SUPPLIED;
    return core->LogPart(ctl, part);
}
