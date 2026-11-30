/*
 * usblogx.h - the log's text ring and export (src/common/usblogx.c;
 * design record 0037, step 1): what the shared layer and a host test see
 * beyond the contract's entries in rdcuhost.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef USBLOGX_H
#define USBLOGX_H

#include "rdcuhost.h"

/* The shared layer's feed, defined in src/common/usbutil.c (question 985):
   RDCU_NULL as the image loads; a host that has the shared layer and has
   called RdcuLogSetup sets it to RdcuLogPut, once, before the first line,
   and each line UsbLog and UsbHexDump hand to OsLogStr is put into the
   ring first. usbutil.c and this file name nothing of each other, so an
   image without the ring links nothing of this file, and an image of the
   contract's cores alone may link this file without the shared layer. */
extern void (*UsbLogTap)(const char *Line);

/* Forgets the ring and every count, as at the image's load: for a host
   whose image is unloaded and set up again, and for host tests. The
   memory given stays the host's. Context: work; no line being put and no
   read, export or clear running. */
void RdcuLogxForget(void);

#ifdef RDCU_LOGX_TEST
/* Host tests only: the ring's lock word, and the positions and record
   count set where a test needs them (the 2^32 carries; record 0037,
   section 7). Positions are 64-bit, as two 32-bit words. */
volatile RDCU_U32 *RdcuLogxLockWord(void);
void RdcuLogxSetPositions(RDCU_U32 wLo, RDCU_U32 wHi, RDCU_U32 records);
void RdcuLogxAddLap(void);  /* both positions 2^32 further, the bytes unchanged */
/* both record counts (R and F) n further, the byte positions and the
   clear unchanged */
void RdcuLogxSkipRecords(RDCU_U32 n);
#endif

#endif
