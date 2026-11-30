/*
 * usblogw.h - the log export's pure helpers (design record 0060, sections 3
 * and 9, step 2a): the word writer, the entry writer and the cursor's cases
 * of record 0037, section 3.3, which src/common/usblogx.c and each core's
 * part of the export call. src/common/usblogw.c calls no service and holds
 * no state, so that an image whose cores give a part links it and need
 * not link usblogx.c (rdcuhost.h, the log's entries).
 *
 * C89, ASCII. Includes rdcuhost.h and nothing else.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef USBLOGW_H
#define USBLOGW_H

#include "rdcuhost.h"

/* Record numbers are compared by unsigned subtraction modulo 2^32: a
   distance at or above this is behind the other way (record 0037, section
   3.3, the horizon). */
#define RDCU_LOGW_HALF      0x80000000UL
#define RDCU_LOGW_PAD4(n)   (((n) + 3UL) & ~3UL)

/* One directory entry's words (rdcuhost.h, RDCU_LOGE_*); word 11 is 0. */
typedef struct RdcuLogwEntry {
    RDCU_U32 Kind;
    RDCU_U32 Instance;
    RDCU_U32 Version;
    RDCU_U32 Flags;
    RDCU_U32 Offset;
    RDCU_U32 Bytes;
    RDCU_U32 Epoch;
    RDCU_U32 First;
    RDCU_U32 Next;
    RDCU_U32 Lost;
    RDCU_U32 Units;
} RDCU_LOGW_ENTRY;

/* v as a little-endian word at b + off. Context: any. */
void RdcuLogwPut32(unsigned char *b, RDCU_U32 off, RDCU_U32 v);

/* The entry's twelve words at img + at, word 11 written 0. Context: any. */
void RdcuLogwEntry(unsigned char *img, RDCU_U32 at, const RDCU_LOGW_ENTRY *e);

/* A text section's cursor against a log of epoch epoch that has accepted
   r records and holds those from f on (record 0037, section 3.3): a cursor
   of another epoch is served from f, RDCU_LOGS_RESTARTED, nothing lost; of
   this epoch, by d = r - curNext modulo 2^32: d at most r - f, held or r,
   served from curNext; below 2^31, behind the oldest held, served from f
   with *lost f - curNext, RDCU_LOGS_CLEARED when a clear is live and
   curNext lies below clearAt within 2^31; else ahead of the log, served
   from f, RDCU_LOGS_FUTURE. *start receives the record to serve from and
   *lost the records lost; returns the flags. Context: any. */
RDCU_U32 RdcuLogwCursor(RDCU_U32 r, RDCU_U32 f, RDCU_BOOL clearLive, RDCU_U32 clearAt,
                        RDCU_U32 epoch, RDCU_U32 curEpoch, RDCU_U32 curNext,
                        RDCU_U32 *start, RDCU_U32 *lost);

#endif /* USBLOGW_H */
