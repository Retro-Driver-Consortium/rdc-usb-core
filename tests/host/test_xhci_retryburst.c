/* Retry burst orchestration, record 0078.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include <string.h>
#include "xhci_retryburst.c"
#include "xhci_retryentry.c"
#include "xhci_retry.c"
#include "xhci_tol.c"
static XHCI_CORE Core;
static RDCU_RETRY_FACTS Facts;
static ULONG Units, Wakes, Revals, HookHeld, HookOnes;
static ULONG Locked, Holds, Reads, Feeds, Breaks, Samples, Bad, Checks, Fails;
static ULONG RejectAt, ChangeAt, OnesAt, Status, Command, SeenMask;
static ULONG Hooks, Reval, Connected, ValueNote, PortNote, PortNotes;
static ULONG ResumeNote, ResumeNotes;
static ULONG FeedKind[512], FeedPort[512];
#define CHECK(x) do { Checks++; if (!(x)) { Fails++; printf("line %d failed\n", __LINE__); } } while (0)
/* Host test fakes: contexts and locks checked at every boundary. */
struct _XHCI_CORE *RdcuXhciCore(RDCU_CTL *ctl)
{ if (ctl != (RDCU_CTL *)&Core) Bad++; return &Core; }
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *word)
{ (void)ext; if (Locked) Bad++; Locked = 1; Holds++; *word = 0; }
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD word)
{ (void)ext; (void)word; if (!Locked) Bad++; Locked = 0; }
RDCU_U32 RdcuSvcClockUnits(void) { return Units; }
void RdcuSvcWakeWork(RDCU_HOST *host)
{ if (host != (RDCU_HOST *)Core.Host || Locked) Bad++; Wakes++; }
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out)
{
    if (host != (RDCU_HOST *)Core.Host || !Locked) Bad++;
    *out = Facts;
    if (RejectAt && Holds >= RejectAt) out->Powered = 0;
    if (ChangeAt && Holds >= ChangeAt) Core.Hc.Retry.LeaveGen++;
}
ULONG hcdRetryRevalLocked(PXHCI_EXTENSION ext)
{ (void)ext; if (!Locked) Bad++; Revals++; return Reval; }
ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG off)
{ (void)ext; if (!Locked) Bad++; Reads++; return off == XHCI_OP_USBSTS ? Status : Command; }
ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{ (void)ext; if (!Locked) Bad++; Reads++; SeenMask |= 1UL << port;
  return port == OnesAt ? 0xFFFFFFFFUL : (XHCI_PORTSC_PP | (Connected ? XHCI_PORTSC_CCS : 0)); }
ULONG XhciPortIsManaged(const XHCI_PORT_MAP *map, ULONG port)
{ return map->Class[port - 1] != 0; }
VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{ (void)ext; if (!strcmp(label, "ctrl.retry.value")) ValueNote=value; if (Locked) Bad++; }
VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{ (void)ext; if (!strcmp(label, "ctrl.retry.resume")) { ResumeNote=value; ResumeNotes++; } if (!strcmp(label, "ctrl.retry.port")) { PortNote=value; PortNotes++; } if (!Locked) Bad++; }
VOID HcdTolLocObserve(PXHCI_CORE hc, PHCD_PORT port, ULONG ccs,
                      ULONG powered, ULONG edge)
{
    (void)ccs; (void)edge;
    if (hc != &Core || Locked) Bad++;
    FeedKind[Feeds] = powered; FeedPort[Feeds++] = (ULONG)(port - Core.Ports);
    if (powered) Samples++; else Breaks++;
}
#if defined(XHCI_FLAVOUR_QEMU)
/* Work, lifecycle exclusion held, no controller lock. */
VOID XhciTestSweepBreak(PXHCI_CORE hc)
{ if (Locked || hc != &Core) Bad++; Hooks++; }
/* Work, controller lock held; no wait or acquisition. */
ULONG XhciTestResetAnswer(PXHCI_EXTENSION ext, ULONG off, ULONG value)
{ (void)ext; (void)off; if (!Locked) Bad++; Hooks++; return value; }
/* Work, controller lock held; no wait or acquisition. */
ULONG XhciTestRetryPortsc(PXHCI_CORE hc, ULONG port, ULONG value)
{ (void)port; if (!Locked || hc != &Core) Bad++; Hooks++; return value; }
/* Work, controller lock held. */
ULONG XhciTestRetryHeld(PXHCI_CORE hc)
{ if (!Locked || hc != &Core) Bad++; return HookHeld; }
ULONG XhciTestRetryOnes(PXHCI_CORE hc, ULONG value)
{ if (!Locked || hc != &Core) Bad++; return HookOnes ? 0xFFFFFFFFUL : value; }
#endif
/* Work test setup; no lock held. */
static VOID reset(VOID)
{
    memset(&Core, 0, sizeof(Core)); memset(&Facts, 0, sizeof(Facts));
    Core.Host = &Facts; Core.Hc.PortMap.PortCount = 3;
    Core.Hc.PortMap.Class[0] = Core.Hc.PortMap.Class[2] = 1;
    Locked=Holds=Reads=Feeds=Breaks=Samples=Bad=0;
    RejectAt=ChangeAt=OnesAt=Status=Command=SeenMask=Hooks=0;
    Reval=XHCI_RETRY_REVAL_EQUAL; Connected=ValueNote=PortNote=PortNotes=0;
    Facts.Powered=Facts.Started=Facts.WindowLive=Facts.LifetimeAdmitted=1;
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED; Core.Hc.ResourceBase = 1;
    Core.Hc.ControllerFailed = 1;
    Core.Hc.RecoveryFailuresConsecutive = XHCI_RECOVERY_MAX_ATTEMPTS;
    Units=Wakes=Revals=HookHeld=HookOnes=0;
    ResumeNote=ResumeNotes=0;
    RdcuXhciRetrySetup((RDCU_CTL *)&Core, 0, 0, 1);
}
/* Work test setup: advance both clocks to an armed deadline; no lock. */
static VOID arm(VOID)
{
    reset();
    XhciRetryThreadStep(&Core);
    CHECK(Core.Hc.Retry.State==XHCI_RETRY_LATCHED && !Core.Hc.Retry.Armed);
    CHECK(!Core.RetryBreak && !Locked && !Bad);
    Core.Hc.Tol.Clock=Core.Hc.Retry.LatchWait;
    Units=XhciTolRetryFloor(Core.Hc.Retry.LatchWait)-1;
    XhciRetryThreadStep(&Core);
    CHECK(!Core.Hc.Retry.Armed && Wakes==0);
    Units++;
    XhciRetryThreadStep(&Core);
    CHECK(Core.Hc.Retry.Armed && Wakes==1 && !Locked && !Bad);
}
/* Work test entry: refusals must precede every register read. No lock. */
static VOID inputs(VOID)
{
    ULONG i;
    XHCI_TOL_RETRY_IN in;
    for (i=0;i<19;i++) {
        reset();
        switch(i) {
        case 0: Core.Hc.Retry.Value=0; break;
        case 1: Core.CommonBufferPinned=1; break;
        case 2: Facts.MessageLost=1; break;
        case 3: Facts.MessageBarred=1; break;
        case 4: Facts.Powered=0; break;
        case 5: Facts.SuspendedWhilePowered=1; break;
        case 6: Facts.Started=0; break;
        case 7: Facts.WindowLive=0; break;
        case 8: Facts.LifetimeAdmitted=0; break;
        case 9: Core.Hc.Flags|=XHCI_EXT_FLAG_SUSPENDED; break;
        case 10: Core.ShutLatched=1; break;
        case 11: Core.Hc.Retry.Leave=1; break;
        case 12: Core.ThreadStop=1; break;
        case 13: Core.CmdWaitLeave=1; break;
        case 14: Core.SlotsInvalidated=1; break;
        case 15: Core.SlotsUnproven=1; break;
        case 16: Core.SlotDevice[2]=(PHCD_USB_DEVICE)&Core; break;
        case 17: Core.Hc.Flags=0; break;
        case 18: Core.Hc.ResourceBase=0; break;
        }
        CHECK(XhciRetrySweep(&Core,10)==0);
        CHECK(Reads==0 && !Core.RetryHaveLast && !Locked && !Bad);
    }
    reset(); Locked=1;
    Core.SlotDevice[2]=(PHCD_USB_DEVICE)&Core;
    XhciRetryInputsLocked(&Core,&in,1);
    Core.SlotDevice[2]=NULL;
    XhciRetryInputsLocked(&Core,&in,0);
    CHECK(in.DevicesLeft==1);
    XhciRetryInputsLocked(&Core,&in,1);
    CHECK(in.DevicesLeft==0 && in.Terminal==XHCI_TOL_TERMINAL_FAILURES);
    Locked=0;
}
/* Work test entry; commits use the caller's continuous controller hold. */
static VOID workRecovery(VOID)
{
    ULONG v, holds, revals;
    CHECK(hcdRetrySeconds(0)==0 && hcdRetrySeconds(1)==1);
    CHECK(hcdRetrySeconds(10)==1 && hcdRetrySeconds(11)==2);
    CHECK(hcdRetrySeconds(0xFFFFFFFFUL)==0xFFFFUL);
    arm(); Locked=1; holds=Holds;
    CHECK(XhciRetryCommitLocked(&Core,&v)==1 && Locked && Holds==holds);
    CHECK(v==Status && Core.Hc.Retry.Burst && Core.Hc.Retry.Tries==1);
    CHECK(Core.Hc.RecoveryRequested==1 && Core.Hc.RecoveryFailuresConsecutive==0);
    Core.ResumePhase=XHCI_RETRY_RESUME_FAILED; Core.Hc.Retry.ResumeFailed=1;
    Core.MarkGen=17;
    XhciRetryRecoverEndLocked(&Core,1,0);
    CHECK(Core.ResumePhase==XHCI_RETRY_RESUME_RUNNING && Core.MarkGen==18);
    CHECK(!Core.Hc.Retry.ResumeFailed && !Core.Hc.Retry.Burst);
    XhciRetryRecoverEndLocked(&Core,1,0);
    CHECK(Core.MarkGen==18 && Core.Hc.Retry.TriesRecovered==1 && !Bad);
    Locked=0;
    arm(); Locked=1; Core.Hc.Retry.Burst=1; Core.Hc.Retry.BurstAttempts=3;
    XhciRetryRecoverEndLocked(&Core,0,1);
    CHECK(Core.Hc.Retry.State==XHCI_RETRY_WATCHING && !Core.Hc.Retry.Burst);
    CHECK(Core.Hc.Retry.LastBurstAttempts==3 && !Bad); Locked=0;
    arm(); Locked=1; Status=0xFFFFFFFFUL; revals=Revals;
    CHECK(XhciRetryCommitLocked(&Core,&v)==0 && Revals==revals);
    CHECK(Core.Hc.Retry.SkipOnes==1 && !Core.Hc.Retry.Burst && !Bad); Locked=0;
    arm(); Locked=1; Core.Hc.HcInfoStatus=1; Reval=XHCI_RETRY_REVAL_DIFFERENT;
    CHECK(XhciRetryCommitLocked(&Core,&v)==0);
    CHECK(Core.Hc.Retry.SkipLayout==1 && !Core.Hc.Retry.Burst && !Bad); Locked=0;
    arm(); Locked=1; Core.Hc.HcInfoStatus=1; Reval=XHCI_RETRY_REVAL_FAILED;
    CHECK(XhciRetryCommitLocked(&Core,&v)==0 && !Core.Hc.Retry.Burst && !Bad); Locked=0;
    arm(); Locked=1; Facts.Powered=0; revals=Reads;
    CHECK(XhciRetryCommitLocked(&Core,&v)==0 && Reads==revals);
    CHECK(!Core.Hc.Retry.Burst && !Bad); Locked=0;
#if defined(XHCI_FLAVOUR_QEMU)
    arm(); Locked=1; HookHeld=1; revals=Reads;
    CHECK(XhciRetryCommitLocked(&Core,&v)==0 && Reads==revals && !Bad); Locked=0;
    arm(); Locked=1; HookOnes=1; revals=Revals;
    CHECK(XhciRetryCommitLocked(&Core,&v)==0 && Revals==revals);
    CHECK(Core.Hc.Retry.SkipOnes==1 && !Bad); Locked=0;
#endif
    reset(); Core.Hc.Retry.CleanPending=1; Core.Hc.ControllerFailed=0;
    Core.Hc.Flags|=XHCI_EXT_FLAG_INITIALIZED; Facts.WindowLive=0;
    XhciRetryThreadStep(&Core);
    CHECK(Core.Hc.Retry.CleanArmed && !Bad);
    Core.Hc.Tol.Clock=Core.Hc.Retry.CleanTicks;
    XhciRetryThreadStep(&Core);
    CHECK(Core.Hc.Retry.BackoffEnds==1 && !Core.Hc.Retry.CleanPending && !Bad);
    arm(); Facts.MessageLost=1;
    XhciRetryThreadStep(&Core);
    CHECK(Core.Hc.Retry.State==XHCI_RETRY_EXCLUDED && !Bad);
}
/* Host test entry; no locks held. */
int main(void)
{
    ULONG i, value, tries, nextS;
    reset();
    CHECK(Core.Hc.Retry.Value == 5 && Core.Hc.Retry.State == XHCI_RETRY_WATCHING);
    for (i=0;i<XHCI_MAX_ROOT_PORTS;i++) CHECK(Core.RetrySweep[i] == XHCI_RETRY_NOT_SAMPLED);
    RdcuXhciRetrySetup((RDCU_CTL *)&Core, 1, 0, 1);
    CHECK(Core.Hc.Retry.State == XHCI_RETRY_OFF);
    RdcuXhciRetrySetup((RDCU_CTL *)&Core, 1, 600, 10);
    CHECK(Core.Hc.Retry.Value == 600 && !Core.RetryHaveLast && !Core.RetryBreak);
    Locked=1;
    CHECK(RdcuXhciRetryStatusLocked((RDCU_CTL *)&Core,&value,&tries,&nextS)==0);
    CHECK(value==600 && tries==0 && nextS==XHCI_RETRY_NEXT_NONE);
    Locked=0;
    reset();
    CHECK(XhciRetrySweep(&Core, 10)==0);
    CHECK(SeenMask==10 && Samples==2 && !Locked && !Bad);
    CHECK(Core.RetryHaveLast && Core.RetryLast==10);
#if defined(XHCI_FLAVOUR_QEMU)
    CHECK(Hooks==5);
#else
    CHECK(Hooks==0);
#endif
    CHECK(Core.RetrySweep[1]==XHCI_RETRY_NOT_SAMPLED);
    reset(); RejectAt=3; CHECK(XhciRetrySweep(&Core,10)==0);
    CHECK(SeenMask==2 && Samples==0 && !Core.RetryHaveLast && Breaks==2 && !Bad);
    reset(); ChangeAt=3; CHECK(XhciRetrySweep(&Core,10)==0);
    CHECK(SeenMask==2 && Samples==0 && !Core.RetryHaveLast && !Bad);
    reset(); OnesAt=3; CHECK(XhciRetrySweep(&Core,10)==0);
    CHECK(Core.Hc.Retry.SampleOff && Core.Hc.Retry.SampleOffPort==3 && Samples==0 && !Bad);
    reset(); Status=0xFFFFFFFFUL; CHECK(XhciRetrySweep(&Core,10)==0);
    CHECK(SeenMask==0 && Core.Hc.Retry.SampleOff && Samples==0 && !Bad);
    reset(); Command=XHCI_USBCMD_HCRST; CHECK(XhciRetrySweep(&Core,10)==0);
    CHECK(SeenMask==0 && !Core.RetryHaveLast && !Bad);
    reset(); CHECK(XhciRetrySweep(&Core,10)==0);
    Feeds=Breaks=Samples=0; CHECK(XhciRetrySweep(&Core,100)==0);
    CHECK(Breaks==2 && Samples==2 && FeedKind[0]==0 && FeedKind[1]==1 && FeedPort[0]==FeedPort[1] && !Bad);
    XhciRetryBreakAll(&Core,101); CHECK(!Core.RetryHaveLast && !Locked && !Bad);
    reset(); Reval=XHCI_RETRY_REVAL_DIFFERENT;
    CHECK(XhciRetrySweep(&Core,10)==0);
    CHECK(Reads==0 && Breaks==2 && !Core.RetryHaveLast && !Locked && !Bad);
    reset(); Reval=XHCI_RETRY_REVAL_FAILED;
    CHECK(XhciRetrySweep(&Core,10)==0);
    CHECK(Reads==0 && Breaks==2 && !Core.RetryHaveLast && !Locked && !Bad);
    reset(); Core.Hc.PortMap.Class[2]=0; Connected=1;
    CHECK(XhciRetrySweep(&Core,10)==0);
    Connected=0;
    for (i=11;i<12+XHCI_TOL_STABLE_DISC_TICKS;i++) {
        value=XhciRetrySweep(&Core,i);
        CHECK(value==(i==11+XHCI_TOL_STABLE_DISC_TICKS ? 1UL : 0UL));
    }
    CHECK(Core.Hc.Retry.Episodes==1 && Core.Hc.Retry.LastEpisodePort==1);
    CHECK(PortNotes==1 && PortNote==0x100 && !Locked && !Bad);
    Core.Hc.Retry.Episodes=0xFFFFFFFFUL; Connected=1;
    for (;i<13+2*XHCI_TOL_STABLE_DISC_TICKS;i++)
        value=XhciRetrySweep(&Core,i);
    CHECK(value==1 && Core.Hc.Retry.Episodes==0xFFFFFFFFUL);
    CHECK(PortNotes==2 && PortNote==0x101 && !Locked && !Bad);
    reset(); CHECK(ValueNote==5);
    RdcuXhciRetrySetup((RDCU_CTL *)&Core,XHCI_TOL_RETRY_DWORD,600,1);
    CHECK(ValueNote==(0x80000000UL | (600UL<<16) | 600UL));
    RdcuXhciRetrySetup((RDCU_CTL *)&Core,XHCI_TOL_RETRY_OTHER_TYPE,7,1);
    CHECK(ValueNote==(0x40000000UL | (7UL<<16) | 5UL));
    RdcuXhciRetrySetup((RDCU_CTL *)&Core,XHCI_TOL_RETRY_DWORD,20000,1);
    CHECK(ValueNote==(0x80000000UL | (16383UL<<16) | 5UL) && !Bad);
    inputs(); workRecovery();
    printf("test_xhci_retryburst: %lu checks, %lu failures\n", Checks, Fails);
    return Fails != 0;
}
