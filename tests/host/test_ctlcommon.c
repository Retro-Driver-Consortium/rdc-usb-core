/*
 * test_ctlcommon.c - src/common's contract build on the fake host of the
 * contract (design record 0056, step 5b; section 9): the shared layer's
 * part of the entries (src/common/rdcuctl.c) and the units it serves
 * (usbxfer.c, usbenum.c, usbhub.c, usbclass.c, usbutil.c, dmapool.c), built
 * with RDCU_ON_CONTRACT, driven through a model core whose table of
 * operations (HCD_OPS) records what it is asked and answers a model
 * device's control requests from its poll.
 *
 * The runner (section 9): the fake's wait hook, which RdcuSvcSleep and
 * RdcuSvcEventWait run at each virtual millisecond in deferred context,
 * makes the controller's deferred run, as a host with a periodic tick of
 * a millisecond would; a case may arm the cancel word to be set at a
 * chosen point. Its context and lock checks stay on: a service called
 * where the contract forbids it is a failed check (NoViolation).
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The model core ------------------------------------------------- */

#define FLIGHT_MAX  8

static struct Model {
    int         Starts, Stops, Polls, PollsNotDeferred, Submits, Cancels;
    int         PipeOpens, PipeCloses, DevInits, DevFrees, Releases, Retires;
    int         PortResets;
    int         Seq, SeqStop, SeqRetire, SeqClose, SeqDevFree;
    int         StepsAtRetire;      /* the host's steps seen when Retire came */
    int         ClosesAtRetire;
    BOOLEAN     RetireProven;
    int         StartFail;          /* Start answers it, not 0 */
    int         HaltUnseen;         /* Stop marks the controller kept */
    int         Answer;             /* Poll ends what is in flight */
    int         FailInPoll;         /* Poll marks the controller failed */
    int         Plugged, Change;    /* root port 1 */
    int         CancelAfterAddress; /* the cancel word armed at SET_ADDRESS's end */
    int         SubmitsAtAddress;
    int         CancelArm;          /* hook calls before the cancel word is set */
    RDCU_U32    CancelReason;
    USB_XFER   *Flight[FLIGHT_MAX];
    int         FlightCount;
    int         Hub;                /* the device on root port 1 is a hub */
    int         ClearChanges;
    int         HubHigh;            /* the hub on root port 1 is high speed */
    int         HubChild, HubPortReset, HubCConn, HubCReset;
    int         TtClears;
    int         HoldReq, HoldType, HoldArmed;
    int         CancelInReset;      /* PortReset sets the cancel word */
    int         PortDisables;
    USB_XFER   *StopSubmit;         /* submitted at the stop, before the halt */
    int         StopSubmitAnswer;
    int         NoRegs;             /* the snapshot's register reader answers FALSE */
    int         NoSched;            /* and the schedule's */
    int         RegReads;           /* calls of the register reader */
    int         RegReadsUnlocked;   /* of them with the controller lock not held */
} M;

static struct RdcuHost Host;
static USB_HC *Hc;
static RDCU_CORE DummyCore;

static void MarkSeq(int *at)
{
    if (*at == 0) {
        *at = ++M.Seq;
    }
}

static int MStart(USB_HC *hc)
{
    M.Starts++;
    hc->Running = 1;
    if (M.StartFail) {
        return M.StartFail;
    }
    hc->NumPorts = 2;
    hc->MaxXfer = 4096;
    return USB_OK;
}

static void MStop(USB_HC *hc)
{
    OS_IRQL t;

    M.Stops++;
    MarkSeq(&M.SeqStop);
    /* a submit made while the halt runs, as from another processor: the
       admission is closed before the halt */
    if (M.StopSubmit != NULL) {
        M.StopSubmitAnswer = UsbSubmit(M.StopSubmit);
    }
    t = HsLock(hc);
    hc->Running = 0;
    if (M.HaltUnseen) {
        hc->DmaKept = 1;
    }
    HsUnlock(hc, t);
}

static ULONG MPortStatus(USB_HC *hc, int port)
{
    (void)hc;
    if (port != 1 || !M.Plugged) {
        return 0;
    }
    return PS_CONNECT | PS_ENABLE | (M.Change ? PS_CHANGE : 0);
}

static void MPortClearChange(USB_HC *hc, int port)
{
    (void)hc;
    (void)port;
    M.Change = 0;
    M.ClearChanges++;
}

static int MPortReset(USB_HC *hc, int port, UCHAR *speed)
{
    (void)hc;
    (void)port;
    M.PortResets++;
    if (M.HubHigh) {
        *speed = USB_SPEED_HIGH;
        return USB_OK;
    }
    /* the host's stop asked while the reset signals */
    if (M.CancelInReset) {
        Host.Cancel = RDCU_CANCEL_STOPPING;
    }
    *speed = USB_SPEED_FULL;
    return USB_OK;
}

static void MPortDisable(USB_HC *hc, int port)
{
    (void)hc;
    (void)port;
    M.PortDisables++;
}

static int MDevInit(USB_DEV *d)
{
    (void)d;
    M.DevInits++;
    return USB_OK;
}

static void MDevFree(USB_DEV *d)
{
    (void)d;
    M.DevFrees++;
    MarkSeq(&M.SeqDevFree);
}

/* each pipe's state a block of the controller's pool, so that the pool's
   pages are the start's */
static int MPipeOpen(USB_PIPE *p)
{
    ULONG phys = 0;

    M.PipeOpens++;
    p->HcPriv = HsDmaAlloc(p->Dev->Hc, 64, &phys);
    return p->HcPriv != NULL ? USB_OK : USB_ERR_NOMEM;
}

static void MPipeClose(USB_PIPE *p)
{
    M.PipeCloses++;
    MarkSeq(&M.SeqClose);
    HsDmaFree(p->Dev->Hc, p->HcPriv, 64);
    p->HcPriv = NULL;
}

/* lock held */
static int MSubmit(USB_XFER *x)
{
    M.Submits++;
    if (M.FlightCount < FLIGHT_MAX) {
        M.Flight[M.FlightCount++] = x;
    }
    return USB_OK;
}

static void Drop(USB_PIPE *p)
{
    int i, j = 0;

    for (i = 0; i < M.FlightCount; i++) {
        if (p == NULL || M.Flight[i]->Pipe != p) {
            M.Flight[j++] = M.Flight[i];
        }
    }
    M.FlightCount = j;
}

static void MCancel(USB_PIPE *p)
{
    M.Cancels++;
    Drop(p);
}

static const UCHAR DevDesc[18] = {
    18, 1, 0x00, 0x02, 0, 0, 0, 64, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 0, 1
};
static const UCHAR CfgDesc[25] = {
    9, 2, 25, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 1, 0xFF, 0, 0, 0,
    7, 5, 0x81, 2, 64, 0, 0
};

/* A full speed hub of one port (USB 2.0, sections 9.6 and 11.23): its
   device and configuration descriptors, its hub descriptor; its port
   reads no connection */
static const UCHAR HubDevDesc[18] = {
    18, 1, 0x00, 0x02, 9, 0, 0, 64, 0x34, 0x12, 0x79, 0x56, 0, 1, 0, 0, 0, 1
};
static const UCHAR HubCfgDesc[25] = {
    9, 2, 25, 0, 1, 1, 0, 0xE0, 50,
    9, 4, 0, 0, 1, 9, 0, 0, 0,
    7, 5, 0x81, 3, 1, 0, 255
};
static const UCHAR HubDesc[9] = { 9, 0x29, 1, 0, 0, 50, 0, 0, 0xFF };

/* The hub's port 1 (USB 2.0, section 11.24.2.7): a full speed child
   connected when HubChild is set, enabled once reset */
static void HubPort(UCHAR *b)
{
    USHORT st = 0;
    USHORT ch = 0;

    if (M.HubChild) {
        st = 0x0101;                            /* connection, power */
        if (M.HubPortReset) {
            st |= 0x0002;                       /* enabled */
        }
        ch = (USHORT)((M.HubCConn ? 0x0001 : 0) | (M.HubCReset ? 0x0010 : 0));
    }
    b[0] = (UCHAR)st;
    b[1] = (UCHAR)(st >> 8);
    b[2] = (UCHAR)ch;
    b[3] = (UCHAR)(ch >> 8);
}

/* A request the model keeps in flight, unanswered, the cancel word then
   armed: HoldReq is bRequest plus 1 (0: none), HoldType a descriptor's
   type for GET_DESCRIPTOR */
static int Held(USB_XFER *x)
{
    const UCHAR *s = x->Setup != NULL ? x->Setup : x->Pipe->Dev->Page;

    if (x->Pipe->Type != USB_EP_CONTROL || M.HoldReq == 0 || s[1] + 1 != M.HoldReq ||
        (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] != M.HoldType)) {
        return 0;
    }
    if (!M.HoldArmed) {
        M.HoldArmed = 1;
        M.CancelArm = 2;
        M.CancelReason = RDCU_CANCEL_STOPPING;
    }
    return 1;
}

/* A control transfer's answer, the setup in the device's page (UsbControl) */
static void Answer(USB_XFER *x)
{
    const UCHAR *s = x->Setup != NULL ? x->Setup : x->Pipe->Dev->Page;
    ULONG len = (ULONG)(s[6] | (s[7] << 8));
    const UCHAR *data = NULL;
    ULONG n = 0;
    UCHAR port[4];
    int hub = M.Hub && x->Pipe->Dev->Parent == NULL;
    USHORT value = (USHORT)(s[2] | (s[3] << 8));

    if (hub && s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_HUB) {
        data = HubDesc;
        n = sizeof(HubDesc);
    } else if (hub && (s[0] & 0x60) == USB_RT_CLASS && s[1] == USB_REQ_GET_STATUS) {
        HubPort(port);
        data = port;
        n = sizeof(port);
    } else if (hub && (s[0] & 0x60) == USB_RT_CLASS && s[1] == USB_REQ_SET_FEATURE) {
        if (value == 4) {                       /* PORT_RESET: done at once */
            M.HubPortReset = 1;
            M.HubCReset = 1;
        }
    } else if (hub && (s[0] & 0x60) == USB_RT_CLASS && s[1] == USB_REQ_CLEAR_FEATURE) {
        if (value == 16) {
            M.HubCConn = 0;
        } else if (value == 20) {
            M.HubCReset = 0;
        }
    } else if (hub && (s[0] & 0x60) == USB_RT_CLASS && s[1] == 8) {
        M.TtClears++;                           /* CLEAR_TT_BUFFER */
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_DEVICE) {
        data = hub ? HubDevDesc : DevDesc;
        n = sizeof(DevDesc);
    } else if (s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_CONFIG) {
        data = hub ? HubCfgDesc : CfgDesc;
        n = sizeof(CfgDesc);
    } else if (s[1] == USB_REQ_SET_ADDRESS) {
        if (M.CancelAfterAddress) {
            M.SubmitsAtAddress = M.Submits;
            M.CancelArm = 1;
            M.CancelReason = RDCU_CANCEL_STOPPING;
        }
    } else if (s[1] != USB_REQ_SET_CONFIGURATION) {
        UsbXferDone(x, USB_ERR_STALL, 0);
        return;
    }
    if (n > len) {
        n = len;
    }
    if (data != NULL) {
        memcpy(x->Buf, data, n);
    }
    UsbXferDone(x, USB_OK, n);
}

/* lock held, deferred context alone (section 5.3) */
static void MPoll(USB_HC *hc)
{
    int i;

    M.Polls++;
    if (FhContext() != FH_CTX_DEFERRED) {
        M.PollsNotDeferred++;
    }
    if (M.FailInPoll) {
        hc->Failed = 1;
        M.FailInPoll = 0;
    }
    if (!M.Answer) {
        return;
    }
    {
        int j = 0;
        for (i = 0; i < M.FlightCount; i++) {
            USB_XFER *x = M.Flight[i];
            if (Held(x)) {
                M.Flight[j++] = x;
            } else if (x->Pipe->Type == USB_EP_CONTROL) {
                Answer(x);
            } else if (x->Pipe->Type != USB_EP_INTERRUPT) {
                UsbXferDone(x, USB_OK, x->Length);
            } else {
                M.Flight[j++] = x;              /* a hub's status: no change to report */
            }
        }
        M.FlightCount = j;
    }
}

static int MRelease(USB_HC *hc)
{
    (void)hc;
    M.Releases++;
    return USB_OK;
}

static void MRetire(USB_HC *hc, BOOLEAN proven)
{
    (void)hc;
    M.Retires++;
    M.RetireProven = proven;
    MarkSeq(&M.SeqRetire);
    M.StepsAtRetire = Host.StepCount;
    M.ClosesAtRetire = M.PipeCloses;
    /* the core's queues taken back, proven or kept */
    Drop(NULL);
}

static const HCD_OPS ModelOps = {
    "model", MStart, MStop, MPortStatus, MPortClearChange, MPortReset, MPortDisable,
    MDevInit, NULL, NULL, MDevFree, MPipeOpen, MPipeClose, MSubmit, MCancel,
    NULL, MPoll, NULL, NULL, MRelease, NULL, NULL, NULL, NULL, NULL, NULL,
    MRetire
};

/* ---- The runner -------------------------------------------------------- */

static void Hook(RDCU_HOST *h, void *c)
{
    (void)c;
    if (M.CancelArm > 0 && --M.CancelArm == 0) {
        h->Cancel = M.CancelReason;
    }
    UsbCtlDeferred(Hc);
}

/* ---- Set-up ------------------------------------------------------------ */

static RDCU_SETTING Settings[RDCU_SET_COUNT];
static RDCU_START Start;

static void FillStart(void)
{
    RDCU_U32 i;

    memset(&Start, 0, sizeof(Start));
    for (i = 0; i < RDCU_SET_COUNT; i++) {
        Settings[i].Id = i;
        Settings[i].State = RDCU_SET_FOUND;
    }
    Settings[RDCU_SET_XHCI_EXTENDED_TBC].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT;
    Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = 5000;
    Settings[RDCU_SET_OHCI_OUT_PACKETS].Value = 0;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = 3;
    Settings[RDCU_SET_HUB_MULTI_TT].Value = 0;
    Settings[RDCU_SET_USB3_HUBS].Value = 1;
    Settings[RDCU_SET_VENDOR_CONFIG].Value = 0;
    Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0xFFFFFFFFUL;
    Settings[RDCU_SET_MAX_PCI_BUS].Value = 255;
    Start.Version = RDCU_CONTRACT_VERSION;
    Start.Size = sizeof(RDCU_START);
    Start.Settings = Settings;
    Start.SettingCount = RDCU_SET_COUNT;
    Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    Start.PciCommand = 0x0006;
    Start.PciCommandValid = RDCU_TRUE;
}

static void NoViolation(void)
{
    int svc = 0, why = 0;

    if (FhViolationAt(0, &svc, &why)) {
        printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
    }
    CHECK(FhViolations() == 0, "no call the contract forbids");
}

/* A fresh fake, model and controller, created; work context. */
static void Fresh(const char *name)
{
    RDCU_PCI_ID id;

    Case = name;
    FhReset();
    memset(&M, 0, sizeof(M));
    FhHostInit(&Host);
    Host.WaitHook = Hook;
    FillStart();
    FhSetContext(FH_CTX_WORK);
    memset(&id, 0, sizeof(id));
    id.Vendor = 0x1033;
    id.Device = 0x0035;
    id.Class = RDCU_PCI_CLASS_OHCI;
    Hc = NULL;
    CHECK(UsbCtlNew(&Host, &id, &DummyCore, &ModelOps, HC_OHCI, &Hc) == USB_OK && Hc != NULL, "created");
}

static USB_DEV *Attach(void)
{
    RDCU_U32 nb = 0;

    M.Plugged = 1;
    M.Change = 1;
    M.Answer = 1;
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE, "the work entry's pass idle");
    return Hc->RootDev[1];
}

static int Calls;
static LONG LastStatus;
static int LastCtx;

static void Done(USB_XFER *x)
{
    Calls++;
    LastStatus = x->Status;
    LastCtx = FhContext();
}

static USB_PIPE PipeA, PipeB;
static USB_XFER XA, XB;
static ULONG Pfn[2] = { 0x1234, 0x1235 };
static UCHAR BufB[64];
static const UCHAR EpA[7] = { 7, 5, 0x82, 2, 64, 0, 0 };
static const UCHAR EpB[7] = { 7, 5, 0x03, 2, 64, 0, 0 };

/* Two bulk pipes, a transfer on client pages on A and one on a contiguous
   buffer on B, both given to the core, neither answered. */
static void TwoQueued(USB_DEV *d)
{
    CHECK(UsbOpenPipe(d, &PipeA, EpA) == USB_OK, "pipe A opened");
    CHECK(UsbOpenPipe(d, &PipeB, EpB) == USB_OK, "pipe B opened");
    M.Answer = 0;
    memset(&XA, 0, sizeof(XA));
    XA.Pipe = &PipeA;
    XA.Pfn = Pfn;
    XA.Length = 64;
    XA.DirIn = 1;
    XA.Complete = Done;
    memset(&XB, 0, sizeof(XB));
    XB.Pipe = &PipeB;
    XB.Buf = BufB;
    XB.Phys = 0x9000;
    XB.Length = 64;
    XB.Complete = Done;
    CHECK(UsbSubmit(&XA) == USB_OK, "A submitted");
    CHECK(UsbSubmit(&XB) == USB_OK, "B submitted");
    CHECK(M.FlightCount == 2, "both given to the core");
    Calls = 0;
}

/* The client's own closes of its two pipes, after the stop's detach (the
   class core's or the device layer's, step 7) */
static void ClosePipes(void)
{
    FhSetContext(FH_CTX_WORK);
    UsbClosePipe(&PipeA);
    UsbClosePipe(&PipeB);
}

/* The stop order's rest after a stop: close, release, destroy. */
static void Finish(void)
{
    FhSetContext(FH_CTX_WORK);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    UsbCtlFree(Hc);
}

/* ---- Cases ------------------------------------------------------------- */

static void TestCreate(void)
{
    int mem;

    Fresh("create and destroy");
    mem = FhMemLive;
    CHECK(mem == 3, "three blocks of plain memory: the controller, its slots, its pool's tables");
    CHECK(FhDmaLive == 0, "no DMA memory at the create");
    CHECK((void *)Hc == (void *)&Hc->Head, "the head is the controller's first member");
    CHECK(RDCU_CTL_CORE((RDCU_CTL *)(void *)Hc) == &DummyCore, "the head names the core's table");
    CHECK(Hc->Host == &Host && Hc->Ops == &ModelOps && Hc->Type == HC_OHCI, "host, table and type set");
    CHECK(Hc->VendorId == 0x1033 && Hc->DeviceId == 0x0035, "the identity kept");
    CHECK(Hc->Shut, "nothing admitted before a start");
    CHECK(M.Starts == 0, "the core not started");
    UsbCtlFree(Hc);
    CHECK(FhMemLive == 0, "the destroy frees all three");
    NoViolation();

    Fresh("create without memory");
    UsbCtlFree(Hc);
    FhMemFailAt = 2;
    Hc = (USB_HC *)&M;
    {
        RDCU_PCI_ID id;
        memset(&id, 0, sizeof(id));
        CHECK(UsbCtlNew(&Host, &id, &DummyCore, &ModelOps, HC_OHCI, &Hc) == USB_ERR_NOMEM, "refused");
    }
    CHECK(Hc == NULL, "no controller given");
    CHECK(FhMemLive == 0, "nothing left");
    NoViolation();
}

static void TestStartChecks(void)
{
    Fresh("start: the settings");
    Start.Size = sizeof(RDCU_START) - 4;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_PARAM, "a Size too small refused");
    FillStart();
    Start.SettingCount = RDCU_SET_ISO_QUEUE_MS;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_PARAM, "a count short refused");
    FillStart();
    Settings[4].Id = 5;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_PARAM, "an Id out of place refused");
    FillStart();
    Start.Settings = NULL;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_PARAM, "no table refused");
    CHECK(M.Starts == 0 && !Hc->Running, "the core not asked");
    FillStart();
    Start.SettingsVersion = 5;
    Start.SettingCount = 10;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].State = RDCU_SET_FOUND;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = 0;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_FOUND;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = 0;
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started with a version 5 table");
    CHECK(Hc->Set[RDCU_SET_XHCI_PACKET_ALIGN] == RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT &&
          Hc->Set[RDCU_SET_XHCI_DOORBELL_READBACK] == RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT,
          "version 5 supplies neither xHCI setting");
    CHECK(Hc->Set[RDCU_SET_ISO_BEFORE_INTERRUPT] == 1, "nor the isochronous one: on");
    CHECK(Hc->Running && !Hc->Shut, "running, admission open");
    CHECK(Hc->Set[RDCU_SET_VENDOR_CONFIG] == 0 && Hc->Set[RDCU_SET_DEBUG_LEVEL] == 3, "the settings latched");
    CHECK(Hc->Set[RDCU_SET_AMD_SMBUS_REV] == 0xFFFFFFFFUL, "every setting latched");
    CHECK(UsbDebugLevel == 3, "the log's level the start's");
    CHECK(Hc->Bios.PciCmd == 0x0006 && Hc->Bios.CmdValid == 1, "the Command register noted");
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_BUSY, "a second start refused while running");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped, proven");
    Finish();
    NoViolation();

    /* record 0121, section 8: the shared layer keeps each xHCI rule's
       value, 0 to 2, the default for one above 2; the xHCI core judges it */
    Fresh("start: the xHCI rules' values");
    FillStart();
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].State = RDCU_SET_FOUND;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = 2;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_FOUND;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = 0;
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started with the rules 2 and 0");
    CHECK(Hc->Set[RDCU_SET_XHCI_PACKET_ALIGN] == 2 &&
          Hc->Set[RDCU_SET_XHCI_DOORBELL_READBACK] == 0,
          "the rules' values 2 and 0 kept");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped after the rules 2 and 0");
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = 3;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = 0xFFFFFFFFUL;
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started with the rules above 2");
    CHECK(Hc->Set[RDCU_SET_XHCI_PACKET_ALIGN] ==
              RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT &&
          Hc->Set[RDCU_SET_XHCI_DOORBELL_READBACK] ==
              RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT,
          "a rule's value above 2 is the default");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped after the rules above 2");
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = 1;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_INVALID;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = 2;
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK,
          "started with the rules 1 and invalid");
    CHECK(Hc->Set[RDCU_SET_XHCI_PACKET_ALIGN] == 1 &&
          Hc->Set[RDCU_SET_XHCI_DOORBELL_READBACK] ==
              RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT,
          "the rules' values 1 and invalid");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped after the rules 1 and invalid");
    Finish();
    NoViolation();

    {
        /* RdcUsbIsoBeforeInterrupt (record 0129): off by a 0 found in a
           table of version 7 alone */
        static const struct {
            RDCU_U32 Version, Count, State, Value, Want;
        } t[] = {
            { 6, 12, RDCU_SET_FOUND, 0, 1 }, { 7, 12, RDCU_SET_FOUND, 0, 1 }, { 6, 13, RDCU_SET_FOUND, 0, 1 },
            { 7, 13, RDCU_SET_FOUND, 0, 0 }, { 7, 13, RDCU_SET_ABSENT, 0, 1 }, { 7, 13, RDCU_SET_FOUND, 5, 1 }
        };
        ULONG k;
        for (k = 0; k < sizeof(t) / sizeof(t[0]); k++) {
            Fresh("start: RdcUsbIsoBeforeInterrupt");
            Start.SettingsVersion = t[k].Version;
            Start.SettingCount = t[k].Count;
            Settings[RDCU_SET_ISO_BEFORE_INTERRUPT].State = t[k].State;
            Settings[RDCU_SET_ISO_BEFORE_INTERRUPT].Value = t[k].Value;
            CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
            CHECK(Hc->Set[RDCU_SET_ISO_BEFORE_INTERRUPT] == t[k].Want, "on, or off by a found 0");
            CHECK(UsbCtlStop(Hc, FALSE), "stopped");
            Finish();
            NoViolation();
        }
    }

    Fresh("start: refused when kept or removed");
    Hc->DmaKept = 1;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_DMAKEPT, "kept refused");
    Hc->DmaKept = 0;
    Hc->Removed = 1;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_NODEV, "removed refused");
    CHECK(M.Starts == 0, "the core not asked");
    Hc->Removed = 0;
    UsbCtlFree(Hc);
    NoViolation();

    Fresh("start that fails");
    M.StartFail = USB_ERR_IO;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_IO, "the core's status");
    CHECK(!Hc->Running && Hc->Shut, "not running, admission closed");
    Finish();
    CHECK(Host.KeptDoneCount == 0 && Host.KeptCount == 0, "a failed start makes neither kept notice (step 7)");
    CHECK(FhMemLive == 0, "destroyed");
    NoViolation();
}

static void TestEnumerate(void)
{
    USB_DEV *d;

    Fresh("enumeration through deferred runs");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "the device on root port 1");
    if (d == NULL) {
        Finish();
        return;
    }
    CHECK(d->Ready && d->Address == 1, "enumerated, address 1");
    CHECK(d->Head.Ctl == (RDCU_CTL *)(void *)&Hc->Head, "the device's head is its controller's");
    CHECK(d->Ep0.Head.Ctl == d->Head.Ctl, "the default pipe's head too");
    CHECK(RDCU_DEV_CTL(d) == (RDCU_CTL *)(void *)Hc, "read as the front reads it");
    CHECK(d >= Hc->Devs && d < Hc->Devs + USB_MAX_DEVICES, "a slot of the controller's own");
    CHECK(d->Gen == 1 && Hc->DevGen == 1, "the controller's generation");
    CHECK(M.Polls > 0 && M.PollsNotDeferred == 0, "every poll in deferred context, none from work");
    CHECK(Host.Kicks == 0, "nothing kicked: every callback the runner's");
    TwoQueued(d);
    CHECK(PipeA.Head.Ctl == d->Head.Ctl && d->Pipes == &PipeB && PipeB.DevNext == &PipeA, "the pipes' heads and list");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped, proven");
    ClosePipes();
    CHECK(d->Pipes == NULL, "every pipe off the list at its close");
    Finish();
    NoViolation();
}

static void TestKick(void)
{
    USB_DEV *d;
    int polls;
    int kicks;

    Fresh("a cancel kicks, never polls");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    TwoQueued(d);
    polls = M.Polls;
    kicks = Host.Kicks;
    FhSetContext(FH_CTX_WORK);
    UsbCancelPipe(&PipeB);
    CHECK(Host.Kicks == kicks + 1, "one kick in place of the poll");
    CHECK(M.Polls == polls && M.PollsNotDeferred == 0, "no poll from work");
    CHECK(Calls == 0, "the callback not made from work");
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    CHECK(Calls == 1 && LastStatus == USB_ERR_ABORTED && LastCtx == FH_CTX_DEFERRED, "made by the deferred run");

    Case = "the close";
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    ClosePipes();
    UsbCtlClose(Hc);
    polls = M.Polls;
    kicks = Host.Kicks;
    HsKick(Hc);
    HsWake(Hc);
    CHECK(Host.Kicks == kicks && Host.Wakes == 0, "no kick and no wake after the close");
    FhSetContext(FH_CTX_DEFERRED);
    Calls = 0;
    UsbCtlDeferred(Hc);
    CHECK(M.Polls == polls && Calls == 0, "the deferred run returns at once");
    FhSetContext(FH_CTX_WORK);
    UsbCtlRelease(Hc);
    CHECK(Calls == 1 && LastStatus == USB_ERR_ABORTED && LastCtx == FH_CTX_WORK,
          "the release runs the completion still queued (A's), in work context");
    UsbCtlFree(Hc);
    NoViolation();
}

/* the stack the cancelled wait ran on, written over */
static int Scribble(void)
{
    volatile UCHAR junk[512];
    int i, sum = 0;

    for (i = 0; i < 512; i++) {
        junk[i] = 0xCC;
    }
    for (i = 0; i < 512; i++) {
        sum += junk[i];
    }
    return sum;
}

static void TestSyncCancelled(RDCU_U32 reason, int answer)
{
    USB_DEV *d;
    UCHAR buf[2];
    int submits;
    int r;

    Fresh(reason == RDCU_CANCEL_GONE ? "a control wait ended by gone" : "a control wait ended by stopping");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    M.Answer = 0;
    M.CancelArm = 5;
    M.CancelReason = reason;
    FhSetContext(FH_CTX_WORK);
    r = UsbControl(d, USB_RT_IN | USB_RT_STD | USB_RT_DEVICE, USB_REQ_GET_STATUS, 0, 0, 2, buf, 1000, NULL);
    CHECK(r == answer, "the wait abandoned with the cancel word's status");
    CHECK(d->SyncLeft == 1 && d->SyncEnd == 0, "the transfer left accepted");
    CHECK(d->CtlXfer.Busy == 1 && M.FlightCount == 1, "still the core's");
    submits = M.Submits;
    r = UsbControl(d, USB_RT_IN | USB_RT_STD | USB_RT_DEVICE, USB_REQ_GET_STATUS, 0, 0, 2, buf, 1000, NULL);
    CHECK(r == USB_ERR_ABORTED && M.Submits == submits, "nothing more sent to the device");
    CHECK(Scribble() == 512 * 0xCC, "the stack written over");
    CHECK(!UsbCtlStop(Hc, (BOOLEAN)(reason == RDCU_CANCEL_GONE)) == (reason == RDCU_CANCEL_GONE),
          "the stop: proven unless gone");
    FhSetContext(FH_CTX_WORK);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(d->SyncEnd == 1 && d->CtlXfer.Status == USB_ERR_ABORTED && d->CtlXfer.Busy == 0,
          "ended by the retirement, its callback touching the device alone");
    UsbCtlFree(Hc);
    NoViolation();
}

/* The cancel word set in the same deferred step that ends the transfer:
   the wait answers cancelled, cancelled preceding signalled, but the end
   was taken, so the device is not marked. */
static void TestSyncEnded(void)
{
    USB_DEV *d;
    UCHAR buf[18];
    int r;

    Fresh("a control wait cancelled after its end");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    M.CancelArm = 1;
    M.CancelReason = RDCU_CANCEL_STOPPING;
    FhSetContext(FH_CTX_WORK);
    r = UsbControl(d, USB_RT_IN | USB_RT_STD | USB_RT_DEVICE, USB_REQ_GET_DESCRIPTOR, 0x0100, 0, 18, buf, 1000, NULL);
    CHECK(r == USB_ERR_ABORTED, "abandoned");
    CHECK(d->SyncEnd == 1 && d->SyncLeft == 0 && d->CtlXfer.Busy == 0, "ended, the device not marked");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    NoViolation();
}

static void TestAbandoned(void)
{
    USB_DEV *d;

    Fresh("bring-up abandoned after SET_ADDRESS");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    M.CancelAfterAddress = 1;
    d = Attach();
    CHECK(d == NULL, "the attach failed");
    CHECK(M.SubmitsAtAddress > 0 && M.Submits == M.SubmitsAtAddress, "nothing sent after the sleep was cut");
    CHECK((Hc->AddrMap[0] & 0x02) == 0, "the address given back");
    CHECK(M.DevFrees == 1 && M.PipeCloses == 1, "the device's failure path taken");
    CHECK(M.PortDisables == 0, "the port not written after the cancel word");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    NoViolation();

    Fresh("the port poll abandoned in its 100 ms");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    M.CancelArm = 50;
    M.CancelReason = RDCU_CANCEL_STOPPING;
    d = Attach();
    CHECK(d == NULL && M.PortResets == 0 && M.Submits == 0, "no reset, nothing sent");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    NoViolation();

    Fresh("a port reset the cancel word ends");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    M.CancelInReset = 1;
    d = Attach();
    CHECK(d == NULL && M.PortResets == 1 && M.Submits == 0, "no device, nothing sent");
    CHECK(M.ClearChanges == 1, "the port written no more after the reset");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    NoViolation();

    Fresh("the work entry with the cancel word set");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    CHECK(UsbOpenPipe(d, &PipeB, EpB) == USB_OK, "pipe B opened");
    M.Submits = 0;
    M.PortResets = 0;
    M.Change = 1;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    {
        RDCU_U32 nb = 0;
        CHECK(UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE, "the pass idle");
    }
    CHECK(M.PortResets == 0 && M.Submits == 0, "the pass sends nothing");
    memset(&XB, 0, sizeof(XB));
    XB.Pipe = &PipeB;
    XB.Buf = BufB;
    XB.Phys = 0x9000;
    XB.Length = 64;
    XB.Complete = Done;
    CHECK(UsbSubmit(&XB) == USB_ERR_ABORTED && M.Submits == 0, "a submit refused with the cancel word set");
    Host.Cancel = RDCU_CANCEL_GONE;
    CHECK(UsbSubmit(&XB) == USB_ERR_NODEV && M.Submits == 0, "and answered gone when it says gone");
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    NoViolation();
}

/* A control wait of the enumeration ended by the cancel word, its request
   never answered: the slot, its default pipe and the core's state kept
   past the failed attach, nothing more written to the port, the transfer
   retired by the stop and the slot released after it. */
static void TestEnumLeft(void)
{
    USB_DEV *d;
    RDCU_U32 nb = 0;

    Fresh("an enumeration's wait left");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    M.Plugged = 1;
    M.Change = 1;
    M.Answer = 0;
    M.CancelArm = 150;
    M.CancelReason = RDCU_CANCEL_STOPPING;
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE, "the pass idle");
    CHECK(Hc->RootDev[1] == NULL, "not attached");
    d = &Hc->Devs[0];
    CHECK(d->InUse && d->SyncLeft && d->CtlXfer.Busy && d->Ep0.Cur == &d->CtlXfer, "the slot kept, its transfer accepted");
    CHECK(M.PipeCloses == 0 && M.DevFrees == 0, "nothing of the core's freed yet");
    CHECK(M.PortDisables == 0 && M.Submits == 1, "nothing more sent or written");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    CHECK(!d->InUse && !d->SyncLeft && M.PipeCloses == 1 && M.DevFrees == 1, "released after the retirement");
    CHECK(M.SeqClose > M.SeqRetire, "its pipe closed after the retirement");
    FhSetContext(FH_CTX_WORK);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(d->SyncEnd == 1 && d->CtlXfer.Status == USB_ERR_ABORTED, "its callback made by the release");
    UsbCtlFree(Hc);
    NoViolation();
}

/* A hub detached with its status transfer ended and not yet called back:
   the hub lives until that callback. */
static void TestHubSpent(BOOLEAN kept)
{
    USB_DEV *d;
    int mem;
    int wakes;

    Fresh(kept ? "a hub detached before its callback, the halt not proven" : "a hub detached before its callback");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    M.Hub = 1;
    M.HaltUnseen = kept;
    d = Attach();
    CHECK(d != NULL && d->IsHub && d->Hub != NULL, "a hub attached");
    if (d == NULL) {
        Finish();
        return;
    }
    CHECK(M.FlightCount == 1 && M.Flight[0]->Pipe->Type == USB_EP_INTERRUPT, "its status transfer armed");
    M.Answer = 0;
    CHECK(UsbCtlStop(Hc, FALSE) == !kept, "stopped, proven unless kept");
    CHECK(Hc->HubsSpent != NULL, "the hub awaiting its callback");
    /* the detached device's slot taken again before the callback, as by
       another enumeration: the callback reads its hub's controller, not the
       slot's */
    memset(d, 0, sizeof(*d));
    mem = FhMemLive;
    wakes = Host.Wakes;
    FhSetContext(FH_CTX_DEFERRED);
    /* a reap with the transfer ended but still on the done list, as a
       deferred run past its callbacks meets a hub another processor's work
       detached meanwhile: kept */
    UsbHubReap(Hc, FALSE);
    CHECK(Hc->HubsSpent != NULL && FhMemLive == mem, "kept while its callback is queued");
    UsbCtlDeferred(Hc);
    CHECK(Host.Wakes == wakes + 1, "its callback made");
    if (!kept) {
        CHECK(Hc->HubsSpent == NULL && FhMemLive == mem - 1, "then the hub freed");
        Finish();
        CHECK(FhMemLive == 0, "destroyed");
    } else {
        CHECK(Hc->HubsSpent != NULL && FhMemLive == mem, "kept: the core's kept state may name its pipe");
        FhSetContext(FH_CTX_WORK);
        UsbCtlClose(Hc);
        UsbCtlRelease(Hc);
        CHECK(Hc->HubsSpent != NULL && FhMemLive == mem, "kept through the release");
        UsbCtlFree(Hc);
    }
    NoViolation();
}

/* A device reset whose control wait the cancel word ends, at its
   SET_ADDRESS or at its GET_DESCRIPTOR: its default pipe and the core's
   state kept until the stop's retirement, released after it. */
static void TestResetLeft(int req, int type)
{
    USB_DEV *d;
    int closes, frees;
    int r;

    Fresh(req == USB_REQ_SET_ADDRESS ? "a device reset left at its SET_ADDRESS" :
                                       "a device reset left at its GET_DESCRIPTOR");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    closes = M.PipeCloses;
    frees = M.DevFrees;
    M.HoldReq = req + 1;
    M.HoldType = type;
    FhSetContext(FH_CTX_WORK);
    r = UsbResetDevice(d);
    CHECK(r == USB_ERR_ABORTED && d->SyncLeft, "abandoned, the transfer left accepted");
    CHECK(M.PipeCloses == closes + 1 && M.DevFrees == frees + 1, "only the reset's own close and free, before it");
    CHECK(d->Ep0.Opened && d->Ep0.Cur == &d->CtlXfer, "the default pipe kept with its transfer");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    CHECK(M.PipeCloses == closes + 2 && M.DevFrees == frees + 2 && !d->InUse, "closed and freed after the retirement");
    FhSetContext(FH_CTX_WORK);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(d->SyncEnd == 1 && d->CtlXfer.Status == USB_ERR_ABORTED, "retired, called back by the release");
    UsbCtlFree(Hc);
    NoViolation();
}

/* A device reset whose root port reset the cancel word ends: the port
   written no more (no change cleared), nothing sent, the device not made
   again; abandoned with the stop's answer. */
static void TestResetCancelled(void)
{
    USB_DEV *d;
    int clears, inits, submits;
    int r;

    Fresh("a device reset whose root port reset the cancel word ends");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    clears = M.ClearChanges;
    inits = M.DevInits;
    submits = M.Submits;
    M.PortResets = 0;
    M.CancelInReset = 1;
    FhSetContext(FH_CTX_WORK);
    r = UsbResetDevice(d);
    CHECK(r == USB_ERR_ABORTED && M.PortResets == 1, "abandoned after the reset");
    CHECK(M.ClearChanges == clears, "the port written no more after the reset");
    CHECK(M.DevInits == inits && M.Submits == submits, "nothing sent, the device not made again");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    NoViolation();
}

/* A Clear TT Buffer whose request the cancel word ends, with a client's
   transfer deferred behind its hold: the hold not released, the transfer
   never given to the core, retired by the stop. */
static void TestTtCancelled(void)
{
    USB_DEV *hub;
    USB_DEV *child = NULL;
    OS_IRQL t;
    int submits;
    int i;

    Fresh("a Clear TT Buffer cancelled with a transfer held");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    M.Hub = 1;
    M.HubHigh = 1;
    M.HubChild = 1;
    M.HubCConn = 1;
    hub = Attach();
    CHECK(hub != NULL && hub->IsHub && hub->Speed == USB_SPEED_HIGH, "a high speed hub attached");
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        if (Hc->Devs[i].InUse && Hc->Devs[i].Parent == hub) {
            child = &Hc->Devs[i];
        }
    }
    CHECK(child != NULL && child->TtHub == hub && child->Speed == USB_SPEED_FULL, "a full speed child behind its TT");
    if (hub == NULL || child == NULL) {
        Finish();
        return;
    }
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbOpenPipe(child, &PipeB, EpB) == USB_OK, "the child's bulk pipe opened");
    t = HsLock(Hc);
    UsbTtClearReport(&PipeB);
    HsUnlock(Hc, t);
    CHECK(PipeB.TtHold & USB_TT_HELD, "the pipe held");
    memset(&XB, 0, sizeof(XB));
    XB.Pipe = &PipeB;
    XB.Buf = BufB;
    XB.Phys = 0x9000;
    XB.Length = 64;
    XB.Complete = Done;
    submits = M.Submits;
    CHECK(UsbSubmit(&XB) == USB_OK && M.Submits == submits && (PipeB.TtHold & USB_TT_DEFERRED),
          "the transfer deferred behind the hold");
    M.HoldReq = 8 + 1;
    UsbTtClearSend(Hc, NULL);
    CHECK(Host.Cancel == RDCU_CANCEL_STOPPING && M.Submits == submits + 1, "the request sent, then ended by the cancel word");
    CHECK(XB.Busy && (PipeB.TtHold & USB_TT_DEFERRED), "the hold not released: the transfer still deferred");
    /* a pipe held with no request queued for it, a transfer deferred
       behind it: the sender, called for that pipe with the cancel word
       set, releases nothing */
    CHECK(UsbOpenPipe(child, &PipeA, EpA) == USB_OK, "a second pipe of the child opened");
    t = HsLock(Hc);
    PipeA.TtHold |= USB_TT_HELD;
    HsUnlock(Hc, t);
    memset(&XA, 0, sizeof(XA));
    XA.Pipe = &PipeA;
    XA.Buf = BufB;
    XA.Phys = 0x9000;
    XA.Length = 64;
    XA.DirIn = 1;
    XA.Complete = Done;
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(UsbSubmit(&XA) == USB_OK && (PipeA.TtHold & USB_TT_DEFERRED), "deferred behind its hold");
    Host.Cancel = RDCU_CANCEL_STOPPING;
    UsbTtClearSend(Hc, &PipeA);
    CHECK(M.Submits == submits + 1 && XA.Busy && (PipeA.TtHold & USB_TT_DEFERRED), "nothing released with the cancel word set");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    UsbClosePipe(&PipeA);
    CHECK(!XA.Busy && XA.Status == USB_ERR_ABORTED, "retired as aborted too");
    CHECK(M.Submits == submits + 1, "the transfer never given to the core");
    CHECK(!XB.Busy && XB.Status == USB_ERR_ABORTED, "retired as aborted");
    CHECK(!hub->InUse && !child->InUse, "both released");
    UsbClosePipe(&PipeB);
    Finish();
    CHECK(FhMemLive == 0, "destroyed");
    NoViolation();
}

static void TestStopProven(void)
{
    USB_DEV *d;
    int dma;

    Fresh("the stop, the halt proven");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    TwoQueued(d);
    CHECK(FhDmaLive > 0, "DMA memory of the start");
    {
        static USB_XFER xc;
        static const UCHAR setup[8] = { 0x80, 0, 0, 0, 0, 0, 2, 0 };
        memset(&xc, 0, sizeof(xc));
        xc.Pipe = &d->Ep0;
        xc.Setup = setup;
        xc.Buf = BufB;
        xc.Phys = 0x9000;
        xc.Length = 2;
        xc.DirIn = 1;
        xc.Complete = Done;
        M.StopSubmit = &xc;
        M.StopSubmitAnswer = 1;
    }
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(UsbCtlStop(Hc, FALSE) == TRUE, "the halt proven");
    CHECK(M.StopSubmitAnswer == USB_ERR_NODEV, "a submit while the halt runs refused: admission closed first");
    CHECK(M.SeqStop != 0 && M.SeqRetire > M.SeqStop, "retired after the halt");
    CHECK(M.StepsAtRetire == 1 && Host.StepSeen[0] == RDCU_STEP_HALTED, "after the host's step at the halt");
    CHECK(M.ClosesAtRetire == 0 && M.SeqClose > M.SeqRetire && M.SeqDevFree > M.SeqRetire, "before the detach");
    CHECK(M.Retires == 1 && M.RetireProven, "the core's part told proven");
    CHECK(XA.Busy == 0 && XA.Status == USB_ERR_ABORTED && XB.Busy == 0 && XB.Status == USB_ERR_ABORTED,
          "both ended as aborted");
    CHECK(M.PipeCloses == 1 && M.DevFrees == 1, "the detach freed the default pipe and the device");
    CHECK(Hc->RootDev[1] == NULL && !d->InUse, "detached");
    ClosePipes();
    CHECK(M.PipeCloses == 3, "the client's closes free its pipes");
    CHECK(Host.DmaKept == 0 && Host.Failed == 0, "no notice");
    CHECK(UsbSubmit(&XB) == USB_ERR_NODEV, "admission closed");
    Finish();
    CHECK(Calls == 2, "both called back, by the release");
    dma = FhDmaLive;
    CHECK(dma == 0, "every page back: the pool's and the device's");
    CHECK(FhMemLive == 0, "destroyed");
    NoViolation();
}

static void TestStopUnproven(void)
{
    USB_DEV *d;
    int mem;
    int dma;

    Fresh("the stop, the halt not proven");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    TwoQueued(d);
    M.HaltUnseen = 1;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(UsbCtlStop(Hc, FALSE) == FALSE, "not proven");
    CHECK(M.Retires == 1 && !M.RetireProven, "the core's part told not proven");
    CHECK(XA.Busy == 1 && Hc->KeptHead == &XA && Hc->KeptTail == &XA && PipeA.Cur == NULL,
          "the transfer on client pages held, off its pipe");
    CHECK(XB.Busy == 0 && XB.Status == USB_ERR_ABORTED, "the one on a contiguous buffer ended");
    CHECK(M.PipeCloses == 0 && M.DevFrees == 0, "the detach freed nothing of the core's");
    CHECK(!d->InUse && Hc->RootDev[1] == NULL, "the device detached all the same");
    ClosePipes();
    CHECK(M.PipeCloses == 0, "nor the client's closes");
    CHECK(Host.DmaKept == 1, "the memory kept, told once");
    mem = FhMemLive;
    dma = FhDmaLive;
    FhSetContext(FH_CTX_WORK);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    CHECK(Calls == 1 && LastStatus == USB_ERR_ABORTED, "B called back, A never");
    CHECK(FhDmaLive == dma, "no page given back");
    CHECK(Host.DmaKept == 1, "told once still");
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_DMAKEPT, "never started again");
    UsbCtlFree(Hc);
    CHECK(FhMemLive == mem, "the destroy frees nothing of it");
    NoViolation();
}

static void TestStopGone(BOOLEAN fenceOk)
{
    USB_DEV *d;

    Fresh(fenceOk ? "the stop, gone, fenced" : "the stop, gone, not fenced");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    TwoQueued(d);
    Host.Cancel = RDCU_CANCEL_GONE;
    Host.BusMasterAnswer = fenceOk ? RDCU_OK : RDCU_E_FAILED;
    CHECK(UsbCtlStop(Hc, TRUE) == FALSE, "gone is never proven");
    CHECK(Hc->Removed && Hc->DmaKept, "marked removed and kept");
    CHECK(Host.BusMasterOffs == 1, "the fence asked");
    CHECK(M.RetireProven == fenceOk, "retired as proven when fenced");
    if (fenceOk) {
        CHECK(XA.Busy == 0 && XA.Status == USB_ERR_ABORTED, "client pages given back: the mastering is off");
    } else {
        CHECK(XA.Busy == 1 && Hc->KeptHead == &XA, "client pages held");
    }
    ClosePipes();
    CHECK(M.PipeCloses == 0 && M.DevFrees == 0, "its own memory kept: nothing of the core's freed");
    CHECK(Host.DmaKept == 1, "kept, told");
    FhSetContext(FH_CTX_WORK);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    UsbCtlFree(Hc);
    NoViolation();
}

static void TestNotices(void)
{
    Fresh("the failure's notice");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    M.FailInPoll = 1;
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    UsbCtlDeferred(Hc);
    CHECK(Host.Failed == 1 && Host.FailReason == USB_FAIL_FATAL && !Host.FailHadPlace, "told once, after the lock");
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    CHECK(Host.Failed == 1, "not told again at the stop");
    Finish();
    NoViolation();

    Fresh("removed by a poll");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    {
        OS_IRQL t;
        FhSetContext(FH_CTX_DEFERRED);
        t = HsLock(Hc);
        Hc->Removed = 1;
        Hc->DmaKept = 1;
        HsUnlock(Hc, t);
        UsbCtlTell(Hc);
    }
    CHECK(Host.Cancel == RDCU_CANCEL_GONE && Host.DmaKept == 1, "the cancel word set to gone, the memory kept");
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlStop(Hc, FALSE) == FALSE, "not proven");
    CHECK(Host.DmaKept == 1, "told once");
    Finish();
    NoViolation();
}

static void Poison(void)
{
    int port;

    Hc->Failed = 0xA5;
    Hc->Sleeping = 0xA5;
    for (port = 0; port <= USB_MAX_PORTS; port++) {
        Hc->PortRetry[port] = 0xA5A5A5A5UL;
        Hc->PortGbps[port] = 0xA5;
    }
    memset(&Hc->Irq, 0xA5, sizeof(Hc->Irq));
    Hc->Bios.Acquired = 0xA5;
    Hc->Bios.Returned = 0xA5;
    Hc->Bios.Outcome = 0xA5;
    Hc->DoneEpoch = 1;
    Hc->Told = 0xA5 & 0x07;
    Hc->Shut = 1;
}

static int Reset(void)
{
    int port;
    UCHAR z[sizeof(Hc->Irq)];

    memset(z, 0, sizeof(z));
    for (port = 0; port <= USB_MAX_PORTS; port++) {
        if (Hc->PortRetry[port] != 0 || Hc->PortGbps[port] != 0) {
            return 0;
        }
    }
    return Hc->Failed == 0 && Hc->Sleeping == 0 && memcmp(&Hc->Irq, z, sizeof(z)) == 0 &&
           Hc->Bios.Acquired == 0 && Hc->Bios.Returned == 0 && Hc->Bios.Outcome == 0 &&
           Hc->DoneEpoch == 0 && Hc->Told == 0 && Hc->Shut == 0;
}

static void TestTwoStarts(void)
{
    USB_DEV *d;
    int mem;
    int round;

    Fresh("two starts of one controller");
    mem = FhMemLive;
    for (round = 0; round < 2; round++) {
        CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
        CHECK(Reset(), "every field the start resets reset");
        CHECK(FhMemLive == mem, "a start allocates no plain memory");
        d = Attach();
        CHECK(d != NULL && d->Gen == (ULONG)(round + 1), "attached, its generation new");
        CHECK(UsbCtlStop(Hc, FALSE), "stopped");
        UsbCtlClose(Hc);
        UsbCtlRelease(Hc);
        CHECK(FhMemLive == mem, "the release leaves the plain memory of the create alone");
        CHECK(FhDmaLive == 0, "every page back at the release");
        Hc->Bios.Saved = 1;
        Poison();
    }
    CHECK(Hc->Bios.Saved == 1 && Hc->DevGen == 2 && Hc->Host == &Host && Hc->Ops == &ModelOps,
          "what outlives a start kept");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK && Reset(), "the poison read at the third start, reset");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    CHECK(FhMemLive == 0, "destroyed");
    NoViolation();
}

/* ---- The snapshot's model part (design record 0072, section 2) ------- */

/* Three register words, then a word for each root port; two schedule
   words. Each records whether the lock was held. */
static BOOLEAN MRegs(USB_HC *hc, ULONG *out)
{
    int port;

    M.RegReads++;
    if (FhCtlHeld() == 0) {
        M.RegReadsUnlocked++;
    }
    if (M.NoRegs) {
        return FALSE;
    }
    out[0] = 0xA0;
    out[1] = 0xA1;
    out[2] = 0xA2;
    for (port = 1; port <= hc->NumPorts; port++) {
        out[2 + port] = 0xB0 + (ULONG)port;
    }
    return TRUE;
}

static BOOLEAN MSched(USB_HC *hc, ULONG *out)
{
    (void)hc;
    if (M.NoSched) {
        return FALSE;
    }
    out[0] = 0xC0;
    out[1] = 0xC1;
    return TRUE;
}

static const USB_SNAP_CORE MSnap = { 3, 2, MRegs, MSched };

/* ---- The log's identity section (design record 0060, section 4) ------ */

static unsigned char IdImg[1024];

/* Word w of the n-th directory entry, the entries at 600. */
#define EW(n, w) IdWord(600UL + 48UL * (n) + 4UL * (w))

static RDCU_U32 IdWord(RDCU_U32 off)
{
    return (RDCU_U32)IdImg[off] | ((RDCU_U32)IdImg[off + 1] << 8) | ((RDCU_U32)IdImg[off + 2] << 16) |
           ((RDCU_U32)IdImg[off + 3] << 24);
}

/* The part asked at entry 64, section at 112, room max; RDCU_OK each. */
static RDCU_LOG_PART IdAsk(RDCU_U32 max, int image)
{
    RDCU_LOG_PART p;

    memset(&p, 0, sizeof(p));
    memset(IdImg, 0xEE, sizeof(IdImg));
    p.Mode = RDCU_LOG_FROM_OLDEST;
    p.Instance = 5;
    p.Image = image ? IdImg : (unsigned char *)RDCU_NULL;
    p.Max = max;
    p.EntryAt = 600;
    p.At = 112;
    CHECK(UsbCtlLogPart((RDCU_CTL *)(void *)Hc, &p, &MSnap) == RDCU_OK, "the part answers");
    CHECK(FhCtlHeld() == 0, "no lock held after it");
    return p;
}

/* The nine words and the entry of a controller of kind, its ids, started
   and failed as given; then its counters' and its ports' entries and
   sections (record 0072, section 4). */
static void IdCheck(RDCU_U32 kind, RDCU_U32 vendor, RDCU_U32 device, RDCU_U32 rev, RDCU_U32 cls,
                    RDCU_U32 started, RDCU_U32 failed)
{
    RDCU_LOG_PART p = IdAsk(sizeof(IdImg), 1);
    RDCU_U32 ports = Hc->NumPorts;
    RDCU_U32 end = 148 + 68 + 12 * ports;
    RDCU_U32 i;

    CHECK(p.Needed == 36 + 68 + 12 * ports && p.End == end && p.Cut == 0, "three sections whole");
    CHECK(EW(0, 0) == RDCU_LOG_KIND_CTL_IDENT && EW(0, 1) == 5 && EW(0, 2) == 1 && EW(0, 3) == 0,
          "kind, instance, version 1, no flag");
    CHECK(EW(0, 4) == 112 && EW(0, 5) == 36 && EW(0, 6) == 0 && EW(0, 7) == 0 && EW(0, 8) == 0 &&
          EW(0, 9) == 0 && EW(0, 10) == 9 && EW(0, 11) == 0,
          "offset, bytes, epoch 0, First, Next and Lost 0, 9 units");
    CHECK(IdWord(112) == kind, "the core kind");
    CHECK(IdWord(116) == RDCU_LOG_IDENT_NONE, "the location not known to the core");
    CHECK(IdWord(120) == (vendor | (device << 16)), "vendor and device");
    CHECK(IdWord(124) == ((rev & 0xFF) | (cls << 8)), "revision and class");
    CHECK(IdWord(128) == started, "started");
    CHECK(IdWord(132) == failed, "failed");
    CHECK(IdWord(136) == (RDCU_U32)UsbDebugLevel, "the level applied, the image's");
    CHECK(IdWord(140) == Hc->Set[RDCU_SET_DEBUG_LEVEL], "the value this controller's start set it from");
    CHECK(IdWord(144) == 0, "none refused");
    /* the counters: kind 8 at 148 */
    CHECK(EW(1, 0) == RDCU_LOG_KIND_CTL_COUNTERS && EW(1, 1) == 5 && EW(1, 2) == 1 && EW(1, 3) == 0 &&
              EW(1, 4) == 148 && EW(1, 5) == 68 && EW(1, 10) == 17,
          "the counters' entry: kind 8, instance, version 1, at 148, 68 bytes, 17 units");
    for (i = 0; i < RDCU_CTLC_WORDS; i++) {
        CHECK(IdWord(148 + 4 * i) == Hc->Counts[i], "each counter as held");
    }
    /* the ports: kind 10 after them */
    CHECK(EW(2, 0) == RDCU_LOG_KIND_CTL_PORTS && EW(2, 1) == 5 && EW(2, 2) == 1 && EW(2, 4) == 216 &&
              EW(2, 5) == 12 * ports && EW(2, 10) == ports,
          "the ports' entry: kind 10, at 216, 12 bytes and a unit a port");
    for (i = 1; i <= ports; i++) {
        CHECK(IdWord(216 + 12 * (i - 1)) == (Hc->Running && !Hc->Sleeping ? 0xB0 + i : RDCU_SNAP_NONE),
              "a port's register, read while running");
        CHECK(IdWord(220 + 12 * (i - 1)) == Hc->PortSeen[i], "the status the poll last saw");
        CHECK(IdWord(224 + 12 * (i - 1)) == Hc->PortRetry[i], "the poll's attempts");
    }
    CHECK(IdImg[end] == 0xEE && IdImg[111] == 0xEE && IdImg[599] == 0xEE && IdImg[600 + 144] == 0xEE,
          "nothing written outside its entries and sections");
}

static void TestIdentity(UCHAR type, RDCU_U32 kind, RDCU_U32 cls)
{
    RDCU_PCI_ID id;
    RDCU_LOG_PART p;

    Fresh("the identity section");
    UsbCtlFree(Hc);
    memset(&id, 0, sizeof(id));
    id.Vendor = 0x8086;
    id.Device = 0x24C2 + type;
    id.Class = cls;
    id.Revision = 0x1C3;
    Hc = NULL;
    CHECK(UsbCtlNew(&Host, &id, &DummyCore, &ModelOps, type, &Hc) == USB_OK && Hc != NULL, "created");
    CHECK(Hc->Id.Vendor == 0x8086 && Hc->Id.Class == cls && Hc->Id.Revision == 0x1C3, "the identity kept whole");
    IdCheck(kind, 0x8086, 0x24C2 + type, 0xC3, cls, 0, 0);
    p = IdAsk(sizeof(IdImg), 0);
    CHECK(p.Needed == 104 && p.End == 112 && p.Cut == 0 && IdImg[600] == 0xEE, "no room: nothing written, its need");
    p = IdAsk(147, 1);
    CHECK(p.Needed == 104 && p.End == 112 && p.Cut == 1, "a byte short: left out whole");
    CHECK(EW(0, 0) == RDCU_LOG_KIND_CTL_IDENT && EW(0, 3) == RDCU_LOGS_CUT_BY_MAX && EW(0, 4) == 0 &&
          EW(0, 5) == 0 && EW(0, 10) == 0 && IdImg[112] == 0xEE, "its entry kept, CUT_BY_MAX, Offset and Bytes 0");
    CHECK(EW(1, 0) == RDCU_LOG_KIND_CTL_COUNTERS && EW(1, 3) == RDCU_LOGS_CUT_BY_MAX && EW(1, 4) == 0,
          "the counters left out too, their entry kept");
    p = IdAsk(148 + 67, 1);
    CHECK(p.End == 148 && p.Cut == 1 && EW(1, 3) == RDCU_LOGS_CUT_BY_MAX && IdImg[148] == 0xEE,
          "the identity whole, the counters a byte short and left out");
    /* the shared layer's level 0: the counters and the ports off */
    {
        ULONG keep = UsbDebugLevel;

        UsbDebugLevel = 0;
        p = IdAsk(sizeof(IdImg), 1);
        CHECK(p.Needed == 36 && p.End == 148 && p.Cut == 0, "level 0: the identity alone");
        CHECK(EW(1, 3) == RDCU_LOGS_OFF && EW(1, 5) == 0 && EW(2, 3) == RDCU_LOGS_OFF && EW(2, 5) == 0 &&
                  IdImg[148] == 0xEE,
              "the counters and the ports flagged off, nothing copied");
        CHECK(IdWord(136) == 0, "level 0 in the identity");
        UsbDebugLevel = keep;
    }
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    IdCheck(kind, 0x8086, 0x24C2 + type, 0xC3, cls, 1, 0);
    M.FailInPoll = 1;
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(FH_CTX_WORK);
    IdCheck(kind, 0x8086, 0x24C2 + type, 0xC3, cls, 1, 1);
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    IdCheck(kind, 0x8086, 0x24C2 + type, 0xC3, cls, 0, 1);
    UsbCtlClose(Hc);
    UsbCtlRelease(Hc);
    M.StartFail = USB_ERR_IO;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_IO, "a start that fails");
    IdCheck(kind, 0x8086, 0x24C2 + type, 0xC3, cls, 0, 0);
    Finish();
    NoViolation();
}

/* ---- The snapshot (design record 0072, sections 1 and 2) ------------ */

static unsigned char SnapImg[1024];

static RDCU_U32 SW(RDCU_U32 off)
{
    return (RDCU_U32)SnapImg[off] | ((RDCU_U32)SnapImg[off + 1] << 8) | ((RDCU_U32)SnapImg[off + 2] << 16) |
           ((RDCU_U32)SnapImg[off + 3] << 24);
}

static RDCU_STATUS Snap(RDCU_SIZE max, RDCU_SIZE *bytes)
{
    RDCU_STATUS st;

    memset(SnapImg, 0xEE, sizeof(SnapImg));
    st = UsbCtlSnapshot((RDCU_CTL *)(void *)Hc, &MSnap, SnapImg, max, bytes);
    CHECK(FhCtlHeld() == 0, "no lock held after the snapshot");
    return st;
}

/* The header's words for a whole image of end bytes. */
static void SnapHead(RDCU_U32 total, RDCU_U32 end, RDCU_U32 flags)
{
    CHECK(SW(0) == RDCU_SNAP_MAGIC && SW(4) == 1 && SW(8) == 48, "magic, version 1, a header of 48");
    CHECK(SW(12) == total, "the bytes written");
    CHECK(SW(16) == end, "the bytes of the whole image");
    CHECK(SW(20) == RDCU_LOG_CORE_OHCI && SW(24) == RDCU_SNAP_BODY_USB, "the core and its body's version");
    CHECK(SW(28) == flags, "the flags");
    CHECK(SW(32) == 48 + 68 + 88 && SW(36) == RDCU_CTLC_WORDS, "the counter block's place");
    CHECK(SW(40) == RDCU_CONTRACT_VERSION, "the contract");
    CHECK(SW(44) == RdcuSvcClockMs(), "the clock at the copy");
}

static void TestSnapshot(void)
{
    RDCU_SIZE n;
    USB_DEV *d;
    RDCU_U32 at;
    RDCU_U32 i;

    Fresh("the snapshot");
    n = 7;
    CHECK(UsbCtlSnapshot((RDCU_CTL *)(void *)Hc, &MSnap, SnapImg, sizeof(SnapImg), RDCU_NULL) == RDCU_E_PARAM,
          "no count's storage");
    CHECK(UsbCtlSnapshot((RDCU_CTL *)(void *)Hc, &MSnap, RDCU_NULL, sizeof(SnapImg), &n) == RDCU_E_PARAM && n == 0,
          "no buffer");
    n = 7;
    CHECK(Snap(47, &n) == RDCU_E_PARAM && n == 0 && SnapImg[0] == 0xEE, "below the header: nothing written");

    /* not started: no register read, no port, no device */
    M.RegReads = 0;
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && n == 292, "not started: 292 bytes");
    SnapHead(292, 292, RDCU_SNAPF_NO_REGISTERS);
    CHECK(M.RegReads == 0, "the registers not asked before the start");
    CHECK(SW(48) == 116 && SW(52) == 22 && SW(56) == 204 && SW(60) == 17 && SW(64) == 272 && SW(68) == 3 &&
              SW(72) == 284 && SW(76) == 0 && SW(80) == 3 && SW(84) == 284 && SW(88) == 2 && SW(92) == 292 &&
              SW(96) == 0 && SW(100) == 8 && SW(104) == 292 && SW(108) == 0 && SW(112) == 5,
          "the body's head: each part's place and count");
    CHECK(SW(116) == (0x1033UL | (0x0035UL << 16)) && (SW(116 + 8) & RDCU_SNAPSF_RUNNING) == 0, "the state: the ids, not running");
    CHECK(SW(272) == RDCU_SNAP_NONE && SW(280) == RDCU_SNAP_NONE, "the registers none");
    CHECK(SW(284) == 0xC0 && SW(288) == 0xC1, "the schedule's words");
    CHECK(SnapImg[292] == 0xEE, "nothing past the image");

    /* started, a device on port 1, its two pipes */
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    CHECK(Hc->Counts[RDCU_CTLC_STARTS] == 1 && Hc->Counts[RDCU_CTLC_STARTS_FAILED] == 0, "a start counted");
    d = Attach();
    CHECK(d != NULL, "attached");
    if (d == NULL) {
        Finish();
        return;
    }
    TwoQueued(d);
    M.RegReads = 0;
    M.RegReadsUnlocked = 0;
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && n == 408, "a device and three pipes: 408 bytes");
    SnapHead(408, 408, 0);
    CHECK(M.RegReads == 1 && M.RegReadsUnlocked == 0, "the registers read once, inside the hold");
    CHECK(SW(76) == 2 && SW(80) == 3 && SW(84) == 308 && SW(92) == 316 && SW(96) == 1 && SW(104) == 348 &&
              SW(108) == 3,
          "two ports, one device, three pipes");
    CHECK((SW(116 + 8) & RDCU_SNAPSF_RUNNING) && SW(116 + 12) == 2, "running, two ports");
    for (i = 0; i < RDCU_CTLC_WORDS; i++) {
        CHECK(SW(204 + 4 * i) == Hc->Counts[i], "the counters as held");
    }
    CHECK(SW(272) == 0xA0 && SW(276) == 0xA1 && SW(280) == 0xA2, "the registers as read");
    CHECK(SW(284) == 0xB1 && SW(288) == Hc->PortSeen[1] && SW(292) == Hc->PortRetry[1] && SW(296) == 0xB2 &&
              SW(300) == Hc->PortSeen[2],
          "each port: its register, the poll's status, its attempts");
    CHECK((SW(288) & PS_CONNECT) && SW(300) == 0, "port 1 seen connected, port 2 empty");
    at = 316;
    CHECK((SW(at) & 0xFF) == d->Index && ((SW(at) >> 8) & 0xFF) == 1 && ((SW(at + 4) & 0xFF) == 1) &&
              ((SW(at + 4) >> 16) & 0xFF) == 0xFF && ((SW(at + 4) >> 24) & 0xFF) == 0xFF,
          "the device: its slot, address 1, port 1, no parent, no TT hub");
    CHECK(SW(at + 20) == d->Gen, "its generation");
    at = 348;
    CHECK((SW(at) & 0xFF) == d->Index && ((SW(at) >> 8) & 0xFF) == 0x00, "the default pipe first");
    CHECK(((SW(at + 20) >> 8) & 0xFF) == 0x03 && ((SW(at + 40) >> 8) & 0xFF) == 0x82,
          "then the list's pipes in its order, B before A");
    CHECK((SW(at + 28) & RDCU_SNAPPF_OPENED) && (SW(at + 28) & RDCU_SNAPPF_QUEUED), "B open, a transfer queued");

    /* cut at max */
    CHECK(Snap(48, &n) == RDCU_OK && n == 48 && SnapImg[48] == 0xEE, "48: the header alone");
    SnapHead(48, 408, RDCU_SNAPF_CUT_BY_MAX);
    CHECK(Snap(51, &n) == RDCU_OK && n == 48 && SnapImg[48] == 0xEE, "a word not whole is not written");
    CHECK(Snap(407, &n) == RDCU_OK && n == 404 && SnapImg[404] == 0xEE && SW(28) == RDCU_SNAPF_CUT_BY_MAX,
          "a byte short: the last word left out");
    CHECK(Snap(408, &n) == RDCU_OK && n == 408 && SW(28) == 0, "exactly whole");
    /* every max from the header to the whole: the whole words that fit, in
       every part, as the whole image has them, and nothing past them */
    {
        static unsigned char whole[1024];
        RDCU_SIZE mx;
        RDCU_SIZE k;
        int bad = 0;

        memcpy(whole, SnapImg, sizeof(whole));
        for (mx = 48; mx <= 408; mx++) {
            RDCU_SIZE want = 48 + ((mx - 48) / 4) * 4;

            if (Snap(mx, &n) != RDCU_OK || n != want || SW(12) != want || SW(16) != 408 ||
                SW(28) != (want < 408 ? RDCU_SNAPF_CUT_BY_MAX : 0UL)) {
                bad++;
            }
            for (k = 48; k < want; k++) {
                if (SnapImg[k] != whole[k]) {
                    bad++;
                }
            }
            for (k = want; k < sizeof(SnapImg); k++) {
                if (SnapImg[k] != 0xEE) {
                    bad++;
                }
            }
        }
        CHECK(bad == 0, "every max from 48 to 408: the words that fit, flagged, nothing past them");
    }

    /* the registers' rule */
    Hc->Sleeping = USB_SLEEP_KEPT;
    M.RegReads = 0;
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && M.RegReads == 0 && SW(28) == RDCU_SNAPF_NO_REGISTERS &&
              SW(272) == RDCU_SNAP_NONE && SW(284) == RDCU_SNAP_NONE && SW(288) == Hc->PortSeen[1],
          "asleep: not read, the poll's words still given");
    Hc->Sleeping = 0;
    Hc->Removed = 1;
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && M.RegReads == 0 && SW(28) == RDCU_SNAPF_NO_REGISTERS,
          "removed: not read");
    Hc->Removed = 0;
    Hc->Retired = 1;
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && M.RegReads == 0, "retired: not read");
    Hc->Retired = 0;
    M.NoRegs = 1;
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && M.RegReads == 1 && SW(28) == RDCU_SNAPF_NO_REGISTERS &&
              SW(272) == RDCU_SNAP_NONE,
          "the core not started by its own word: none");
    M.NoRegs = 0;
    M.NoSched = 1;
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && SW(308) == RDCU_SNAP_NONE && SW(312) == RDCU_SNAP_NONE,
          "no schedule: none");
    M.NoSched = 0;
    /* a parent pointer into no slot: FFh, never followed */
    d->Parent = (USB_DEV *)(void *)&Host;
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && ((SW(320) >> 16) & 0xFF) == 0xFF, "a parent of no slot: FFh");
    d->Parent = NULL;
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(Snap(sizeof(SnapImg), &n) == RDCU_OK && n == 408, "from deferred context");
    FhSetContext(FH_CTX_WORK);

    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    CHECK(Hc->Counts[RDCU_CTLC_STOPS] == 1, "the stop counted");
    ClosePipes();
    Finish();
    NoViolation();
}

/* A start the core refuses counted as failed; one refused before the core
   is asked is not counted (record 0072, section 3). */
static void TestStartCounts(void)
{
    Fresh("the starts counted");
    Start.Settings = NULL;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_PARAM, "refused before the core");
    CHECK(Hc->Counts[RDCU_CTLC_STARTS] == 0 && Hc->Counts[RDCU_CTLC_STARTS_FAILED] == 0, "not counted");
    FillStart();
    M.StartFail = USB_ERR_IO;
    CHECK(UsbCtlStart(Hc, &Start) == USB_ERR_IO, "the core's start fails");
    CHECK(Hc->Counts[RDCU_CTLC_STARTS_FAILED] == 1 && Hc->Counts[RDCU_CTLC_STARTS] == 0, "counted failed");
    M.StartFail = 0;
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "then started");
    CHECK(Hc->Counts[RDCU_CTLC_STARTS] == 1 && Hc->Counts[RDCU_CTLC_STARTS_FAILED] == 1, "counted");
    CHECK(UsbCtlLogClear((RDCU_CTL *)(void *)Hc) == RDCU_OK && Hc->Counts[RDCU_CTLC_LOG_CLEARS] == 1,
          "a clear counted, nothing else");
    CHECK(FhCtlHeld() == 0, "the clear's lock let go");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    NoViolation();
}

/* The root port poll's change lines (record 0072, section 6): one line and
   one count for each change, none on a poll that finds none. */
static void TestPortLines(void)
{
    RDCU_U32 nb = 0;
    USB_DEV *d;
    int lines;

    Fresh("the port lines");
    CHECK(UsbCtlStart(Hc, &Start) == USB_OK, "started");
    FhSetContext(FH_CTX_WORK);
    lines = FhLogLines;
    CHECK(UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE, "a pass, both ports empty");
    CHECK(FhLogLines == lines && Hc->Counts[RDCU_CTLC_PORT_CHANGES] == 0, "empty ports: no line, nothing counted");
    d = Attach();
    CHECK(d != NULL, "attached");
    CHECK(Hc->Counts[RDCU_CTLC_PORT_CHANGES] == 1 && (Hc->PortSeen[1] & PS_CONNECT) &&
              (Hc->PortSeen[1] & PS_ENABLE),
          "the connection seen once");
    lines = FhLogLines;
    CHECK(UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE && UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE, "two passes");
    CHECK(FhLogLines == lines && Hc->Counts[RDCU_CTLC_PORT_CHANGES] == 1, "no change: no line");
    M.Plugged = 0;
    CHECK(UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE, "unplugged");
    CHECK(Hc->Counts[RDCU_CTLC_PORT_CHANGES] == 2 && Hc->PortSeen[1] == 0, "the disconnection seen");
    CHECK(strstr(FhLogLast, "port 1: disconnected, disabled") != NULL || FhLogLines > lines,
          "a line for it");
    lines = FhLogLines;
    CHECK(UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE, "again");
    CHECK(FhLogLines == lines && Hc->Counts[RDCU_CTLC_PORT_CHANGES] == 2, "still none");
    /* a change bit alone, the bits the same: a line */
    M.Plugged = 1;
    M.Change = 1;
    M.Answer = 1;
    CHECK(UsbCtlWork(Hc, &nb) == RDCU_WORK_IDLE, "plugged again");
    CHECK(Hc->Counts[RDCU_CTLC_PORT_CHANGES] == 3, "seen");
    CHECK(UsbCtlStop(Hc, FALSE), "stopped");
    Finish();
    NoViolation();
}

static void TestStatus(void)
{
    Case = "statuses";
    CHECK(UsbCtlStatus(USB_OK) == RDCU_OK, "ok");
    CHECK(UsbCtlStatus(USB_ERR_STALL) == RDCU_E_STALL, "stall");
    CHECK(UsbCtlStatus(USB_ERR_ABORTED) == RDCU_E_CANCELLED, "aborted is cancelled");
    CHECK(UsbCtlStatus(USB_ERR_NODEV) == RDCU_E_GONE, "nodev is gone");
    CHECK(UsbCtlStatus(USB_ERR_BUSY) == RDCU_E_BUSY, "busy");
    CHECK(UsbCtlStatus(USB_ERR_DMAKEPT) == RDCU_E_FAILED, "kept is failed");
    CHECK(UsbCtlStatus(USB_ERR_NOBW) == RDCU_E_NOBW, "nobw");
    CHECK(UsbCtlStatus(USB_ERR_LOST) == RDCU_E_LOST, "lost");
    CHECK(UsbCtlStatus(-99) == RDCU_E_FAILED, "another failed");
}

int main(void)
{
    TestCreate();
    TestStartChecks();
    TestEnumerate();
    TestKick();
    TestSyncCancelled(RDCU_CANCEL_STOPPING, USB_ERR_ABORTED);
    TestSyncCancelled(RDCU_CANCEL_GONE, USB_ERR_NODEV);
    TestSyncEnded();
    TestAbandoned();
    TestEnumLeft();
    TestResetLeft(USB_REQ_SET_ADDRESS, 0);
    TestResetLeft(USB_REQ_GET_DESCRIPTOR, USB_DT_DEVICE);
    TestResetCancelled();
    TestTtCancelled();
    TestHubSpent(FALSE);
    TestHubSpent(TRUE);
    TestStopProven();
    TestStopUnproven();
    TestStopGone(TRUE);
    TestStopGone(FALSE);
    TestNotices();
    TestTwoStarts();
    TestIdentity(HC_UHCI, RDCU_LOG_CORE_UHCI, RDCU_PCI_CLASS_UHCI);
    TestIdentity(HC_OHCI, RDCU_LOG_CORE_OHCI, RDCU_PCI_CLASS_OHCI);
    TestIdentity(HC_EHCI, RDCU_LOG_CORE_EHCI, RDCU_PCI_CLASS_EHCI);
    TestSnapshot();
    TestStartCounts();
    TestPortLines();
    TestStatus();
    if (Fails == 0) {
        printf("test_ctlcommon: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ctlcommon: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
