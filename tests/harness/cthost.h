/*
 * cthost.h - the harness's host of the host contract (rdcuhost.h): the
 * images built with RDCU_ON_CONTRACT, the configurations named "-ct"
 * (design record 0056, section 7, step 8). Written new here; not from
 * WINUSB 1.4. Declarations shared by cthost.c and cttclass.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef CTHOST_H
#define CTHOST_H

#define CT_MAX_HC       8

/* The host's handle of one controller (rdcuhost.h, RDCU_HOST: the host
   defines struct RdcuHost). One processor, no thread: every entry of the
   core is called from the harness's one loop, or from inside a wait of
   one, or from the interrupt handler. */
struct RdcuHost {
    RDCU_CTL           *Ctl;            /* RDCU_NULL: no core took it */
    RDCU_PCI_ID         Id;
    const char         *Name;           /* "UHCI", "OHCI", "EHCI", "xHCI" */
    ULONG               Index;          /* in the host's table, the PCI functions in order */
    UCHAR               Bus, Dev, Fn;
    UCHAR               Line;           /* the PCI interrupt line (3Ch) */
    ULONG               Base;           /* the BAR: the first port, or the memory address */
    ULONG               Cmd;            /* the Command register as first read */
    volatile RDCU_U32   Cancel;         /* the cancel word, RDCU_CANCEL_* */
    volatile ULONG      Kick;           /* a deferred run asked (RdcuSvcKick) */
    volatile ULONG      Claimed;        /* an interrupt claimed, no deferred run since */
    volatile ULONG      Wake;           /* a work pass asked (RdcuSvcWakeWork) */
    ULONG               DeferDue;       /* RdcuSvcDeferAt's deadline, when DeferSet */
    ULONG               DeferSet;
    ULONG               IrqMode;        /* RDCU_START.IrqMode */
    ULONG               Live;           /* delivery on: the start's switch made, not moved */
    int                 InDeferred;
    int                 InWork;
    int                 Started;        /* RdcuCtlStart answered RDCU_OK, no stop since */
    int                 Closed;         /* RdcuCtlClose called */
    int                 Suspended;      /* RdcuCtlSuspend answered RDCU_OK, no resume since */
    int                 Connected;      /* the handler connected: from RDCU_STEP_BEFORE_ENABLE to its disconnect */
    RDCU_STARTED        St;
    ULONG               LastDeferred;
    ULONG               NextWork;
    ULONG               Steps[4];       /* RdcuSvcCtlStep's calls, by step */
    ULONG               StepOrder;      /* the steps in order, a decimal digit each */
    ULONG               Kept;           /* RdcuSvcDmaKeep's calls */
    ULONG               Failed;         /* RdcuSvcReportFailed's calls */
    ULONG               XferKept;       /* RdcuSvcXferKept's calls */
    ULONG               KeptDone;       /* RdcuSvcKeptDone's calls */
    ULONG               Claims;         /* RdcuCtlInterrupt answered RDCU_TRUE */
    ULONG               Polled;         /* RdcuSvcDeliveryPolled's calls */
};

extern RDCU_HOST CtHosts[CT_MAX_HC];
extern ULONG CtHostCount;

/* cthost.c */
void HarnessPrintf(const char *Fmt, ...);
void *CtDmaAlloc(ULONG Size, ULONG *Phys);
void CtServe(RDCU_HOST *Host);
void CtStallMs(ULONG Ms);
ULONG CtTimeMs(void);

/* cttclass.c */
void TcInit(void);
void TcService(void);
int TcCommand(const char *Line);
RDCU_STATUS TcPresent(RDCU_HOST *Host, RDCU_DEV *Dev);
RDCU_U32 TcAbsent(RDCU_HOST *Host, RDCU_DEV *Dev);

#endif
