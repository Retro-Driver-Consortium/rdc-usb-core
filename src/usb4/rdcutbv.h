/*
 * rdcutbv.h - the connection manager's view (design record 0064, section
 * 3), built by rdcutbv.c over tier A's state and the status record's
 * builder for the adapter's RdcuTbtView (rdcutbt.c). Include it after
 * rdcuhost.h and rdcutbt.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUTBV_H
#define RDCUTBV_H

#include "rdcutypes.h"
#include "tbt_icm.h"
#include "tbt_u4cm.h"
#include "cm_statb.h"

/* What the adapter gives the builder: the kind of connection manager that
 * runs and its state, at most one of U4 and Icm, both NULL for the host
 * alone. */
typedef struct _TBT_VIEW_IN {
    ULONG Kind;                 /* RDCU_TBT_KIND_*, or RDCU_TBT_VIEW_NONE
                                   before the start's end */
    ULONG Ids;                  /* the host interface's vendor 15:0,
                                   device 31:16; RDCU_TBT_VIEW_NONE
                                   before a start was asked */
    const TBT_U4CM *U4;         /* the software connection manager's */
    const TBT_ICM *Icm;         /* the firmware's connection manager's */
    UCHAR *Status;              /* CM_ST_MAX_BYTES of the caller's, for the
                                   status record */
} TBT_VIEW_IN;

/*
 * The view into buffer (max bytes, at least sizeof(RDCU_TBT_VIEW_HEAD)):
 * the head and as many nodes as fit; *bytes the bytes written. Reads `in`
 * and the state it names, writes the buffer and in->Status; returns
 * RDCU_OK.
 * Context: any; no lock; calls no service and reads no register. The
 * adapter calls it in the handle's work context between passes, so that
 * the state it reads does not change under it.
 */
RDCU_STATUS TbtViewBuild(const TBT_VIEW_IN *in, void *buffer, RDCU_SIZE max,
                         RDCU_SIZE *bytes);

#endif /* RDCUTBV_H */
