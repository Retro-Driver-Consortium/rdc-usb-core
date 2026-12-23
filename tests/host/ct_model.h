/*
 * ct_model.h - a model core of two controllers over src/common's contract
 * build, with a hub and full and high speed devices that answer their
 * control requests, for the interim seam's cases of the shared layer that
 * move onto the fake host of the contract (release 2, task 2.3-2;
 * docs/testing/seam-cases-common.md). Included once by test_ct_drain.c,
 * test_ct_hub.c and test_ct_sleep.c, after usbnt.h and fakehost.h, with
 * CHECK, Case, Checks and Fails defined by the suite. Its functions and
 * data have external linkage, so that a suite that uses only some of them
 * builds with no warning.
 *
 * The model (CM, one per controller, each with its own RDCU_HOST): a
 * table of operations (HCD_OPS) that counts what it is asked; a start that
 * gives two root ports (CM.Ports) and a stop that may leave the halt
 * unseen (DmaKept); root ports whose status the case sets (CM.Port, PS_*
 * bits); a submit that keeps each transfer in flight; a poll, in deferred
 * context, that answers each control transfer in flight from the device
 * model (CmAnswer) and leaves every other transfer for the case to end
 * (CmEnd); a cancel that drops a pipe's transfers and, for a split that
 * was in flight behind a high speed hub, reports it for a Clear TT
 * Buffer, as the EHCI core's cancel does (record 0023, section 2); a
 * release that may refuse or end a held transfer.
 *
 * The device model: on a root port, a hub (CM.HubRoot) or a plain device;
 * on a hub's port, a plain device of the speed the case gives. A plain
 * device has one vendor interface with a bulk IN endpoint 2, a bulk OUT
 * endpoint 1 and an interrupt IN endpoint 3. The hub (USB 2.0, sections
 * 11.23 and 11.24) has a device descriptor of the protocol the case sets
 * and the configuration descriptor the case gives (CmHubCfgSet), a hub
 * descriptor of its ports, each port's status and change bits, and
 * answers SET_INTERFACE, CLEAR_TT_BUFFER and a plain device's control
 * transfers as each case says (CM_OK, CM_STALL, CM_NONE: left in flight,
 * so that the shared layer's 1,000 ms ends it, CM_XACT: a split's
 * transaction error, reported). Every setup packet is kept in order with
 * the device it went to (CmSeenAt), and every line of the shared layer's
 * log (CmLog).
 *
 * The runner: each host's wait hook, which the fake runs at each virtual
 * millisecond of a sleep or a wait, in deferred context, makes its own
 * controller's deferred run (UsbCtlDeferred), then the case's hook.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef CT_MODEL_H
#define CT_MODEL_H

#define CM_MAX          2
#define CM_FLIGHT       32
#define CM_SEEN_MAX     256
#define CM_HUB_PORTS    4
#define CM_LOG_MAX      64

#define CM_OK           0
#define CM_STALL        1
#define CM_NONE         2
#define CM_XACT         3

typedef struct CmSeen {
    USB_DEV    *Dev;
    UCHAR       Setup[8];
} CM_SEEN;

typedef struct CmHubPort {
    UCHAR       Present;        /* a device on the port */
    UCHAR       Speed;          /* its speed, USB_SPEED_* */
    USHORT      Status;         /* wPortStatus */
    USHORT      Change;         /* wPortChange */
} CM_HUB_PORT;

typedef struct Cm {
    USB_HC     *Hc;
    RDCU_HOST   Host;
    RDCU_SETTING Settings[RDCU_SET_COUNT];
    RDCU_START  Start;
    int         Starts, Stops, Polls, PollsNotDeferred, Submits, Cancels, Releases, Retires;
    int         PipeOpens, PipeCloses, DevInits, DevFrees, PortReads, Ints;
    int         Ports;              /* root ports given at the start */
    ULONG       Port[USB_MAX_PORTS + 1];
    UCHAR       PortSpeed[USB_MAX_PORTS + 1];
    int         HaltUnseen;         /* the stop leaves DmaKept set */
    int         StartFail;
    int         SubmitAnswer;       /* answered by Submit for a transfer that is not control */
    int         ReleaseAnswer;      /* the release's answer */
    int         Answer;             /* the poll answers the control transfers in flight */
    int         IrqPending;         /* the next Interrupt claims */
    USB_XFER   *Flight[CM_FLIGHT];
    int         NFlight;
    USB_XFER   *EndAtRelease;       /* a transfer the core holds, ended by its release */
    /* the hub */
    int         HubRoot;            /* the root port the hub is on, 0 none */
    UCHAR       HubProto;           /* bDeviceProtocol of its device descriptor */
    UCHAR       HubPorts;
    CM_HUB_PORT HubPort[CM_HUB_PORTS + 1];
    int         SetIf[2];           /* the answer to SET_INTERFACE of setting 0 and of setting 1 */
    int         TtAnswer;           /* the answer to CLEAR_TT_BUFFER */
    int         DevAnswer;          /* a plain device's control answer */
    int         PortPowers;         /* SET_FEATURE(PORT_POWER) to the hub */
    int         SetIfs;             /* SET_INTERFACE requests to the hub */
    /* at the last SET_INTERFACE: HubMtt, the hub published, its status
       pipe open, the PORT_POWER requests before it */
    int         SetIfMtt, SetIfPublished, SetIfPipe, SetIfPowers;
    /* the last interrupt pipe opened: its device, endpoint and size */
    USB_DEV    *IntDev;
    UCHAR       IntEp;
    USHORT      IntMps;
} CM;

extern void (*UsbLogTap)(const char *Line);
extern CM Cm[CM_MAX];
extern RDCU_CORE CmCore;
extern const HCD_OPS CmOps;
extern CM_SEEN CmSeenAt[CM_SEEN_MAX];
extern int CmNSeen;
extern UCHAR CmHubCfg[128];
extern int CmHubCfgLen;
extern void (*CmCaseHook)(CM *m);
extern char CmLog[CM_LOG_MAX][128];
extern int CmNLog;

CM *CmOf(USB_HC *hc);
CM *CmByHost(RDCU_HOST *h);
void CmFresh(void);
void CmFillStart(CM *m);
USB_HC *CmNew(int i, UCHAR type);
int CmStartIt(CM *m);
void CmFinish(CM *m);
void CmDeferred(CM *m);
void CmWork(CM *m);
USB_DEV *CmAttach(CM *m, int port, UCHAR speed);
void CmEnd(USB_XFER *x, LONG status, int report);
void CmDrop(CM *m, USB_XFER *x);
int CmInFlight(USB_XFER *x);
int CmClears(int from, USB_DEV *hub);
const UCHAR *CmClearAt(int from, USB_DEV *hub, int k);
void CmCheckClear(const UCHAR *s, UCHAR ep, UCHAR addr, UCHAR type, UCHAR in, USHORT port);
void CmHubCfgSet(const UCHAR *ifs, int len);
USB_DEV *CmChild(USB_DEV *hub, int port);
void CmPrep(USB_XFER *x, USB_PIPE *p, UCHAR *buf, USB_XFER_DONE done);
int CmOpen(USB_PIPE *p, USB_DEV *d, UCHAR ep, UCHAR in, UCHAR type, USHORT mps);
int CmLogCount(const char *text);
void NoViolation(void);

/* ---- The model's state ---------------------------------------------- */

CM Cm[CM_MAX];
RDCU_CORE CmCore;
CM_SEEN CmSeenAt[CM_SEEN_MAX];
int CmNSeen;
UCHAR CmHubCfg[128];
int CmHubCfgLen;
void (*CmCaseHook)(CM *m);
char CmLog[CM_LOG_MAX][128];
int CmNLog;

CM *CmOf(USB_HC *hc)
{
    int i;

    for (i = 0; i < CM_MAX; i++) {
        if (Cm[i].Hc == hc) {
            return &Cm[i];
        }
    }
    return &Cm[0];
}

CM *CmByHost(RDCU_HOST *h)
{
    int i;

    for (i = 0; i < CM_MAX; i++) {
        if (&Cm[i].Host == h) {
            return &Cm[i];
        }
    }
    return &Cm[0];
}

/* ---- The table ------------------------------------------------------ */

static int CmStart(USB_HC *hc)
{
    CM *m = CmOf(hc);

    m->Starts++;
    if (m->StartFail) {
        return m->StartFail;
    }
    hc->Running = 1;
    hc->NumPorts = (UCHAR)m->Ports;
    hc->MaxXfer = 4096;
    hc->QueueOk = 1;
    hc->IsoOk = 1;
    return USB_OK;
}

static void CmStop(USB_HC *hc)
{
    CM *m = CmOf(hc);
    OS_IRQL t;

    m->Stops++;
    t = HsLock(hc);
    hc->Running = 0;
    if (m->HaltUnseen) {
        hc->DmaKept = 1;
    }
    HsUnlock(hc, t);
}

static ULONG CmPortStatus(USB_HC *hc, int port)
{
    CM *m = CmOf(hc);

    m->PortReads++;
    return port >= 1 && port <= USB_MAX_PORTS ? m->Port[port] : 0;
}

static void CmPortClearChange(USB_HC *hc, int port)
{
    CmOf(hc)->Port[port] &= ~(ULONG)PS_CHANGE;
}

static int CmPortReset(USB_HC *hc, int port, UCHAR *speed)
{
    CM *m = CmOf(hc);

    m->Port[port] |= PS_ENABLE;
    *speed = m->PortSpeed[port];
    return USB_OK;
}

static void CmPortDisable(USB_HC *hc, int port)
{
    CmOf(hc)->Port[port] &= ~(ULONG)PS_ENABLE;
}

static int CmDevInit(USB_DEV *d)
{
    CmOf(d->Hc)->DevInits++;
    return USB_OK;
}

static void CmDevFree(USB_DEV *d)
{
    CmOf(d->Hc)->DevFrees++;
}

static int CmPipeOpen(USB_PIPE *p)
{
    CM *m = CmOf(p->Dev->Hc);

    m->PipeOpens++;
    p->HcPriv = p;
    if (p->Type == USB_EP_INTERRUPT) {
        m->IntDev = p->Dev;
        m->IntEp = (UCHAR)(p->Endpoint | (p->DirIn ? 0x80 : 0));
        m->IntMps = p->MaxPacket;
    }
    return USB_OK;
}

static void CmPipeClose(USB_PIPE *p)
{
    CM *m = CmOf(p->Dev->Hc);

    m->PipeCloses++;
    if (m->IntDev == p->Dev && p->Type == USB_EP_INTERRUPT) {
        m->IntDev = NULL;
    }
    p->HcPriv = NULL;
}

/* lock held */
static int CmSubmit(USB_XFER *x)
{
    CM *m = CmOf(x->Pipe->Dev->Hc);

    m->Submits++;
    if (x->Pipe->Type != USB_EP_CONTROL && m->SubmitAnswer != USB_OK) {
        return m->SubmitAnswer;
    }
    if (m->NFlight < CM_FLIGHT) {
        m->Flight[m->NFlight++] = x;
    }
    return USB_OK;
}

void CmDrop(CM *m, USB_XFER *x)
{
    int i, j = 0;

    for (i = 0; i < m->NFlight; i++) {
        if (m->Flight[i] != x) {
            m->Flight[j++] = m->Flight[i];
        }
    }
    m->NFlight = j;
}

int CmInFlight(USB_XFER *x)
{
    CM *m = CmOf(x->Pipe->Dev->Hc);
    int i;

    for (i = 0; i < m->NFlight; i++) {
        if (m->Flight[i] == x) {
            return 1;
        }
    }
    return 0;
}

/* no lock held on entry (UsbCancelPipe): a split in flight on a pipe
   behind a high speed hub reported, as EhciCancel reports one (record
   0023, section 2); UsbTtClearReport keeps only control and bulk */
static void CmCancel(USB_PIPE *p)
{
    CM *m = CmOf(p->Dev->Hc);
    OS_IRQL t;
    int i, j = 0, split = 0;

    m->Cancels++;
    t = HsLock(p->Dev->Hc);
    for (i = 0; i < m->NFlight; i++) {
        if (m->Flight[i]->Pipe == p) {
            split = 1;
        } else {
            m->Flight[j++] = m->Flight[i];
        }
    }
    m->NFlight = j;
    if (split && p->Dev->TtHub != NULL) {
        UsbTtClearReport(p);
    }
    HsUnlock(p->Dev->Hc, t);
}

/* Lock held. A transfer ended as the controller would end it, a split's
   error reported for a Clear TT Buffer when report is set, as the EHCI
   core's CheckQh does for an error that is not a stall (record 0023). */
static void CmEndLocked(USB_XFER *x, LONG status, int report)
{
    CmDrop(CmOf(x->Pipe->Dev->Hc), x);
    UsbXferDone(x, status, status == USB_OK ? x->Length : 0);
    if (report && x->Pipe->Dev->TtHub != NULL) {
        UsbTtClearReport(x->Pipe);
    }
}

void CmEnd(USB_XFER *x, LONG status, int report)
{
    USB_HC *hc = x->Pipe->Dev->Hc;
    int ctx = FhContext();
    OS_IRQL t;

    FhSetContext(FH_CTX_DEFERRED);
    t = HsLock(hc);
    CmEndLocked(x, status, report);
    HsUnlock(hc, t);
    FhSetContext(ctx);
}

/* ---- The device model ----------------------------------------------- */

static const UCHAR CmDevDesc[18] = {
    18, 1, 0x00, 0x02, 0, 0, 0, 64, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 0, 1
};
static const UCHAR CmCfgDesc[39] = {
    9, 2, 39, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 3, 0xFF, 0, 0, 0,
    7, 5, 0x82, 2, 64, 0, 0,
    7, 5, 0x01, 2, 64, 0, 0,
    7, 5, 0x83, 3, 8, 0, 4
};
static const UCHAR CmHubDev[18] = {
    18, 1, 0x00, 0x02, 9, 0, 1, 64, 0x34, 0x12, 0x79, 0x56, 0, 1, 0, 0, 0, 1
};

/* the hub's configuration descriptor: its header, then ifs */
void CmHubCfgSet(const UCHAR *ifs, int len)
{
    memset(CmHubCfg, 0, sizeof(CmHubCfg));
    CmHubCfg[0] = 9;
    CmHubCfg[1] = USB_DT_CONFIG;
    CmHubCfg[2] = (UCHAR)(9 + len);
    CmHubCfg[4] = 1;
    CmHubCfg[5] = 1;
    CmHubCfg[7] = 0xE0;
    CmHubCfg[8] = 50;
    memcpy(CmHubCfg + 9, ifs, (size_t)len);
    CmHubCfgLen = 9 + len;
}

static int CmIsHub(CM *m, USB_DEV *d)
{
    return m->HubRoot != 0 && d->Parent == NULL && d->RootPort == m->HubRoot;
}

/* the hub's port: its status word now (USB 2.0, section 11.24.2.7) */
static void CmHubPortNow(CM *m, int port)
{
    CM_HUB_PORT *hp = &m->HubPort[port];

    if (!hp->Present) {
        hp->Status &= 0x0100;
        return;
    }
    hp->Status |= 0x0001;
    if (hp->Speed == USB_SPEED_LOW) {
        hp->Status |= 0x0200;
    } else if (hp->Speed == USB_SPEED_HIGH) {
        hp->Status |= 0x0400;
    }
}

/* lock held, in the poll: a control transfer answered; 0 when it stays in
   flight. Hc[6] and Hc[7], the core's words of the transfer, are the
   model's marks that it was seen and counted. */
static int CmAnswer(CM *m, USB_XFER *x)
{
    USB_DEV *d = x->Pipe->Dev;
    const UCHAR *s = x->Setup != NULL ? x->Setup : d->Page;
    ULONG len = (ULONG)(s[6] | (s[7] << 8));
    USHORT value = (USHORT)(s[2] | (s[3] << 8));
    USHORT index = (USHORT)(s[4] | (s[5] << 8));
    const UCHAR *data = NULL;
    static UCHAR st[4];
    static UCHAR hd[9];
    static UCHAR hdev[18];
    ULONG n = 0;
    int hub = CmIsHub(m, d);
    int ans = CM_OK;

    if (!x->Hc[7]) {
        x->Hc[7] = 1;
        if (CmNSeen < CM_SEEN_MAX) {
            CmSeenAt[CmNSeen].Dev = d;
            memcpy(CmSeenAt[CmNSeen].Setup, s, 8);
            CmNSeen++;
        }
    }
    if (hub && s[0] == 0x23 && s[1] == 8) {
        ans = m->TtAnswer;                          /* CLEAR_TT_BUFFER */
    } else if (hub && s[0] == 0x01 && s[1] == USB_REQ_SET_INTERFACE) {
        if (!x->Hc[6]) {
            x->Hc[6] = 1;
            m->SetIfs++;
            m->SetIfMtt = d->HubMtt;
            m->SetIfPublished = (d->Hc->Hubs[d->Index] != NULL);
            m->SetIfPipe = (m->IntDev == d);
            m->SetIfPowers = m->PortPowers;
        }
        ans = m->SetIf[value ? 1 : 0];
    } else if (hub && s[0] == 0xA0 && s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_HUB) {
        hd[0] = 9;
        hd[1] = USB_DT_HUB;
        hd[2] = m->HubPorts;
        hd[3] = 0x09;
        hd[4] = 0;
        hd[5] = 50;
        hd[6] = 0;
        hd[7] = 0;
        hd[8] = 0xFF;
        data = hd;
        n = sizeof(hd);
    } else if (hub && s[0] == 0xA3 && s[1] == USB_REQ_GET_STATUS) {
        memset(st, 0, sizeof(st));
        if (index >= 1 && index <= m->HubPorts) {
            CmHubPortNow(m, index);
            st[0] = (UCHAR)m->HubPort[index].Status;
            st[1] = (UCHAR)(m->HubPort[index].Status >> 8);
            st[2] = (UCHAR)m->HubPort[index].Change;
            st[3] = (UCHAR)(m->HubPort[index].Change >> 8);
        }
        data = st;
        n = 4;
    } else if (hub && s[0] == 0x23 && s[1] == USB_REQ_SET_FEATURE) {
        if (value == 8) {
            m->PortPowers++;
            if (index >= 1 && index <= m->HubPorts) {
                m->HubPort[index].Status |= 0x0100;
            }
        } else if (value == 4 && index >= 1 && index <= m->HubPorts) {
            if (m->HubPort[index].Present) {
                m->HubPort[index].Status |= 0x0002;
            }
            m->HubPort[index].Change |= 0x0010;
        }
    } else if (hub && s[0] == 0x23 && s[1] == USB_REQ_CLEAR_FEATURE) {
        if (index >= 1 && index <= m->HubPorts && value >= 16 && value <= 20) {
            m->HubPort[index].Change &= (USHORT)~(1u << (value - 16));
        } else if (index >= 1 && index <= m->HubPorts && value == 1) {
            m->HubPort[index].Status &= (USHORT)~0x0002;
        }
    } else if (s[0] == 0x80 && s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_DEVICE) {
        if (hub) {
            memcpy(hdev, CmHubDev, sizeof(hdev));
            hdev[6] = m->HubProto;
            data = hdev;
        } else {
            data = CmDevDesc;
            ans = m->DevAnswer;
        }
        n = 18;
    } else if (s[0] == 0x80 && s[1] == USB_REQ_GET_DESCRIPTOR && s[3] == USB_DT_CONFIG) {
        if (hub) {
            data = CmHubCfg;
            n = (ULONG)CmHubCfgLen;
        } else {
            data = CmCfgDesc;
            n = sizeof(CmCfgDesc);
            ans = m->DevAnswer;
        }
    } else if (!hub && s[1] != USB_REQ_SET_ADDRESS) {
        ans = m->DevAnswer;
    }
    if (ans == CM_NONE) {
        return 0;
    }
    if (ans == CM_STALL) {
        CmEndLocked(x, USB_ERR_STALL, 0);
        return 1;
    }
    if (ans == CM_XACT) {
        CmEndLocked(x, USB_ERR_IO, 1);
        return 1;
    }
    if (n > len) {
        n = len;
    }
    if (data != NULL && n != 0) {
        memcpy(x->Buf, data, n);
    }
    CmDrop(m, x);
    UsbXferDone(x, USB_OK, n);
    return 1;
}

/* lock held, deferred context alone */
static void CmPoll(USB_HC *hc)
{
    CM *m = CmOf(hc);
    USB_XFER *ctl[CM_FLIGHT];
    int i, n = 0;

    m->Polls++;
    if (FhContext() != FH_CTX_DEFERRED) {
        m->PollsNotDeferred++;
    }
    if (!m->Answer) {
        return;
    }
    for (i = 0; i < m->NFlight; i++) {
        if (m->Flight[i]->Pipe->Type == USB_EP_CONTROL) {
            ctl[n++] = m->Flight[i];
        }
    }
    for (i = 0; i < n; i++) {
        (void)CmAnswer(m, ctl[i]);
    }
}

static BOOLEAN CmInterrupt(USB_HC *hc)
{
    CM *m = CmOf(hc);

    m->Ints++;
    if (m->IrqPending) {
        m->IrqPending = 0;
        return TRUE;
    }
    return FALSE;
}

static int CmRelease(USB_HC *hc)
{
    CM *m = CmOf(hc);
    USB_XFER *x = m->EndAtRelease;
    OS_IRQL t;

    m->Releases++;
    if (x != NULL) {
        m->EndAtRelease = NULL;
        t = HsLock(hc);
        UsbXferDone(x, USB_ERR_ABORTED, 0);
        HsUnlock(hc, t);
    }
    return m->ReleaseAnswer;
}

static void CmRetire(USB_HC *hc, BOOLEAN proven)
{
    CM *m = CmOf(hc);

    (void)proven;
    m->Retires++;
    m->NFlight = 0;
}

const HCD_OPS CmOps = {
    "model", CmStart, CmStop, CmPortStatus, CmPortClearChange, CmPortReset, CmPortDisable,
    CmDevInit, NULL, NULL, CmDevFree, CmPipeOpen, CmPipeClose, CmSubmit, CmCancel,
    NULL, CmPoll, CmInterrupt, NULL, CmRelease, NULL, NULL, NULL, NULL, NULL, NULL,
    CmRetire
};

/* ---- The runner and the set-up -------------------------------------- */

static void CmHook(RDCU_HOST *h, void *c)
{
    CM *m = CmByHost(h);

    (void)c;
    if (m->Hc != NULL) {
        UsbCtlDeferred(m->Hc);
    }
    if (CmCaseHook != NULL) {
        CmCaseHook(m);
    }
}

/* each line of the shared layer's log kept, as its formatter gives it */
static void CmLogTap(const char *line)
{
    if (CmNLog < CM_LOG_MAX) {
        strncpy(CmLog[CmNLog], line, sizeof(CmLog[0]) - 1);
        CmLog[CmNLog][sizeof(CmLog[0]) - 1] = 0;
        CmNLog++;
    }
}

/* the lines kept that hold text */
int CmLogCount(const char *text)
{
    int i, n = 0;

    for (i = 0; i < CmNLog; i++) {
        if (strstr(CmLog[i], text) != NULL) {
            n++;
        }
    }
    return n;
}

void CmFillStart(CM *m)
{
    RDCU_U32 i;

    memset(&m->Start, 0, sizeof(m->Start));
    for (i = 0; i < RDCU_SET_COUNT; i++) {
        m->Settings[i].Id = i;
        m->Settings[i].State = RDCU_SET_FOUND;
        m->Settings[i].Value = 0;
    }
    m->Settings[RDCU_SET_XHCI_EXTENDED_TBC].State = RDCU_SET_ABSENT;
    m->Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_ABSENT;
    m->Settings[RDCU_SET_XHCI_PACKET_ALIGN].State = RDCU_SET_ABSENT;
    m->Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT;
    m->Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_ABSENT;
    m->Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT;
    m->Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = 5000;
    m->Settings[RDCU_SET_DEBUG_LEVEL].Value = LOG_DBG;
    m->Settings[RDCU_SET_USB3_HUBS].Value = 1;
    m->Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0xFFFFFFFFUL;
    m->Settings[RDCU_SET_MAX_PCI_BUS].Value = 255;
    m->Start.Version = RDCU_CONTRACT_VERSION;
    m->Start.Size = sizeof(RDCU_START);
    m->Start.Settings = m->Settings;
    m->Start.SettingCount = RDCU_SET_COUNT;
    m->Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    m->Start.PciCommand = 0x0006;
    m->Start.PciCommandValid = RDCU_TRUE;
}

/* the fake, the models and the log back to their start; work context */
void CmFresh(void)
{
    int i;

    FhReset();
    memset(Cm, 0, sizeof(Cm));
    for (i = 0; i < CM_MAX; i++) {
        FhHostInit(&Cm[i].Host);
        Cm[i].Host.WaitHook = CmHook;
        Cm[i].Ports = 2;
        Cm[i].Answer = 1;
        Cm[i].HubPorts = CM_HUB_PORTS;
        CmFillStart(&Cm[i]);
    }
    CmNSeen = 0;
    CmCaseHook = NULL;
    CmNLog = 0;
    UsbLogTap = CmLogTap;
    FhSetContext(FH_CTX_WORK);
}

/* controller i created, of type; work context */
USB_HC *CmNew(int i, UCHAR type)
{
    RDCU_PCI_ID id;
    USB_HC *hc = NULL;

    memset(&id, 0, sizeof(id));
    id.Vendor = 0x1033;
    id.Device = (RDCU_U32)(0x0035 + i);
    id.Class = RDCU_PCI_CLASS_OHCI;
    CHECK(UsbCtlNew(&Cm[i].Host, &id, &CmCore, &CmOps, type, &hc) == USB_OK && hc != NULL, "a controller created");
    Cm[i].Hc = hc;
    if (hc != NULL) {
        hc->Index = (UCHAR)i;
    }
    return hc;
}

int CmStartIt(CM *m)
{
    FhSetContext(FH_CTX_WORK);
    return UsbCtlStart(m->Hc, &m->Start);
}

/* the stop order's rest: the stop (when running), the close, the release
   and the destroy; work context */
void CmFinish(CM *m)
{
    if (m->Hc == NULL) {
        return;
    }
    FhSetContext(FH_CTX_WORK);
    if (m->Hc->Running) {
        (void)UsbCtlStop(m->Hc, FALSE);
    }
    UsbCtlClose(m->Hc);
    UsbCtlRelease(m->Hc);
    UsbCtlFree(m->Hc);
    m->Hc = NULL;
}

void CmDeferred(CM *m)
{
    int ctx = FhContext();

    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(m->Hc);
    FhSetContext(ctx);
}

void CmWork(CM *m)
{
    RDCU_U32 nb = 0;
    int ctx = FhContext();

    FhSetContext(FH_CTX_WORK);
    (void)UsbCtlWork(m->Hc, &nb);
    FhSetContext(ctx);
}

/* a device of speed connected to root port port, enumerated by a work
   pass; NULL when none was */
USB_DEV *CmAttach(CM *m, int port, UCHAR speed)
{
    m->Port[port] = PS_CONNECT | PS_CHANGE;
    m->PortSpeed[port] = speed;
    CmWork(m);
    return m->Hc->RootDev[port];
}

/* the hub's child on port, as the hub class attached it */
USB_DEV *CmChild(USB_DEV *hub, int port)
{
    int i;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *d = &hub->Hc->Devs[i];
        if (d->InUse && d->Parent == hub && d->Port == port) {
            return d;
        }
    }
    return NULL;
}

/* the CLEAR_TT_BUFFER requests to hub seen from from on */
int CmClears(int from, USB_DEV *hub)
{
    int i, n = 0;

    for (i = from; i < CmNSeen; i++) {
        if (CmSeenAt[i].Dev == hub && CmSeenAt[i].Setup[0] == 0x23 && CmSeenAt[i].Setup[1] == 8) {
            n++;
        }
    }
    return n;
}

const UCHAR *CmClearAt(int from, USB_DEV *hub, int k)
{
    int i;

    for (i = from; i < CmNSeen; i++) {
        if (CmSeenAt[i].Dev == hub && CmSeenAt[i].Setup[0] == 0x23 && CmSeenAt[i].Setup[1] == 8 && k-- == 0) {
            return CmSeenAt[i].Setup;
        }
    }
    return NULL;
}

/* the request against USB 2.0, section 11.24.2.3, field by field */
void CmCheckClear(const UCHAR *s, UCHAR ep, UCHAR addr, UCHAR type, UCHAR in, USHORT port)
{
    USHORT v;

    CHECK(s != NULL, "a CLEAR_TT_BUFFER request");
    if (s == NULL) {
        return;
    }
    v = (USHORT)(s[2] | (s[3] << 8));
    CHECK(s[0] == 0x23, "bmRequestType 00100011B");
    CHECK(s[1] == 8, "bRequest CLEAR_TT_BUFFER (8)");
    CHECK((v & 0x0F) == ep, "wValue 3:0, the endpoint number");
    CHECK(((v >> 4) & 0x7F) == addr, "wValue 10:4, the device address");
    CHECK(((v >> 11) & 3) == type, "wValue 12:11, the endpoint type");
    CHECK(((v >> 13) & 3) == 0, "wValue 14:13, reserved, zero");
    CHECK(((v >> 15) & 1) == in, "wValue 15, the direction, IN as 1");
    CHECK((USHORT)(s[4] | (s[5] << 8)) == port, "wIndex, the TT port");
    CHECK(s[6] == 0 && s[7] == 0, "wLength 0");
}

void CmPrep(USB_XFER *x, USB_PIPE *p, UCHAR *buf, USB_XFER_DONE done)
{
    memset(x, 0, sizeof(*x));
    x->Pipe = p;
    x->Buf = buf;
    x->Phys = 0x9000;
    x->Length = 64;
    x->DirIn = p->DirIn;
    x->Complete = done;
}

int CmOpen(USB_PIPE *p, USB_DEV *d, UCHAR ep, UCHAR in, UCHAR type, USHORT mps)
{
    UCHAR ed[7];

    ed[0] = 7;
    ed[1] = USB_DT_ENDPOINT;
    ed[2] = (UCHAR)(ep | (in ? 0x80 : 0));
    ed[3] = type;
    ed[4] = (UCHAR)mps;
    ed[5] = (UCHAR)(mps >> 8);
    ed[6] = 4;
    memset(p, 0, sizeof(*p));
    return UsbOpenPipe(d, p, ed);
}

void NoViolation(void)
{
    int svc = 0, why = 0;

    if (FhViolationAt(0, &svc, &why)) {
        printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
    }
    CHECK(FhViolations() == 0, "no call the contract forbids");
}

#endif
