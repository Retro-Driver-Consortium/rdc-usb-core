/* Retry resume entries and status, record 0078 step 4.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#undef main
#define main retryBurstSuite
#include "test_xhci_retryburst.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* Host test fixture: serialized lifecycle path, no controller lock. */
static VOID resumeReset(VOID)
{
    reset();
    Core.Hc.Flags |= XHCI_EXT_FLAG_SUSPENDED;
    Core.Hc.SavedStateValid = 1;
    Core.ResumeInvalidating = Core.ResumeSlotsInvalidated = 1;
    Core.ResumeKeepReady = Core.ResumeKeepPending = 1;
    Core.ResumePhase = XHCI_RETRY_RESUME_PENDING;
    Core.MarkGen = 77;
    Core.Hc.Retry.CleanArmed = 1;
    Facts.Powered = 0;
    Facts.SuspendedWhilePowered = Facts.MessageBarred = 1;
}

/* Host test entry: each refusal keeps resumed state intact. No lock. */
static VOID refusals(VOID)
{
    ULONG i;
    for (i=0; i<19; i++) {
        resumeReset();
        switch (i) {
        case 0: Core.Hc.Retry.Value=0; break;
        case 1: Core.CommonBufferPinned=1; break;
        case 2: Facts.MessageLost=1; break;
        case 3: Facts.MessageQueryReleased=1; break;
        case 4: Facts.MessageRemoval=1; break;
        case 5: Facts.Started=0; break;
        case 6: Facts.WindowLive=0; break;
        case 7: Facts.LifetimeAdmitted=0; break;
        case 8: Core.ShutLatched=1; break;
        case 9: Core.ThreadStop=1; break;
        case 10: Core.CmdWaitLeave=1; break;
        case 11: Core.Hc.Retry.Leave=1; break;
        case 12: Core.SlotsInvalidated=1; break;
        case 13: Core.SlotsUnproven=1; break;
        case 14: Core.SlotDevice[1]=(PHCD_USB_DEVICE)&Core; break;
        case 15: Core.Hc.ResourceBase=0; break;
        case 16: Core.Hc.Flags &= ~XHCI_EXT_FLAG_STARTED; break;
        case 17: Core.Hc.Tol.Unreadable=1; break;
        case 18: Core.Hc.ControllerFailed=0; break;
        }
        Locked=1;
        CHECK(!RdcuXhciRetryResumeAdmitLocked((RDCU_CTL *)&Core));
        CHECK(Core.MarkGen==77 && !Core.Hc.Retry.ResumeFailed);
        CHECK(Core.Hc.SavedStateValid && Core.ResumeKeepReady);
        CHECK(Core.Hc.Retry.CleanArmed && !Core.RetryBreak);
        CHECK(Locked && !Holds && !Reads && !ResumeNotes && !Bad);
        Locked=0;
    }
}

/* Host test entry: ordered core half, with an unlocked host interval.
 * The Windows bridge itself is checked separately. No lock on entry. */
static VOID completion(VOID)
{
    ULONG before, facts;
    resumeReset(); Locked=1;
    CHECK(RdcuXhciRetryResumeAdmitLocked((RDCU_CTL *)&Core));
    CHECK(Core.MarkGen==77 && !Core.Hc.Retry.ResumeFailed);
    CHECK(Core.ResumeKeepReady && Core.Hc.SavedStateValid);
    CHECK(Core.Hc.Retry.CleanArmed && !Core.RetryBreak && !ResumeNotes);
    Locked=0;
    /* A failed host re-arm must leave Commit uncalled. */
    CHECK(Core.MarkGen==77 && !Core.Hc.Retry.ResumeFailed);
    /* Successful host re-arm may change admission facts. Commit finishes
     * the saved admission rather than introducing a second refusal. */
    Facts.MessageBarred=0; Facts.MessageRemoval=1;
    Core.Hc.ControllerFailed=0;
    Locked=1; before=Holds; facts=Reads;
    RdcuXhciRetryResumeCommitLocked((RDCU_CTL *)&Core);
    CHECK(Core.MarkGen==78 && Core.ResumePhase==XHCI_RETRY_RESUME_FAILED);
    CHECK(!(Core.Hc.Flags & XHCI_EXT_FLAG_SUSPENDED) && !Core.Hc.SavedStateValid);
    CHECK(!Core.ResumeInvalidating && !Core.ResumeSlotsInvalidated);
    CHECK(!Core.ResumeKeepReady && !Core.ResumeKeepPending);
    CHECK(Core.Hc.Retry.ResumeFailed && !Core.Hc.Retry.CleanArmed && Core.RetryBreak);
    CHECK(ResumeNotes==1 && ResumeNote==XHCI_TOL_TERMINAL_FAILURES);
    CHECK(Locked && Holds==before && Reads==facts && !Bad);
    XhciRetryRecoverEndLocked(&Core,1,0);
    CHECK(Core.MarkGen==78); /* No burst: no extra completion. */
    Locked=0;
    resumeReset(); Core.SlotsUnproven=1; Core.Hc.Retry.ReleaseProved=1; Locked=1;
    CHECK(RdcuXhciRetryResumeAdmitLocked((RDCU_CTL *)&Core) && !Bad);
    Locked=0;
}

/* Host test entry: real status calculation, both clocks and corrections;
 * no lock on entry, caller retains a single hold around each answer. */
static VOID status(VOID)
{
    ULONG value, tries, next, before;
    reset(); Locked=1; before=Holds;
    CHECK(!RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&next));
    CHECK(value==5 && tries==0 && next==XHCI_RETRY_NEXT_NONE);
    Core.Hc.Retry.State=XHCI_RETRY_EXCLUDED;
    CHECK(RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&next)==1);
    Core.Hc.Retry.State=XHCI_RETRY_LATCHED;
    Core.Hc.Retry.LatchStamp=0xFFFFFFF0UL;
    Core.Hc.Retry.LatchWait=50; Core.Hc.Retry.DeadlineValid=1;
    Core.Hc.Retry.LatchSys=0xFFFFFFF0UL; Core.Hc.Retry.Tries=9;
    Core.Hc.Tol.Clock=Core.Hc.Retry.LatchStamp+11; Units=Core.Hc.Retry.LatchSys;
    CHECK(!RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&next));
    CHECK(value==5 && tries==9 && next==6);
    /* Work asleep: elapsed units reach the floor, nominal time still wins. */
    Units=Core.Hc.Retry.LatchSys+XhciTolRetryFloor(50);
    RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&next);
    CHECK(next==4);
    /* Backward adjustment retains unsigned elapsed behavior. */
    Units=Core.Hc.Retry.LatchSys-1;
    RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&next);
    CHECK(next==4 && Locked && Holds==before && !Bad);
    Core.Hc.Tol.Clock=Core.Hc.Retry.LatchStamp+50;
    RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&next);
    CHECK(next==0);
    Units=Core.Hc.Retry.LatchSys;
    RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&next);
    CHECK(next==6);
    Units=Core.Hc.Retry.LatchSys+XhciTolRetryFloor(50);
    RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&next);
    CHECK(next==0);
    Locked=0;
}

/* Host test entry; no locks held. */
int main(void)
{
    refusals(); completion(); status();
    printf("test_xhci_retryresume: %lu checks, %lu failures\n", Checks,Fails);
    return Fails ? 1 : 0;
}
