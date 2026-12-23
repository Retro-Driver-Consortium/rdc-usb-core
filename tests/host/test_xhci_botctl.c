/*
 * Bulk-Only portable inputs (record 0079 step 1).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include <string.h>
#include "fakehost.h"
#ifndef XHCI_BOTCTL_C_PATH
#define XHCI_BOTCTL_C_PATH "../../src/xhci/xhci_botctl.c"
#endif
#include XHCI_BOTCTL_C_PATH

static RDCU_BOOL SlowIdle = RDCU_TRUE;

/* The configuration queue's token model is covered by its own suite. */
RDCU_BOOL XhciCfgQueueIdleLocked(PHCD_USB_DEVICE dev)
{
    (void)dev;
    return SlowIdle;
}

static XHCI_CORE Core;
static RDCU_HOST Host;
static int Checks, Fails;
#define CHECK(c) check((c) != 0, __LINE__)

static void check(int condition, int line)
{
    Checks++;
    if (!condition) {
        Fails++;
        printf("FAIL %d\n", line);
    }
}
static ULONG CoreIdle = 1;
/* Context: deferred/work; controller lock held; never waits. */
ULONG HcdIoDeviceIdleLocked(PHCD_USB_DEVICE dev)
{
    (void)dev;
    CHECK(FhCtlHeld());
    return CoreIdle;
}
/* Context: any; no lock needed; record conversion only. */
RDCU_DEV *RdcuXhciDevHandle(PHCD_USB_DEVICE dev)
{
    return (RDCU_DEV *)dev->Host;
}
/* A transport fake: publishes under the real lock, retires only from
   drain, and writes the same scratch a controller would write. */
static HCD_USB_DEVICE MediumDev;
static HCD_PIPE MediumIn, MediumOut;
static UCHAR Scratch[HCD_SCRATCH_BYTES];
static ULONG Mode, Pending, Commands, Transfers, Resets, Replays, ReplayOk;
static ULONG Unpaused, Released, Op, Tag, Wanted, TurCount, ClockTicks;
static ULONG Reject, NeverDone, BadCsw, ShortData, DelayEach, Read16;
static ULONG Block, Page, SerialByte, LastByte, Rmb, ReadError, LbaReads;
static ULONG VpdStall, Vpd83, Blank80, VpdMalformed, NoVpd, UsbShort, UsbStall;
static ULONG HaltClears, RecoveryCommands, Large83, StoppedAscq;
/* Context: work; no lock held; the tolerance clock can intentionally stall. */
ULONG HcdTolNow(struct _HCD_CONTROLLER *hc) { (void)hc; return ClockTicks; }
/* Context: work; no lock held. */
ULONG XhciTdSizeFormOf(ULONG version) { (void)version; return 0; }
/* Context: work; controller lock held. */
ULONG XhciXferSubmitNormal(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
    const XHCI_NORMAL_REQUEST *req, ULONG in, PXHCI_TRANSFER transfer,
    PVOID parameter, XHCI_TRB *trbs, ULONG count)
{
    ULONG at, n, i;
    UCHAR *s;
    (void)queue; (void)ring; (void)transfer; (void)parameter;
    (void)trbs; (void)count;
    CHECK(FhCtlHeld() && !FhSerialHeld());
    CHECK(req->PacketAlign == 1 && req->MaxPacketSize == 1024 &&
          req->MaxBurstSize == 15);
    Transfers++;
    if (Reject) { return XHCI_XFER_BUSY; }
    at = req->SgList->SgElement[0].SgPhysicalAddressLo - Core.ScratchPa;
    CHECK(at + req->TransferLength <= sizeof(Scratch));
    s = Scratch + at;
    n = req->TransferLength;
    if (!in) {
        Op = s[15]; Page = s[17]; Tag = (ULONG)s[4] | ((ULONG)s[5]<<8) |
             ((ULONG)s[6]<<16) | ((ULONG)s[7]<<24);
        Wanted = (ULONG)s[8] | ((ULONG)s[9]<<8);
        Commands++;
        if (Op == XHCI_BOT_OP_TEST_UNIT_READY) { TurCount++; }
    } else if (at == HCD_BOT_AT_CSW) {
        for (i=0; i<n; i++) { s[i]=0; }
        s[0]=0x55; s[1]=0x53; s[2]=0x42; s[3]=0x53;
        for (i=0; i<4; i++) { s[4+i]=(UCHAR)(Tag>>(i*8)); }
        if (BadCsw==1) { s[4]++; }
        if (BadCsw==2) { s[11]=1; }
        if (ShortData) { s[8]=(UCHAR)Wanted; }
        s[12]=(UCHAR)((Op == XHCI_BOT_OP_TEST_UNIT_READY &&
            (Mode == 8 || Mode == 7 || Mode == 1 || Mode == 4 || (Mode == 5 && TurCount==1) ||
             (Mode == 2 && TurCount <= 4) ||
             (Mode == 3 && TurCount <= 5))) ? 1 : 0);
        if (Op == 0x12 && Page == 0x80 && VpdStall) {
            s[12]=1;
        }
        if (Op == 0x28 && ReadError) { s[12]=1; }
        if (BadCsw==3) { s[12]=2; }
        if (BadCsw==4) { n=12; }
    } else {
        for (i=0; i<n; i++) { s[i]=0; }
        if (Op == XHCI_BOT_OP_REQUEST_SENSE) {
            s[0]=0x70; s[7]=10;
            s[2]=(UCHAR)(Mode==1 || Mode==8 ? 2 : Mode==4 || Mode==5 ? 2 : 6);
            s[12]=(UCHAR)(Mode==1 ? 0x3A : Mode==4 || Mode==5 || Mode==8 ? 4 : Mode==7 ? 0x28 : 0x29);
            s[13]=(UCHAR)(Mode==4 || Mode==5 ? 1 : Mode==8 ? StoppedAscq : 0);
            if (VpdStall && HaltClears) { s[2]=5; s[12]=0x24; s[13]=0; }
        } else if (Op == XHCI_BOT_OP_READ_CAPACITY10) {
            if (Read16) { s[0]=s[1]=s[2]=s[3]=0xFF; }
            else { s[3]=(UCHAR)(Mode==6 ? 43 : 42); }
            s[6]=(UCHAR)(Block>>8); s[7]=(UCHAR)Block;
        } else if (Op == XHCI_BOT_OP_SERVICE_IN16) {
            s[7]=42; s[10]=(UCHAR)(Block>>8); s[11]=(UCHAR)Block;
        } else if (Op == 0x12) {
            s[1]=(UCHAR)Page;
            if (Page==0x80 || Page==0x83) {
                s[3]=(UCHAR)(Page==0x83 && Large83 ? 252 : 1);
                if (VpdMalformed) { s[3]=2; n=5; }
                s[4]=(UCHAR)(Page==0x80 && Blank80 ? ' ' : SerialByte);
            } else if (Wanted != 36) {
                s[3]=(UCHAR)(NoVpd ? 0 : Vpd83 ? 2 : 1);
                s[4]=0x80;
                s[5]=0x83;
            } else {
                s[1]=(UCHAR)(Rmb ? 0x80 : 0);
                s[4]=31;
            }
        } else if (Op == 0x28) {
            LbaReads++;
            s[n-1]=(UCHAR)LastByte;
        }
    }
    MediumDev.BotXfer.BytesTransferred = n;
    MediumDev.BotXfer.UsbdStatus = XHCI_USBD_STATUS_SUCCESS;
    if (in && at == HCD_BOT_AT_DATA && Op == 0x12 && Page == 0x80 && VpdStall) {
        MediumIn.Halted=1;
        MediumDev.BotXfer.BytesTransferred=0;
        MediumDev.BotXfer.UsbdStatus = XHCI_USBD_STATUS_STALL_PID;
    }
    Pending=1;
    return XHCI_XFER_OK;
}
/* Context: work; controller lock held. */
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{ (void)ext; (void)slot; (void)value; CHECK(FhCtlHeld()); }
/* Context: work; no lock held; drain is never called from either hold. */
ULONG HcdDrainPending(struct _HCD_CONTROLLER *hc)
{
    RDCU_TOKEN token;
    (void)hc; CHECK(!FhCtlHeld() && !FhSerialHeld());
    ClockTicks += DelayEach;
    if (Pending && !NeverDone) {
        token=RdcuSvcCtlLock(&Host);
        XhciBotXferRetired(&Core,&MediumDev);
        RdcuSvcCtlUnlock(&Host,token);
        Pending=0;
    }
    return 0;
}
/* Context: work; no lock held. */
VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG why, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext; (void)slot; (void)port; (void)extra;
    CHECK(!FhCtlHeld() && why==XHCI_WHY_BOT_XFER); Resets++;
}
/* Context: work; no lock held. */
VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{ (void)ext; (void)label; (void)value; }
/* Context: work; no lock held; replay must leave the pipes paused. */
ULONG HcdCfgResumeReplay(PXHCI_CORE core, PHCD_USB_DEVICE dev, ULONG unique)
{ (void)core; (void)dev; CHECK(unique==HCD_REPLAY_HOLD && !FhCtlHeld());
  Replays++; return ReplayOk; }
/* Context: work; serial hold then controller lock held. */
VOID HcdIoPipeUnpauseLocked(PHCD_PIPE pipe)
{ CHECK(FhCtlHeld()); if (pipe->Paused) { pipe->Paused--; } Unpaused++; }
/* Context: work; no lock held; publication is over before any release. */
VOID HcdIoPipeRelease(PXHCI_CORE core, PHCD_PIPE pipe)
{ (void)core; (void)pipe; CHECK(!FhCtlHeld() && !FhSerialHeld());
  CHECK(!MediumDev.BotLatch && !MediumDev.BotKeeping &&
        XhciBotKeepable(&MediumDev.Bot)); Released++; }
/* Context: powered work, no locks held. Probe control uses the same DMA. */
ULONG HcdBotProbeControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev, UCHAR type,
                         UCHAR request, USHORT value, USHORT index,
                         ULONG length, ULONG limit, PULONG bytes)
{
    (void)hc; (void)dev;
    CHECK(limit && !FhCtlHeld());
    *bytes = 0;
    if (request == 1) {
        CHECK(type == 2 && !length && MediumIn.Halted);
        HaltClears++;
    } else {
        CHECK(type == 0x80 && request == 6 && value == 0x0301 && index == 0x0409);
        if (UsbStall) {
            MediumDev.Ep0Halted = 1;
            return HCD_CTL_STALLED;
        }
        Scratch[0]=(UCHAR)(UsbShort ? 6 : 4);
        Scratch[1]=3; Scratch[2]='U'; Scratch[3]=0;
        *bytes=4;
    }
    return HCD_CTL_DONE;
}

/* Context: powered work, no locks held. */
ULONG HcdBotProbeCommand(PXHCI_CORE hc, const XHCI_TRB *trb, ULONG limit)
{
    (void)hc; (void)trb;
    CHECK(limit && HaltClears && MediumIn.Halted && !FhCtlHeld());
    RecoveryCommands++;
    return 1;
}

/* Context: powered work, no locks held. */
ULONG HcdEnumBotCaptureEligible(PXHCI_CORE hc, PHCD_PORT p)
{ (void)hc; return p->Device == &MediumDev; }

/* Context: controller lock held. */
VOID HcdIoPipePauseLocked(PHCD_PIPE pipe)
{ CHECK(FhCtlHeld()); pipe->Paused++; }

/* Context: any; the fake has no DMA ring. */
ULONG XhciRingDequeuePA(const XHCI_RING *ring)
{ (void)ring; return 0x1000; }
ULONG XhciRingDequeueCycle(const XHCI_RING *ring)
{ (void)ring; return 1; }

/* Context: work, no locks held. */
ULONG XhciTrbResetEndpoint(XHCI_TRB *trb, ULONG slot, ULONG ep, ULONG preserve)
{ (void)trb; (void)slot; (void)ep; (void)preserve; return XHCI_RING_OK; }
ULONG XhciTrbSetTrDequeue(XHCI_TRB *trb, ULONG slot, ULONG ep, ULONG pa, ULONG dcs)
{ (void)trb; (void)slot; (void)ep; (void)pa; (void)dcs; return XHCI_RING_OK; }

/* Context: work; no lock held. */
static void mediumRig(void)
{
    CHECK(FhViolations()==0);
    FhReset(); FhHostInit(&Host); FhSetContext(FH_CTX_WORK);
    memset(&Core,0,sizeof(Core)); Core.Host=&Host;
    RdcuSvcEventInit(&Host,&Core.XferDoneEvent,RDCU_EVENT_NOTIFICATION);
    memset(&MediumDev,0,sizeof(MediumDev));
    memset(&MediumIn,0,sizeof(MediumIn)); memset(&MediumOut,0,sizeof(MediumOut));
    Core.ScratchVa=Scratch; Core.ScratchPa=0x10000;
    MediumDev.BotDciIn=3; MediumDev.BotDciOut=4; MediumDev.Location=1;
    MediumDev.Pipes[3]=&MediumIn; MediumDev.Pipes[4]=&MediumOut;
    MediumDev.BotRecorded.Cap.Kind=XHCI_BOT_CAP_SIZE;
    MediumDev.BotRecorded.Cap.LastLbaLo=42; MediumDev.BotRecorded.Cap.BlockLength=512;
    MediumIn.MaxPacketSize=MediumOut.MaxPacketSize=1024;
    MediumIn.Ep.MaxBurstSize=MediumOut.Ep.MaxBurstSize=15;
    Core.Hc.PacketAlign=1;
    Mode=Pending=Commands=Transfers=Resets=Replays=Unpaused=Released=0;
    Reject=NeverDone=BadCsw=ShortData=DelayEach=Read16=ClockTicks=TurCount=0;
    ReplayOk=CoreIdle=1;
    MediumDev.BotRecorded.Source=XHCI_BOT_ID_80H;
    MediumDev.BotRecorded.Length=1;
    MediumDev.BotRecorded.Serial[0]='A';
    memset(Scratch,0,512);
    MediumDev.BotRecorded.Crc=XhciBotBlockCrc(Scratch,512);
    VpdStall=Vpd83=Blank80=VpdMalformed=NoVpd=UsbShort=UsbStall=HaltClears=RecoveryCommands=0;
    Large83=0; StoppedAscq=2;
    Block=512; SerialByte='A'; LastByte=Rmb=ReadError=LbaReads=0;
}
/* Context: work, no lock held. Capture is on the live slot. */
static void captureRig(void)
{
    mediumRig();
    Core.ResumeKeepOn=1;
    Core.ResumeKeepBot=Core.BotSleepMask=XHCI_BOT_KEEP_STANDBY;
    Core.Ports[0].Device=&MediumDev;
    Core.Ports[0].ConnectGen=22;
    Core.BotSleepGen=14;
    MediumDev.SlotId=1;
    MediumDev.BotShape=1;
    MediumDev.Bot.State=XHCI_BOT_IDLE;
    MediumDev.DeviceDesc[16]=1;
    MediumDev.SerialLang=0x0409;
    MediumDev.BotRecorded.Source=0;
}

/* Context: work; no lock held. */
static void captured(void)
{
    XhciBotCaptureSleep(&Core);
    CHECK(MediumDev.BotRecorded.Source && MediumDev.BotFenced &&
          MediumDev.BotCaptureGen == 15 && MediumDev.BotCaptureConnect == 22);
    CHECK(XhciBotLatch(&Core,&MediumDev) && !XhciBotLatch(&Core,&MediumDev));
}

/* Context: work; no lock held. */
static void identityTests(void)
{
    ULONG i;
    UCHAR cbw[31];
    static const UCHAR inquiry[6] = {0x12, 0, 0, 0, 36, 0};
    static const UCHAR csw[13] = {0x55,0x53,0x42,0x53,1,0,0,0,36,0,0,0,0};
    static const ULONG blocks[] = {9, 512, 4096};
    static const UCHAR vector[] = "123456789";

    CHECK(XhciBotBlockCrc(vector,9)==0x8A1D76C4UL);
    for (i=0; i<sizeof(blocks)/sizeof(blocks[0]); i++) {
        captureRig();
        Block=blocks[i];
        captured();
        CHECK(XhciBotRestore(&Core,&MediumDev));
        CHECK(LbaReads == 2 && !Resets);
    }
    captureRig(); Block=4097; XhciBotCaptureSleep(&Core);
    CHECK(!XhciBotLatch(&Core,&MediumDev) && !LbaReads);
    captureRig(); Block=4096; captured(); LastByte=1;
    CHECK(!XhciBotRestore(&Core,&MediumDev));
    captureRig(); captured(); SerialByte='B';
    CHECK(!XhciBotRestore(&Core,&MediumDev));
    captureRig(); captured(); Rmb=1;
    CHECK(!XhciBotRestore(&Core,&MediumDev));
    captureRig(); captured(); Mode=6;
    CHECK(!XhciBotRestore(&Core,&MediumDev));
    captureRig(); captured(); Mode=7;
    CHECK(!XhciBotRestore(&Core,&MediumDev) && TurCount==2);
    captureRig(); captured(); ReadError=1;
    CHECK(!XhciBotRestore(&Core,&MediumDev));
    captureRig(); Mode=8; XhciBotCaptureSleep(&Core);
    CHECK(!XhciBotLatch(&Core,&MediumDev) &&
          MediumDev.BotCaptureWhy==XHCI_RKEEP_WHY_BOT_STOPPED && !LbaReads);
    XhciBotFinishSleep(&Core,&MediumDev);
    Core.ResumeKeepBot=0;
    XhciBotCaptureSleep(&Core);
    CHECK(MediumDev.BotCaptureWhy==XHCI_RKEEP_WHY_BOT_STATE);
    captureRig(); Mode=8; StoppedAscq=3; XhciBotCaptureSleep(&Core);
    CHECK(!XhciBotLatch(&Core,&MediumDev) &&
          MediumDev.BotCaptureWhy==XHCI_RKEEP_WHY_BOT_STOPPED && !LbaReads);
    captureRig(); NeverDone=1; XhciBotCaptureSleep(&Core);
    CHECK(!XhciBotLatch(&Core,&MediumDev) && Core.ScratchHeld==1 &&
          !Core.ScratchTainted && !Resets && MediumDev.BotProbeFault);
    captureRig(); Mode=1; captured();
    CHECK(XhciBotRestore(&Core,&MediumDev) && !LbaReads);
    captureRig(); Mode=1; captured(); Mode=0;
    CHECK(!XhciBotRestore(&Core,&MediumDev));
    captureRig(); captured(); Mode=1;
    CHECK(!XhciBotRestore(&Core,&MediumDev));
    captureRig(); VpdStall=1; captured();
    CHECK(HaltClears==1 && RecoveryCommands==2 && !MediumIn.Halted &&
          MediumDev.BotRecorded.Source==XHCI_BOT_ID_USB);
    CHECK(XhciBotRestore(&Core,&MediumDev) && HaltClears==2 &&
          RecoveryCommands==4 && XhciBotKeepable(&MediumDev.Bot));
    captureRig(); NoVpd=1; captured(); NoVpd=0;
    CHECK(!XhciBotRestore(&Core,&MediumDev));
    captureRig(); NoVpd=UsbShort=1; XhciBotCaptureSleep(&Core);
    CHECK(!XhciBotLatch(&Core,&MediumDev));
    captureRig(); NoVpd=UsbStall=1; XhciBotCaptureSleep(&Core);
    CHECK(!XhciBotLatch(&Core,&MediumDev) && !MediumDev.BotProbeFault &&
          !Core.ScratchHeld && MediumDev.Ep0Halted);
    /* The no-CSC restore finishes capture and leaves EP0 for normal recovery. */
    XhciBotFinishSleep(&Core,&MediumDev);
    CHECK(!MediumDev.BotFenced && !MediumDev.BotLatch &&
          !MediumDev.BotCapturePaused && !MediumIn.Paused && !MediumOut.Paused &&
          !MediumDev.Ep0Pipe.Paused && Released==3 && MediumDev.Ep0Halted);
    captureRig(); VpdMalformed=1; XhciBotCaptureSleep(&Core);
    CHECK(!XhciBotLatch(&Core,&MediumDev));
    captureRig(); Vpd83=Blank80=1; captured();
    CHECK(MediumDev.BotRecorded.Source==XHCI_BOT_ID_83H &&
          XhciBotRestore(&Core,&MediumDev));
    captureRig(); Vpd83=Blank80=Large83=1; captured();
    CHECK(MediumDev.BotRecorded.Source==XHCI_BOT_ID_USB &&
          XhciBotRestore(&Core,&MediumDev));
    captureRig();
    XhciBotBuildCbw(cbw,1,36,1,inquiry,sizeof(inquiry));
    XhciBotSubmit(&MediumDev.Bot,0,31,cbw);
    XhciBotComplete(&MediumDev.Bot,0,XHCI_BOT_XFER_OK,31,31,cbw);
    XhciBotSubmit(&MediumDev.Bot,1,36,NULL);
    XhciBotComplete(&MediumDev.Bot,1,XHCI_BOT_XFER_STALL,0,36,NULL);
    XhciBotClearHalt(&MediumDev.Bot,1,1);
    XhciBotSubmit(&MediumDev.Bot,1,13,NULL);
    XhciBotComplete(&MediumDev.Bot,1,XHCI_BOT_XFER_OK,13,13,csw);
    CHECK(XhciBotKeepable(&MediumDev.Bot) && !MediumIn.Halted);
    captured();
    CHECK(XhciBotRestore(&Core,&MediumDev));
    captureRig(); XhciBotCaptureSleep(&Core);
    XhciBotCaptureSleep(&Core);
    CHECK(!XhciBotLatch(&Core,&MediumDev) && LbaReads==1);
}

#if defined(XHCI_FLAVOUR_QEMU)
/* Context: work; no lock held. */
static void delayRequest(RDCU_HOST *host, void *context)
{ (void)context; host->RequestsIdleAnswer=RDCU_FALSE; }
#endif
/* Context: work; no lock held. */
static void mediumTests(void)
{
    ULONG i, n, moved;
    HCD_BOT_BUDGET a,b,c;
    RDCU_TOKEN token;
    mediumRig(); CHECK(XhciBotRestore(&Core,&MediumDev));
    CHECK(Replays==1 && Commands==6 && Transfers==17 && Resets==0);
    MediumDev.BotRecorded.Source=XHCI_BOT_ID_80H;
    i=Core.BotTag; XhciBotValues(&Core,1,1,0);
    CHECK(Core.BotTag==i && XhciBotRestore(&Core,&MediumDev) && Core.BotTag==i+6);
    /* Each controller owns its own serialized command tags. */
    { static XHCI_CORE other; memset(&other,0,sizeof(other));
      CHECK(other.BotTag==0 && Core.BotTag==12); }
    mediumRig(); Read16=1; CHECK(XhciBotRestore(&Core,&MediumDev));
    CHECK(Commands==7);
    for (i=1;i<=6;i++) {
        mediumRig(); Mode=i;
        if (i==1) { MediumDev.BotRecorded.Cap.Kind=XHCI_BOT_CAP_NO_MEDIUM;
                    MediumDev.BotRecorded.Crc=0; }
        CHECK(hcdBotMediumCheck(&Core,&MediumDev)==((i==1 || i==2 || i==5)?1UL:0UL));
        if (i==2) { CHECK(TurCount==5); }
        if (i==3) { CHECK(TurCount==5); }
        if (i==4) { CHECK(Host.Sleeps>=20 && Host.Sleeps<130); }
    }
    mediumRig(); MediumDev.BotRecorded.Cap.BlockLength=1024;
    CHECK(!hcdBotMediumCheck(&Core,&MediumDev));
    for (i=1;i<=4;i++) {
        mediumRig(); BadCsw=i; CHECK(!hcdBotMediumCheck(&Core,&MediumDev));
    }
    mediumRig(); ShortData=1; CHECK(!hcdBotMediumCheck(&Core,&MediumDev));
    mediumRig(); Core.ScratchHeld=1; CHECK(!hcdBotMediumCheck(&Core,&MediumDev) && !Transfers);
    mediumRig(); Core.ScratchTainted=1; CHECK(!hcdBotMediumCheck(&Core,&MediumDev) && !Transfers);
    mediumRig(); MediumDev.AdmitRefused=1;
    CHECK(!hcdBotMediumCheck(&Core,&MediumDev) && !Transfers && !Resets);
    mediumRig(); Reject=1; CHECK(!hcdBotMediumCheck(&Core,&MediumDev) && !Resets);
    mediumRig(); ReplayOk=0; CHECK(!XhciBotRestore(&Core,&MediumDev) && !Transfers);
    mediumRig(); NeverDone=1;
    CHECK(!hcdBotMediumCheck(&Core,&MediumDev));
    CHECK(Core.ScratchTainted && Resets==1 && MediumDev.BotXferArmed && Host.Sleeps==1000);
    mediumRig(); Mode=2; DelayEach=10;
    CHECK(!hcdBotMediumCheck(&Core,&MediumDev) && ClockTicks>=150 && Transfers<=15);
    mediumRig(); DelayEach=51;
    CHECK(!hcdBotMediumCheck(&Core,&MediumDev) && ClockTicks>=50);
    /* Every sleep of a successful restore cancels closed. */
    mediumRig(); CHECK(hcdBotMediumCheck(&Core,&MediumDev)); n=Host.Sleeps;
    for (i=1;i<=n;i++) {
        mediumRig(); Host.CancelAtSleep=(int)i;
        CHECK(!hcdBotMediumCheck(&Core,&MediumDev));
        CHECK(Core.ScratchTainted && Resets==1);
    }
    /* Becoming-ready sleep cancellation (after its five transfer polls). */
    mediumRig(); Mode=4; Host.CancelAtSleep=6;
    CHECK(!hcdBotMediumCheck(&Core,&MediumDev));
    CHECK(!Core.ScratchTainted && !Resets);
    mediumRig(); hcdBotBudgetStart(&Core,&a,15); b=a; c=a;
    CHECK(hcdBotSleep(&Core,10,&a,&b,&c) && a.Slept==10 && b.Slept==10 && c.Slept==10);
    CHECK(hcdBotSleep(&Core,10,&a,&b,&c) && a.Slept==15 && hcdBotBudgetSpent(&Core,&a));
    mediumRig(); hcdBotBudgetStart(&Core,&a,100); ClockTicks=1;
    CHECK(hcdBotBudgetSpent(&Core,&a));
    mediumRig(); hcdBotBudgetStart(&Core,&a,100); Host.CancelAtSleep=1;
    CHECK(!hcdBotSleep(&Core,10,&a,NULL,NULL) && a.Slept==0);
    for (i=0;i<8;i++) {
        mediumRig(); MediumDev.BotLatch=MediumDev.BotKeeping=1;
        if (i==1) { Host.SerialUnique=RDCU_FALSE; }
        if (i==2) { Host.RequestsIdleAnswer=RDCU_FALSE; }
        if (i==3) { CoreIdle=0; }
        if (i==4) { MediumDev.BotLatch=0; }
        if (i==5) { MediumDev.BotXferArmed=1; }
        if (i==6) { Core.PortCycle[0]=1; }
        if (i==7) { SlowIdle=RDCU_FALSE; }
        CHECK(XhciBotReopen(&Core,&MediumDev)==(i==0?1UL:0UL));
        CHECK(Unpaused==(i==0?3UL:0UL) && Released==(i==0?3UL:0UL));
        CHECK(!MediumDev.BotLatch && !MediumDev.BotKeeping &&
              Host.SerialHolds==1 && Host.SerialUnholds==1 && FhViolations()==0);
        SlowIdle=RDCU_TRUE;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    mediumRig(); MediumDev.BotLatch=1; Core.QemuBotDelayMs=1;
    Host.WaitHook=delayRequest;
    CHECK(!XhciBotReopen(&Core,&MediumDev) && !Unpaused && !Released);
    mediumRig(); MediumDev.BotLatch=1; Core.QemuBotDelayMs=1; Host.CancelAtSleep=1;
    CHECK(!XhciBotReopen(&Core,&MediumDev) && !Host.SerialHolds && !Unpaused);
#endif
    mediumRig(); hcdBotBudgetStart(&Core,&a,100);
    CHECK(!hcdBotXfer(&Core,&MediumDev,&MediumIn,
        HCD_SCRATCH_CONTROL_BYTES,1,1,&a,&a,NULL,&moved) && !Transfers);
    Core.ScratchPa=0xFFFFFFF0UL;
    CHECK(!hcdBotXfer(&Core,&MediumDev,&MediumIn,32,1,1,&a,&a,NULL,&moved) && !Transfers);
    mediumRig(); Core.ResumeKeepOn=0; MediumDev.BotXferArmed=1;
    token=RdcuSvcCtlLock(&Host); XhciBotXferRetired(&Core,&MediumDev);
    RdcuSvcCtlUnlock(&Host,token);
    CHECK(!MediumDev.BotXferArmed && MediumDev.BotXferDone && FhViolations()==0);
    CHECK(RdcuSvcEventWait(&Host,&Core.XferDoneEvent,0)==RDCU_WAIT_SIGNALLED);
}

static int Published;
static RDCU_U32 WantEnabled, WantMask, WantSleep;
/* Context: work after unlock; takes no lock. Verify publication is done
   at the first instant another holder could enter. */
static void published(RDCU_HOST *host, void *context)
{
    (void)context;
    CHECK(host == &Host && !FhCtlHeld());
    CHECK(Core.ResumeKeepOn == WantEnabled && Core.ResumeKeepBot == WantMask &&
          Core.BotSleepMask == WantSleep);
    Published++;
}
/* Context: work; no lock held; observers take the controller lock. */
static void observers(void)
{
    static HCD_USB_DEVICE dev;
    static HCD_PIPE pin, pout;
    RDCU_XHCI_BOT_BYTES snap;
    RDCU_XFER x;
    RDCU_TOKEN token;
    UCHAR cbw[31], csw[13], cdb[16], cap[32], setup[8];
    ULONG i, events;
    static UCHAR config[] = { 9,2,32,0,1,1,0,0x80,50,
        9,4,0,0,2,8,6,0x50,0, 7,5,0x81,2,0,2,0, 7,5,2,2,0,2,0 };
    memset(&dev, 0, sizeof(dev));
    memset(&pin, 0, sizeof(pin));
    memset(&pout, 0, sizeof(pout));
    memset(&snap, 0, sizeof(snap));
    memset(&x, 0, sizeof(x));
    memset(cdb, 0, sizeof(cdb));
    memset(cap, 0, sizeof(cap));
    memset(setup, 0, sizeof(setup));
    pin.Dci = 3; pout.Dci = 4;
    pin.EndpointAddress = 0x81; pout.EndpointAddress = 2;
    pin.TransferType = pout.TransferType = XHCI_PIPE_XFER_BULK;
    dev.Pipes[3] = &pin; dev.Pipes[4] = &pout;
    dev.BotShape = 1; dev.BotDciIn = 3; dev.BotDciOut = 4;
    Core.ResumeKeepOn = 1; Core.ResumeKeepBot = 1;
    dev.Config = config; dev.ConfigLength = sizeof(config); dev.ConfigValue = 1;
    dev.BotShape = 0;
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_SELECT_CONFIG, NULL, 0);
    CHECK(dev.BotConfigured && dev.BotShape && dev.BotDciIn == 3 &&
          dev.BotDciOut == 4 && dev.Bot.State == XHCI_BOT_SYNC);
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_SELECT_IFACE, NULL, 0);
    CHECK(dev.BotShape && dev.Bot.State == XHCI_BOT_SYNC);
    pin.Streams = (PVOID)1;
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_SELECT_IFACE, NULL, 0);
    CHECK(!dev.BotShape && dev.Bot.State == XHCI_BOT_UNKNOWN);
    pin.Streams = NULL;
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_SELECT_CONFIG, NULL, 0);
    CHECK(dev.BotShape);
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_OTHER, NULL, 0);
    CHECK(dev.Bot.State == XHCI_BOT_UNKNOWN);
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_RESET_PORT, NULL, 0);
    CHECK(dev.Bot.State == XHCI_BOT_SYNC);
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_RESET_PORT, NULL, 3);
    CHECK(dev.Bot.State == XHCI_BOT_UNKNOWN);
    XhciBotPortReset(&dev.Bot);
    dev.Bot.State = XHCI_BOT_STATUS_STALL;
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_RESET_CLEAR, &pin, 0);
    CHECK(dev.Bot.State == XHCI_BOT_STATUS);
    XhciBotSlowEnd(&Core, &dev, RDCU_XHCI_BOT_EV_SELECT_CONFIG, NULL, 3);
    CHECK(dev.Bot.State == XHCI_BOT_UNKNOWN);
    XhciBotInit(&dev.Bot);
    XhciBotSelected(&dev.Bot, 1, 0);
    setup[0] = 0xA1; setup[1] = XHCI_BOT_REQ_MAX_LUN;
    XhciBotEnd(&Core, &dev, &dev.Ep0Pipe, &snap, 0, 1, 1, setup, cap, 1);
    CHECK(dev.Bot.MaxLun == 0 && snap.Observed == 1);
    events = dev.Bot.Events;
    XhciBotEnd(&Core, &dev, &dev.Ep0Pipe, &snap, 0, 1, 1, setup, cap, 1);
    CHECK(dev.Bot.Events == events);
    cdb[0] = XHCI_BOT_OP_READ_CAPACITY10;
    XhciBotBuildCbw(cbw, 42, 8, 1, cdb, 10);
    for (i = 0; i < 31; i++) { snap.Submit[i] = cbw[i]; }
    snap.SubmitBytes = 31; x.Length = 31; dev.BotLatch = 1;
    token = RdcuSvcCtlLock(&Host);
    XhciBotAdmit(&dev, &pout, &x, &snap);
    RdcuSvcCtlUnlock(&Host, token);
    CHECK(!dev.BotLatch && !snap.Observed && dev.Bot.State == XHCI_BOT_CBW_SENT);
    XhciBotEnd(&Core, &dev, &pout, &snap, 0, 31, 31, NULL, NULL, 0);
    CHECK(dev.Bot.State == XHCI_BOT_DATA);
    x.Length = 512;
    token = RdcuSvcCtlLock(&Host);
    XhciBotAdmit(&dev, &pin, &x, &snap);
    RdcuSvcCtlUnlock(&Host, token);
    cap[3] = 9; cap[6] = 2;
    XhciBotEnd(&Core, &dev, &pin, &snap, 0, 512, 8, NULL, cap, 8);
    CHECK(dev.Bot.Moved == 8 && dev.Bot.State == XHCI_BOT_STATUS);
    memset(csw, 0, sizeof(csw));
    csw[0] = 0x55; csw[1] = 0x53; csw[2] = 0x42; csw[3] = 0x53; csw[4] = 42;
    x.Length = 13;
    token = RdcuSvcCtlLock(&Host);
    XhciBotAdmit(&dev, &pin, &x, &snap);
    RdcuSvcCtlUnlock(&Host, token);
    XhciBotEnd(&Core, &dev, &pin, &snap, 0, 13, 13, NULL, csw, 13);
    CHECK(dev.Bot.State == XHCI_BOT_IDLE && dev.Bot.Cap.LastLbaLo == 9 &&
          dev.Bot.Cap.BlockLength == 512);
    /* Short or unreadable snapshots must not become readable zeroes. */
    for (i = 0; i < 2; i++) {
        XhciBotPortReset(&dev.Bot);
        snap.SubmitBytes = i ? 31 : 0; x.Length = 31;
        token = RdcuSvcCtlLock(&Host);
        XhciBotAdmit(&dev, &pout, &x, &snap);
        RdcuSvcCtlUnlock(&Host, token);
        if (!i) { CHECK(dev.Bot.State == XHCI_BOT_UNKNOWN); }
        XhciBotEnd(&Core, &dev, &pout, &snap, XHCI_BOT_XFER_CANCEL,
                     31, 0, NULL, NULL, 0);
        CHECK(dev.Bot.State == XHCI_BOT_UNKNOWN && snap.Observed);
    }
    XhciBotPortReset(&dev.Bot);
    token = RdcuSvcCtlLock(&Host);
    XhciBotAdmit(&dev, &pout, &x, &snap);
    RdcuSvcCtlUnlock(&Host, token);
    XhciBotEnd(&Core, &dev, &pout, &snap, 0, 31, 31, NULL, NULL, 0);
    x.Length = 8;
    token = RdcuSvcCtlLock(&Host);
    XhciBotAdmit(&dev, &pin, &x, &snap);
    RdcuSvcCtlUnlock(&Host, token);
    XhciBotEnd(&Core, &dev, &pin, &snap, 0, 8, 8, NULL, cap, 7);
    CHECK(dev.Bot.Flags & XHCI_BOT_F_STASH_BAD);
    CHECK(!FhCtlHeld() && FhViolations() == 0);
}

static HCD_USB_DEVICE LatchDev;
/* Context: work after unlock; no lock held. Capacity must already be recorded. */
static void latched(RDCU_HOST *host, void *context)
{
    (void)host; (void)context;
    CHECK(LatchDev.BotLatch && LatchDev.BotKeeping);
    CHECK(LatchDev.BotRecorded.Cap.LastLbaLo == 42 &&
          LatchDev.BotRecorded.Cap.BlockLength == 512);
    LatchDev.Bot.Cap.LastLbaLo = 99;
}
/* Context: work; no lock held; the real entries take the controller lock. */
static void latchTests(void)
{
    ULONG i, mask;
    Host.RequestsIdleAnswer = RDCU_TRUE;
    memset(&LatchDev, 0, sizeof(LatchDev));
    LatchDev.Location = 33;
    LatchDev.BotShape = 1;
    LatchDev.Bot.State = XHCI_BOT_IDLE;
    LatchDev.Bot.MaxLun = 0;
    LatchDev.Bot.Cap.Kind = XHCI_BOT_CAP_SIZE;
    LatchDev.Bot.Cap.LastLbaLo = 42;
    LatchDev.Bot.Cap.BlockLength = 512;
    for (mask = 0; mask < 4; mask++) {
        XhciBotValues(&Core, 1, mask, 0);
        for (i = 0; i < 3; i++) {
            XhciBotSleepClass(&Core, i);
            CHECK(XhciBotFlags(&Core, &LatchDev) ==
                ((mask & i) ? (XHCI_RKEEP_F_BOT_ON | XHCI_RKEEP_F_BOT |
                               XHCI_RKEEP_F_BOT_SYNC) : 0));
        }
    }
    XhciBotValues(&Core, 0, 3, 0);
    CHECK(XhciBotFlags(&Core, &LatchDev) == 0);
    XhciBotValues(&Core, 1, 3, 0);
    XhciBotSleepClass(&Core, 1);
    LatchDev.BotShape = 0;
    CHECK(XhciBotFlags(&Core, &LatchDev) == XHCI_RKEEP_F_BOT_ON);
    CHECK(!XhciBotLatch(&Core, &LatchDev));
    LatchDev.BotShape = 1; LatchDev.Bot.State = XHCI_BOT_UNKNOWN;
    CHECK(XhciBotFlags(&Core, &LatchDev) ==
          (XHCI_RKEEP_F_BOT_ON | XHCI_RKEEP_F_BOT));
    CHECK(!XhciBotLatch(&Core, &LatchDev));
    LatchDev.Bot.State = XHCI_BOT_IDLE;
    CoreIdle = 0;
    CHECK(!XhciBotLatch(&Core, &LatchDev));
    CoreIdle = 1;
    /* Independently exercise either host-owned reason for a false fact. */
    for (i = 0; i < 2; i++) {
        Host.RequestsIdleAnswer = RDCU_FALSE;
        CHECK(!XhciBotLatch(&Core, &LatchDev));
    }
    Host.RequestsIdleAnswer = RDCU_TRUE;
    Core.PortCycle[1] = 1;
    CHECK(!XhciBotLatch(&Core, &LatchDev));
    Core.PortCycle[1] = 0; Core.PortRepresent[1] = 1;
    CHECK(!XhciBotLatch(&Core, &LatchDev));
    Core.PortRepresent[1] = 0;
    LatchDev.Location = 0;
    CHECK(!XhciBotLatch(&Core, &LatchDev));
    LatchDev.Location = HCD_PORT_COUNT + 1;
    CHECK(!XhciBotLatch(&Core, &LatchDev));
    LatchDev.Location = 33;
    CHECK(!LatchDev.BotLatch && !LatchDev.BotKeeping);
    Core.Ports[32].Device=&LatchDev;
    LatchDev.BotLatch=LatchDev.BotFenced=1;
    LatchDev.BotRecorded.Cap=LatchDev.Bot.Cap;
    LatchDev.BotRecorded.Source=XHCI_BOT_ID_80H;
    LatchDev.BotCaptureGen=Core.BotSleepGen;
    SlowIdle = RDCU_FALSE;
    CHECK(!XhciBotLatch(&Core, &LatchDev));
    SlowIdle = RDCU_TRUE;
    FhCtlUnlockHook = latched;
    CHECK(XhciBotLatch(&Core, &LatchDev));
    CHECK(LatchDev.BotRecorded.Cap.LastLbaLo == 42 && LatchDev.Bot.Cap.LastLbaLo == 99);
    CHECK(FhViolations() == 0);
}

/* Context: work; no lock held on entry. */
int main(void)
{
    RDCU_U32 mask, enabled;
    RDCU_TOKEN token;
    FhReset();
    FhHostInit(&Host);
    FhSetContext(FH_CTX_WORK);
    Core.Host = &Host;
    for (mask = 0; mask <= 3; mask++) {
        for (enabled = 0; enabled <= 1; enabled++) {
            WantEnabled = enabled;
            WantMask = mask;
            WantSleep = Core.BotSleepMask;
            FhCtlUnlockHook = published;
            XhciBotValues(&Core, enabled, mask, 123);
            CHECK(Core.ResumeKeepOn == enabled);
            CHECK(Core.ResumeKeepBot == mask);
            CHECK(!FhCtlHeld());
#if defined(XHCI_FLAVOUR_QEMU)
            CHECK(Core.QemuBotDelayMs == 123);
#endif
        }
        WantSleep = mask;
        FhCtlUnlockHook = published;
        XhciBotSleepClass(&Core, mask);
        CHECK(Core.BotSleepMask == mask);
        CHECK(!FhCtlHeld());
    }
    CHECK(Published == 12);
    /* A start reset must be followed by the resolved inputs again. */
    memset(&Core, 0, sizeof(Core));
    Core.Host = &Host;
    XhciBotValues(&Core, 1, 2, 0);
    CHECK(Core.ResumeKeepOn == 1 && Core.ResumeKeepBot == 2);
    XhciBotSleepClass(RDCU_NULL, 1);
    XhciBotValues(RDCU_NULL, 0, 0, 0);
    CHECK(Core.ResumeKeepOn == 1 && Core.ResumeKeepBot == 2);
    CHECK(FhViolations() == 0);
    token = RdcuSvcCtlLock(&Host);
    CHECK(RdcuSvcDevRequestsIdle(&Host, RDCU_NULL));
    Host.RequestsIdleAnswer = RDCU_FALSE;
    CHECK(!RdcuSvcDevRequestsIdle(&Host, RDCU_NULL));
    RdcuSvcCtlUnlock(&Host, token);
    CHECK(FhViolations() == 0);
    CHECK(sizeof(RDCU_XHCI_BOT_BYTES) == 80);
    CHECK(RDCU_XFER_XHCI_BOT != RDCU_XFER_XHCI_USBD);
    observers();
    latchTests();
    mediumTests();
    identityTests();
    printf("test_xhci_botctl: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
