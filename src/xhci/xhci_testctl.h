/*
 * xhci_testctl.h - the core's test state (design record 0082).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_TESTCTL_H
#define XHCI_TESTCTL_H

#if defined(XHCI_FLAVOUR_QEMU)
#include "rdcuhost.h"
#include "xhci_inj.h"

struct _XHCI_CORE;
struct _HCD_USB_DEVICE;
struct _HCD_PIPE;

/* Admitted serialized work, no lock held on entry. May wait unlocked. */
void XhciTestPrePass(struct _XHCI_CORE *hc, RDCU_BOOL powered);
void XhciTestRendezvous(struct _XHCI_CORE *hc, RDCU_U32 point);
/* Work with controller lock held, never waits. */
void XhciTestRouteRaiseLocked(struct _XHCI_CORE *hc, RDCU_U32 bit);
RDCU_BOOL XhciTestRouteClearLocked(struct _XHCI_CORE *hc, RDCU_U32 bit);

/* Serialized work, no lock on entry. Only Expire and ArmWork's event
 * branch need powered admission, and ArmWork may wait unlocked. */
RDCU_BOOL XhciTestTake(struct _XHCI_CORE *hc, RDCU_U32 *remaining, RDCU_U32 *value);
RDCU_BOOL XhciTestRelease(struct _XHCI_CORE *hc, RDCU_U32 seq, RDCU_U32 *value);
RDCU_BOOL XhciTestExpired(struct _XHCI_CORE *hc);
void XhciTestExpire(struct _XHCI_CORE *hc);
void XhciTestPass(struct _XHCI_CORE *hc);
void XhciTestClear(struct _XHCI_CORE *hc);
RDCU_BOOL XhciTestArm(struct _XHCI_CORE *hc, RDCU_U32 fault, RDCU_U32 port,
                      RDCU_U32 arg);
RDCU_BOOL XhciTestArmWork(struct _XHCI_CORE *hc, RDCU_U32 value);


#define XHCI_TEST_FIFO_DEPTH 8UL
#define XHCI_TEST_PASS_MAX 8UL

typedef struct _XHCI_TEST_INPUT {
    XHCI_INJ_TRIGGER Trigger;   /* serialized consumer, after start */
    RDCU_U32 ReadAt;             /* exclusive start writes, consumer reads */
    RDCU_BOOL Open;              /* serialized consumer */
    RDCU_U32 LostNoted;          /* serialized consumer */
    RDCU_U32 RvPoint;            /* serialized rendezvous */
    RDCU_U32 RvReached;
    RDCU_U32 RvSeq;
    /* Producer and consumer share these under the test leaf lock. */
    RDCU_U32 Queue[XHCI_TEST_FIFO_DEPTH];
    RDCU_U32 Head;
    RDCU_U32 Count;
    RDCU_U32 Lost;
    RDCU_U32 Last;
    RDCU_BOOL LastValid;
} XHCI_TEST_INPUT;

/* Controller lock protects route publication and counted waiters. */
typedef struct _XHCI_TEST_ROUTES {
    RDCU_U32 Standing;
    RDCU_U32 Latched;
    RDCU_U32 Power;
    RDCU_U32 Direct;
} XHCI_TEST_ROUTES;

/* State and its ownership, through the final joined test producer and
 * consumer. StartHoldTicks and the IRQ window are sampled lock-free. */
typedef struct _XHCI_TEST_FAULT {
    volatile RDCU_U32 StartHoldTicks;
    volatile RDCU_U32 IrqArmed;
    volatile RDCU_U32 IrqTaken;
    volatile RDCU_U32 IrqBudget;
    volatile RDCU_U32 IrqForever;
    volatile RDCU_U32 IrqDropped;
    RDCU_U32 IrqNoted;             /* serialized work */
    RDCU_U32 ResyncOff;            /* latched by the stream-start milestone */
    RDCU_U32 ClearHalt;
    RDCU_U32 SetInterface;
    RDCU_U32 EnumDesc;
    RDCU_U32 EnumDescPort;
    RDCU_U32 RecycleCfg;
    RDCU_U32 RecycleDci;
    RDCU_U32 RecycleSkip;
    RDCU_U32 DecodeOnes;           /* serialized recovery */
    /* The test leaf protects register, reset and retry state. */
    XHCI_INJ_REGS Regs;
    RDCU_U32 ResetArmed;
    RDCU_U32 ResetHoldMs;
    RDCU_U32 ResetCnr;
    RDCU_U32 ResetHolding;
    RDCU_U32 ResetStamp;
    RDCU_U32 RetryFail;
    RDCU_U32 RetryOnes;
    RDCU_U32 RetryPortsc;
    RDCU_U32 RetryPortscPort;
    RDCU_U32 RetryHoldTicks;
    RDCU_U32 RetryHolding;
    RDCU_U32 RetryHoldStart;
    RDCU_U32 RecoverEarly;
    RDCU_U32 SweepBreak;
} XHCI_TEST_FAULT;

ULONG XhciTestClearHalt(struct _XHCI_CORE *hc, ULONG slot, ULONG dci,
                      PULONG outcome);
ULONG XhciTestContainNoProof(struct _XHCI_CORE *hc);
ULONG XhciTestDecodeAnswer(PXHCI_EXTENSION ext, ULONG value);
ULONG XhciTestEnumDesc(struct _XHCI_CORE *hc, ULONG port);
ULONG XhciTestStartHeld(struct _XHCI_CORE *hc);
VOID XhciTestStartRelease(struct _XHCI_CORE *hc);
USHORT XhciTestPciCommand(struct _XHCI_CORE *hc, USHORT command);
ULONG XhciTestPortscRead(PXHCI_EXTENSION ext, ULONG port, ULONG value);
ULONG XhciTestPortscWrite(PXHCI_EXTENSION ext, ULONG port, ULONG value);
ULONG XhciTestRecoverEarlyTake(struct _XHCI_CORE *hc);
ULONG XhciTestRecycleConfigure(struct _XHCI_CORE *hc, ULONG slot, ULONG dci,
                             PULONG code);
ULONG XhciTestResetAnswer(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value);
VOID XhciTestResetWritten(PXHCI_EXTENSION ext);
ULONG XhciTestRetryFailNow(struct _XHCI_CORE *hc);
ULONG XhciTestRetryHeld(struct _XHCI_CORE *hc);
ULONG XhciTestRetryOnes(struct _XHCI_CORE *hc, ULONG usbsts);
ULONG XhciTestRetryPortsc(struct _XHCI_CORE *hc, ULONG port, ULONG portsc);
VOID XhciTestRetryRunEnd(struct _XHCI_CORE *hc);
ULONG XhciTestSetInterface(struct _XHCI_CORE *hc, ULONG slot, PULONG stalled);
VOID XhciTestSweepBreak(struct _XHCI_CORE *hc);
ULONG XhciTestUsbsts(struct _XHCI_CORE *hc, ULONG usbsts);
VOID XhciTestDecodeOnes(struct _XHCI_CORE *hc, RDCU_U32 on);

/* Work owns the target and phase. The test leaf protects substituted
 * endpoint, race and hang answers shared with the drain. The controller
 * lock protects the bulk event-loss watch. Dev is compared with SlotDevice
 * under that lock before dereference. The event wait owns no lock. */
typedef struct _XHCI_TEST_ENGINE {
    XHCI_INJ_EP Ep;
    RDCU_EVENT EvDone;
    volatile RDCU_U32 EvAcked;
    RDCU_U32 Fault;
    RDCU_U32 Left;
    RDCU_U32 Port;
    RDCU_U32 Phase;
    RDCU_U32 Since;
    RDCU_U32 WaitNoted;
    struct _HCD_USB_DEVICE *Dev;
    RDCU_U32 Slot;
    RDCU_U32 Dci;
    RDCU_U32 OwnCmd;
    RDCU_U32 SelectConfig;
    RDCU_U32 StopRace;
    RDCU_U32 StopRaceSlot;
    RDCU_U32 StopRaceDci;
    RDCU_U32 StopRaceReads;
    RDCU_U32 StaleDeq;
    RDCU_U32 StaleSlot;
    RDCU_U32 StaleDci;
    RDCU_U32 StaleStream;
    RDCU_U32 StalePa;
    RDCU_U32 StaleDcs;
    RDCU_U32 RestartRace;
    RDCU_U32 RepairRace;
    XHCI_INJ_HANG Hang;
    XHCI_TRB HangEv[2];
    RDCU_U32 HangEvN;
    RDCU_U32 HangEvAt;
    RDCU_U32 HangEp0Slot;
    RDCU_U32 BulkStream;
    RDCU_U32 BulkLose;
    RDCU_U32 BulkLost;
    RDCU_U32 BulkLostFirst;
    RDCU_U32 BulkLostToken;
    RDCU_U32 BulkLostEvents;
} XHCI_TEST_ENGINE;

/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
ULONG XhciTestEventSwallow(PXHCI_EXTENSION ext, const XHCI_TRB *ev);

/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
ULONG XhciTestEventTake(PXHCI_EXTENSION ext, XHCI_TRB *ev);

/* Context: Deferred or serialized work, controller lock held. Takes no
 * test leaf. */
VOID XhciTestEventDone(PXHCI_EXTENSION ext);

/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
ULONG XhciTestDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value);

/* Context: Deferred or serialized work, controller lock optional. Takes
 * the test leaf. */
ULONG XhciTestEpState(struct _XHCI_CORE *hc, ULONG slot, ULONG dci, ULONG state);

/* Context: Serialized work, no lock on entry. Takes the test leaf. */
ULONG XhciTestWithholds(struct _XHCI_CORE *hc, ULONG slot, ULONG dci);

/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
VOID XhciTestEp0Doorbell(struct _XHCI_CORE *hc, struct _HCD_USB_DEVICE *dev);

/* Context: Deferred or serialized work, controller lock optional. Takes
 * the test leaf. */
VOID XhciTestCmdRingReset(PXHCI_EXTENSION ext);

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
ULONG XhciTestSelectConfigure(struct _XHCI_CORE *hc, ULONG rollback, PULONG code);

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestStaleArm(struct _XHCI_CORE *hc, struct _HCD_USB_DEVICE *dev, struct _HCD_PIPE *pipe,
                    ULONG firstIndex);

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestRestartRace(struct _XHCI_CORE *hc, struct _HCD_USB_DEVICE *dev,
                       struct _HCD_PIPE *pipe);

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestRepairRace(struct _XHCI_CORE *hc, struct _HCD_USB_DEVICE *dev,
                      struct _HCD_PIPE *pipe);

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
ULONG XhciTestCommand(struct _XHCI_CORE *hc, const XHCI_TRB *trb, PULONG control,
                    PULONG code);

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestService(struct _XHCI_CORE *hc);

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestHangCommand(struct _XHCI_CORE *hc, const XHCI_TRB *trb);

/* Context: Serialized work, unlocked on entry. Takes the test leaf. */
VOID XhciTestHangSubmitted(struct _XHCI_CORE *hc);

/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
ULONG XhciTestCmdDoorbell(PXHCI_EXTENSION ext);

/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
VOID XhciTestCmdAbortWritten(PXHCI_EXTENSION ext);

/* Context: Serialized work, unlocked on entry. Takes the test leaf. */
VOID XhciTestHangLate(struct _XHCI_CORE *hc, struct _HCD_USB_DEVICE *dev);

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestWaitLook(struct _XHCI_CORE *hc, struct _HCD_USB_DEVICE *dev);

/* Context: Serialized work, unlocked on entry. Takes the test leaf. */
VOID XhciTestHangPortGone(struct _XHCI_CORE *hc, ULONG port);
#endif

#endif
