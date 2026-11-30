/*
 * usblogw.c - the log export's pure helpers (design record 0060, section
 * 3, step 2a; usblogw.h): moved out of src/common/usblogx.c, where step 1
 * of record 0037 wrote them, so that each core's part of the export calls
 * them without linking the text ring. No service, no state.
 *
 * C89, ASCII.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "usblogw.h"

void RdcuLogwPut32(unsigned char *b, RDCU_U32 off, RDCU_U32 v)
{
    b[off] = (unsigned char)(v & 0xFFUL);
    b[off + 1] = (unsigned char)((v >> 8) & 0xFFUL);
    b[off + 2] = (unsigned char)((v >> 16) & 0xFFUL);
    b[off + 3] = (unsigned char)((v >> 24) & 0xFFUL);
}

void RdcuLogwEntry(unsigned char *img, RDCU_U32 at, const RDCU_LOGW_ENTRY *e)
{
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_KIND, e->Kind);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_INSTANCE, e->Instance);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_VERSION, e->Version);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_FLAGS, e->Flags);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_OFFSET, e->Offset);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_BYTES, e->Bytes);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_EPOCH, e->Epoch);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_FIRST, e->First);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_NEXT, e->Next);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_LOST, e->Lost);
    RdcuLogwPut32(img, at + 4 * RDCU_LOGE_UNITS, e->Units);
    RdcuLogwPut32(img, at + 4 * (RDCU_LOGE_UNITS + 1), 0);
}

RDCU_U32 RdcuLogwCursor(RDCU_U32 r, RDCU_U32 f, RDCU_BOOL clearLive, RDCU_U32 clearAt,
                        RDCU_U32 epoch, RDCU_U32 curEpoch, RDCU_U32 curNext,
                        RDCU_U32 *start, RDCU_U32 *lost)
{
    RDCU_U32 d;

    *start = f;
    *lost = 0;
    if (curEpoch != epoch) {
        return RDCU_LOGS_RESTARTED;
    }
    d = r - curNext;
    if (d <= r - f) {
        *start = curNext;
        return 0;
    }
    if (d < RDCU_LOGW_HALF) {
        *lost = f - curNext;
        if (clearLive && (RDCU_U32)(clearAt - curNext) - 1UL < RDCU_LOGW_HALF - 1UL) {
            return RDCU_LOGS_CLEARED;
        }
        return 0;
    }
    return RDCU_LOGS_FUTURE;
}
