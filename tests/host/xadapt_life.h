/*
 * xadapt_life.h - what test_xhci_adapt.c sets and reads of xadapt_life.c,
 * the fakes of the core's controller sequence that design record 0061's
 * step 3 reaches through the adapter's lifecycle (the start, the
 * interrupt's claim, the event drain, the stop, the release, the work
 * entry's pre-pass and enumeration, the poller), each counting its calls
 * and answering as the suite sets it.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XADAPT_LIFE_H
#define XADAPT_LIFE_H

#include "xhci_core.h"
#include "xhci_usbport.h"

/* The answers the suite sets. */
extern BOOLEAN LifeIsrClaim;            /* XhciIsr */
extern MPSTATUS LifeInitAnswer;         /* XhciInitController */
extern ULONG LifeStopProven;            /* XhciStopController */
extern ULONG LifeRingPending;           /* XhciEventRingPending */
extern ULONG LifeDrainPortEvent;        /* XhciEventDpc moves PortEvents */
extern void (*LifeDrainHook)(PXHCI_EXTENSION ext);   /* run by XhciEventDpc */
extern void (*LifeStageHook)(PXHCI_CORE hc);         /* run by XhciStageRun */
extern void (*LifeDropHook)(PXHCI_CORE hc);         /* run by HcdEnumDrop */

/* What the fakes saw. */
extern ULONG LifeIsrs;
extern ULONG LifeWorkReaps;
extern ULONG LifeDrains;
extern ULONG LifeDrainRearm;            /* the last drain's enableInterrupts */
extern ULONG LifeEventVersion;
extern ULONG LifeEventFail;
extern ULONG LifeEventLogged;
extern int LifeEventDmaDelta;
extern int LifeEventAsks;
extern ULONG LifeInits;
extern USBPORT_RESOURCES LifeInitRes;   /* the last start's resource packet */
extern ULONG LifeCommandInits;
extern ULONG LifeEnables;
extern ULONG LifeDisables;
extern ULONG LifeStops;
extern ULONG LifeStopRemoved;
extern ULONG LifeFailClosed;
extern ULONG LifeDmaNotStopped;
extern ULONG LifeHealthPolls;
extern ULONG LifeFrameStarts;
extern ULONG LifeTolStarts;
extern ULONG LifeStageDrains;
extern ULONG LifeStageNotes;
extern ULONG LifeStageCloses;
extern ULONG LifeRetryStops;
extern ULONG LifePollContains;
extern ULONG LifeContainAnswer;
extern ULONG LifePollOpens;
extern ULONG LifePollRole;
extern ULONG LifePollGrants;
extern ULONG LifePollPeeks;
extern ULONG LifePollCloses;
extern ULONG LifePollRevokes;
extern ULONG LifePollThreadPasses;
extern ULONG LifeEnumServices;
/* Record 0065: a look the fake enumeration service makes, when set. */
extern VOID (*LifeEnumHook)(PXHCI_CORE hc);
extern ULONG LifeEnumPowered;
extern ULONG LifeEnumInits;
extern ULONG LifeEnumDrops;
extern ULONG LifeLeave;                 /* the enumeration's leave bits */
extern ULONG LifeQuirkBegins;
extern ULONG LifeQuirkAsm;
extern ULONG LifeQuirkReaders;
extern ULONG LifeQuirkReaderKnown;
extern ULONG LifeQuirkReaderIdentity;
extern PXHCI_CORE LifeQuirkReaderCore;
extern ULONG LifeQuirkPublishes;
extern ULONG LifeStrictStarts;
extern ULONG LifeTimeoutSet;            /* XhciCommandTimeoutSet's value */
extern ULONG LifeContextBad;            /* a fake called outside its context */

/*
 * Step 3's second part (record 0061, "Step 3 as built: its second part"):
 * a model of the registers the power, halt, delivery and hand-back
 * entries read and write (USBCMD, USBSTS, interrupter 0's IMAN, and the
 * USB Legacy Support capability's two dwords at LifeLegOffset), every read
 * all ones while LifeAllOnes is set; the core's suspend, resume and their
 * quirks, the left command's debt after a restore, the retry's power mark,
 * selective suspend's link and the failure's record, each counted, and the
 * order of the calls kept by LifeSeq.
 */
extern ULONG LifeInitLegacy;            /* XhciInitController's capability */
extern ULONG LifeInitNoClaim;           /* its take-over wrote nothing */
extern ULONG LifeCmdHeld;               /* the controller lock at that write */
extern ULONG LifeOpOffset;              /* the decode's operational offset */
extern ULONG LifeRegBad;                /* accesses with no window or offset */
extern ULONG LifeOnesAfter;             /* all ones from this read on, 0 none */
extern ULONG LifeLegCtlOnes;            /* USBLEGCTLSTS reads all ones */
extern ULONG LifeUsbCmd;
extern ULONG LifeUsbSts;
extern ULONG LifeIman;
extern ULONG LifeLegOffset;             /* the capability's BAR offset */
extern ULONG LifeLeg[2];                /* USBLEGSUP, USBLEGCTLSTS */
extern ULONG LifeAllOnes;               /* every register read all ones */
extern ULONG LifeHaltOnClear;           /* R/S cleared sets HCH */
extern ULONG LifeResetCompletes;        /* HCRST clears itself and CNR */
extern MPSTATUS LifeResumeAnswer;       /* XhciResumeController */
extern ULONG LifeResumeReinit;          /* the resume reinitialized */
extern ULONG LifeResumeCsc;
extern ULONG LifeResumeRestore;         /* the resume restored */
extern ULONG LifeShutAttempted;         /* HcdQuirkShutdownRun's answer */

extern ULONG LifeSeq;                   /* advanced by each stamped call */
extern ULONG LifeCmdWrites;
extern ULONG LifeCmdLast;               /* the last value written to USBCMD */
extern ULONG LifeCmdHalted;             /* command gate at the write */
extern int LifeCmdCtx;                  /* the context of that write */
extern ULONG LifeImanWrites;
extern ULONG LifeImanLast;
extern ULONG LifeLegWrites;
extern ULONG LifeHcrstWrites;
extern ULONG LifeAtHcrst;
extern ULONG LifeAtLegWrite;
extern ULONG LifeRetryPower[2];         /* by its suspend argument */
extern ULONG LifeQuirkSuspends;
extern ULONG LifeQuirkResumedCalls;
extern ULONG LifeQuirkShutdowns;
extern ULONG LifeQuirkWhy;              /* the last verdict a quirk was given */
extern ULONG LifeQuirkPsw;
extern ULONG LifeSuspends;
extern ULONG LifeResumes;
extern ULONG LifeLeftRestored;
extern ULONG LifeWhyRecords;
extern ULONG LifeAtRevoke;
extern ULONG LifeAtSuspend;
extern ULONG LifeAtQuirkSuspend;
extern ULONG LifeAtResume;
extern ULONG LifeAtGrant;

void LifeReset(void);

#endif /* XADAPT_LIFE_H */
