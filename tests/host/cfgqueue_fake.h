/*
 * The configuration queue's controller and host fakes (record 0080).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef CFGQUEUE_FAKE_H
#define CFGQUEUE_FAKE_H

#include "xhci_cfgqueue.h"
#include "xhci_cfgctl.h"
#include "xhci_hw.h"
#include "rdcucore.h"

typedef struct _CFG_REQUEST {
    RDCU_XHCI_CFG_LINK Link;
    RDCU_XHCI_CFG_OP Op;
} CFG_REQUEST;

#define CFG_ENDPOINTS 3

typedef struct _CFG_FIXTURE {
    XHCI_CORE Core;
    HCD_USB_DEVICE Dev;
    HCD_USB_DEVICE Other;
    HCD_PIPE Pipe;
    HCD_PIPE Stream;
    HCD_PIPE Endpoints[CFG_ENDPOINTS];
    RDCU_OBJ_HEAD EndpointHandles[CFG_ENDPOINTS];
    RDCU_OBJ_HEAD PipeHandle;
    RDCU_OBJ_HEAD StreamHandle;
    RDCU_OBJ_HEAD Ep0Handle;
    HCD_STREAMS Streams;
    RDCU_CTL_HEAD Ctl;
    RDCU_OBJ_HEAD DevHandle;
    RDCU_OBJ_HEAD OtherHandle;
    RDCU_BOOL Locked;
    RDCU_BOOL Gate;
    RDCU_BOOL LinkActive;
    RDCU_BOOL FailRelease;
    RDCU_BOOL DropPipe;
    RDCU_BOOL Recursive;
    RDCU_BOOL Competing;
    RDCU_BOOL CompetitorRan;
    RDCU_BOOL CompetitorSawPipe;
    RDCU_BOOL Closing;
    RDCU_BOOL AlreadyCancelled;
    CFG_REQUEST *CancelOwns;
    RDCU_U32 FlushResponse;
    RDCU_U32 Released;
    RDCU_U32 Owed;
    RDCU_U32 Settled;
    RDCU_U32 Dispatches;
    RDCU_U32 Selects;
    RDCU_U32 Opens;
    RDCU_U32 Closes;
    RDCU_U32 FailOpen;
    RDCU_U32 OpenedAt[CFG_ENDPOINTS];
    RDCU_PIPE *LastClosed;
    RDCU_BOOL SelectEndpoints;
    RDCU_U32 BotEvents;
    RDCU_U32 DoneCount;
    RDCU_U32 HostDone;
    RDCU_U32 WakeCount;
    RDCU_STATUS PrepareStatus;
    RDCU_STATUS AbortStatus;
    RDCU_STATUS SelectStatus;
    CFG_REQUEST *DoneOrder[12];
    RDCU_XHCI_CFG_RESULT Result[12];
    RDCU_U8 *Composite;
    RDCU_U8 SeenComposite;
} CFG_FIXTURE;

extern CFG_FIXTURE F;
void check(int truth, const char *what);
#define CHECK(x) check(!!(x), #x)
void cfgInit(void);
void cfgOp(CFG_REQUEST *op, RDCU_U32 kind);
RDCU_STATUS cfgSubmit(CFG_REQUEST *op);
RDCU_U32 cfgPending(void);
void cfgResume(CFG_REQUEST *a, CFG_REQUEST *b);
void cfgHostWithdraw(CFG_REQUEST *op);
int cfgReport(void);

#endif
