/*
 * usbhub.c - hub class driver for USB 1.1 / 2.0 hubs and the SuperSpeed
 * part of USB 3 hubs.
 */

#include "usbnt.h"

#define HUB_MAX_PORTS       15

#define HUB_PORT_CONNECTION 0
#define HUB_PORT_ENABLE     1
#define HUB_PORT_RESET      4
#define HUB_PORT_POWER      8
#define HUB_C_CONNECTION    16
#define HUB_C_ENABLE        17
#define HUB_C_SUSPEND       18
#define HUB_C_OVER_CURRENT  19
#define HUB_C_RESET         20

#define HPS_CONNECTION      0x0001
#define HPS_ENABLE          0x0002
#define HPS_OVER_CURRENT    0x0008
#define HPS_RESET           0x0010
#define HPS_POWER           0x0100
#define HPS_LOW_SPEED       0x0200
#define HPS_HIGH_SPEED      0x0400

/* SuperSpeed hubs */
#define HUB_REQ_SET_DEPTH   12
#define SSH_BH_RESET        28
#define SSH_C_LINK_STATE    25
#define SSH_C_CONFIG_ERROR  26
#define SSH_C_BH_RESET      29
#define SSPS_POWER          0x0200
#define SSPS_LINK_MASK      0x01E0
#define SSPS_LINK_INACTIVE  0x00C0      /* SS.Inactive (6 << 5) */
#define SSPC_BH_RESET       0x0020
#define SSPC_LINK_STATE     0x0040
#define SSPC_CONFIG_ERROR   0x0080

/* Clear TT Buffer (USB 2.0, section 11.24.2.3; design record 0023) */
#define HUB_REQ_CLEAR_TT_BUFFER 8
#define HUB_TT_CLEARS       8       /* entries per hub */
#define HUB_TT_WAIT_MS      2100    /* a sender already at work: its two requests' bound */

#define TT_FREE             0
#define TT_QUEUED           1
#define TT_SENDING          2

/*
 * One translator buffer to clear: a control or bulk endpoint of a full or
 * low speed device behind the hub's translator, after an error that is not
 * a stall or a cancel with a split in progress (record 0023, section 2).
 * Kept under the lock; the request itself is sent with no lock held.
 */
typedef struct _TT_CLEAR {
    UCHAR       State;          /* TT_* */
    UCHAR       Address;        /* the device's address when reported */
    UCHAR       Endpoint;
    UCHAR       Type;           /* USB_EP_CONTROL or USB_EP_BULK */
    UCHAR       DirIn;          /* bulk only; a control endpoint is cleared both ways */
    UCHAR       Port;           /* wIndex: the translator's port, 1 for a single translator */
    UCHAR       KeepAddr;       /* the device released, its address kept taken until sent */
    UCHAR       Pad;
    ULONG       Seq;            /* order of report: the oldest is sent first */
    USB_DEV    *Dev;            /* the device reported, for its release (UsbTtClearKeepAddress) */
    USB_PIPE   *Pipe;           /* held until sent; NULL once the pipe is closed */
} TT_CLEAR;

typedef struct _HUB {
    USB_DEV    *Dev;
    UCHAR       Ports;
    UCHAR       Changed;
    UCHAR       PollAll;
    UCHAR       IntrActive;
    UCHAR       IntrError;
    UCHAR       Ss;             /* SuperSpeed hub */
    UCHAR       Pad[2];
    ULONG       PowerGoodMs;
    ULONG       LastPoll;
    USB_PIPE    Intr;
    USB_XFER    Xfer;
    USB_DEV    *Child[HUB_MAX_PORTS + 1];
    ULONG       Retry[HUB_MAX_PORTS + 1];
    TT_CLEAR    TtClear[HUB_TT_CLEARS];
    struct _HUB *SpentNext;     /* detached, awaiting its callback (USB_HC.HubsSpent; UsbHubReap) */
    USB_HC     *Hc;             /* its controller, which its callback reads, not through Dev */
} HUB;

/* The hubs of a controller, by their device's index, the order of its
   reports and their wake are the controller's (USB_HC.Hubs, TtSeq and
   TtWake; design record 0056, section 5.1), read and written under the
   lock, but for the hub service's walk in the worker. */

/*
 * The hold ends: the transfers queued while it lasted are given to the
 * core in order, as UsbSubmit would have; one the core refuses, or one on a
 * device or controller gone since, ends with its error. TRUE when one ended
 * so, its callback then run by the caller's UsbPollAll. Lock held.
 */
static BOOLEAN TtRelease(USB_PIPE *p)
{
    /* the held requests given by the one function each reason's end
       calls, which leaves them while a cancel's gate is closed and gives a
       pipe of one transfer one at a time (design record 0056, section 5.2,
       question 1157) */
    p->TtHold = 0;
    return UsbDlFeed(p);
}

/* the address of a released device given back once no entry keeps it;
   lock held */
static void TtFreeAddress(HUB *h, UCHAR a)
{
    USB_HC *hc = h->Dev->Hc;
    int i;

    for (i = 0; i < HUB_TT_CLEARS; i++) {
        TT_CLEAR *t = &h->TtClear[i];
        if (t->State != TT_FREE && t->KeepAddr && t->Address == a) {
            return;
        }
    }
    if (a != 0 && a < 128) {
        hc->AddrMap[a >> 3] &= (UCHAR)~(1 << (a & 7));
    }
}

/* an entry ends, sent or dropped: its pipe released, its address given
   back; TRUE when a released transfer ended at once (TtRelease). Lock held */
static BOOLEAN TtEnd(HUB *h, TT_CLEAR *t)
{
    USB_PIPE *p = t->Pipe;
    UCHAR keep = t->KeepAddr;

    t->State = TT_FREE;
    t->KeepAddr = 0;
    t->Pipe = NULL;
    t->Dev = NULL;
    if (keep) {
        TtFreeAddress(h, t->Address);
    }
    return (BOOLEAN)(p != NULL && TtRelease(p));
}

/* The translator's port of a device behind a high speed hub, wIndex of
   its Clear TT Buffer request: its port on a hub whose multiple-TT setting
   is selected, 1 for a hub's single translator (USB 2.0, section
   11.24.2.3; design record 0046, section 6.1). Lock held. */
static UCHAR TtPortOf(USB_DEV *d)
{
    return (UCHAR)(d->TtHub->HubMtt ? d->TtPort : 1);
}

/* An entry names the translator buffer of Pipe's endpoint: the buffer is
   the translator's for a device address, endpoint number, type and, for
   bulk, direction (USB 2.0, section 11.17), so an entry is keyed by these,
   the address the device has now, and by the translator's port, since on a
   hub with a TT per port two ports never share a buffer (design record
   0046, section 6.1). Not by the device's slot or its Gen: Gen is given
   only at the end of enumeration, so two devices that fail in turn in one
   slot share it. Lock held. */
static BOOLEAN TtMatch(TT_CLEAR *t, USB_PIPE *Pipe)
{
    return (BOOLEAN)(t->Address == Pipe->Dev->Address && t->Endpoint == Pipe->Endpoint &&
                     t->Type == Pipe->Type && (Pipe->Type == USB_EP_CONTROL || t->DirIn == Pipe->DirIn) &&
                     t->Port == TtPortOf(Pipe->Dev));
}

void UsbTtClearReport(USB_PIPE *Pipe)
{
    USB_DEV *d = Pipe->Dev;
    USB_DEV *tt = d->TtHub;
    HUB *h;
    TT_CLEAR *free = NULL;
    int i;

    /* periodic splits are not held by the translator past their frame, and
       a high speed device has no translator (record 0023, section 2) */
    if (tt == NULL || tt->Gone || (Pipe->Type != USB_EP_CONTROL && Pipe->Type != USB_EP_BULK) ||
        d->Hc->Removed || d->Hc->Failed) {
        return;
    }
    h = (HUB *)tt->Hub;
    if (h == NULL) {
        return;
    }
    for (i = 0; i < HUB_TT_CLEARS; i++) {
        TT_CLEAR *t = &h->TtClear[i];
        if (t->State == TT_QUEUED && TtMatch(t, Pipe) && (t->Pipe == NULL || t->Pipe == Pipe)) {
            /* merged with the request already queued for the endpoint */
            t->Pipe = Pipe;
            Pipe->TtHold |= USB_TT_HELD;
            d->Hc->TtWake = 1;
            return;
        }
        if (t->State == TT_FREE && free == NULL) {
            free = t;
        }
    }
    if (free == NULL) {
        UsbLog(LOG_ERR, "device %u: no room to clear a TT buffer of endpoint %u\n", d->Index, Pipe->Endpoint);
        return;
    }
    free->State = TT_QUEUED;
    free->Address = d->Address;
    free->Endpoint = Pipe->Endpoint;
    free->Type = Pipe->Type;
    free->DirIn = Pipe->DirIn;
    free->Port = TtPortOf(d);
    free->KeepAddr = 0;
    free->Seq = ++d->Hc->TtSeq;
    free->Dev = d;
    free->Pipe = Pipe;
    Pipe->TtHold |= USB_TT_HELD;
    d->Hc->TtWake = 1;
}

BOOLEAN UsbTtClearTake(USB_HC *Hc)
{
    BOOLEAN wake = (BOOLEAN)(Hc->TtWake != 0);

    Hc->TtWake = 0;
    return wake;
}

/* the next entry of the controller to send: the oldest queued for Pipe, or
   with Pipe NULL the oldest queued no later than Upto; an entry whose hub sleeps with its
   controller is passed over, left queued with its pipe held and its
   address kept, for the first pass after the resume (design record 0042,
   section 4); lock held */
static TT_CLEAR *TtNext(USB_HC *Hc, USB_PIPE *Pipe, ULONG Upto, HUB **Hub)
{
    TT_CLEAR *best = NULL;
    int i;
    int k;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        HUB *h = Hc->Hubs[i];
        if (h == NULL || h->Dev->Sleeping) {
            continue;
        }
        for (k = 0; k < HUB_TT_CLEARS; k++) {
            TT_CLEAR *t = &h->TtClear[k];
            if (t->State != TT_QUEUED) {
                continue;
            }
            if (Pipe != NULL ? t->Pipe != Pipe : (LONG)(t->Seq - Upto) > 0) {
                continue;
            }
            if (best == NULL || (LONG)(t->Seq - best->Seq) < 0) {
                best = t;
                *Hub = h;
            }
        }
    }
    return best;
}

/* TRUE while an entry for Pipe waits on a hub that sleeps with its
   controller: the pipe stays held until the entry is sent (design record
   0042, section 4); lock held */
static BOOLEAN TtAsleep(USB_PIPE *Pipe)
{
    int i;
    int k;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        HUB *h = Pipe->Dev->Hc->Hubs[i];
        if (h == NULL || !h->Dev->Sleeping) {
            continue;
        }
        for (k = 0; k < HUB_TT_CLEARS; k++) {
            if (h->TtClear[k].State == TT_QUEUED && h->TtClear[k].Pipe == Pipe) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* TRUE while an entry for Pipe is being sent; lock held */
static BOOLEAN TtSending(USB_PIPE *Pipe)
{
    int i;
    int k;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        HUB *h = Pipe->Dev->Hc->Hubs[i];
        if (h == NULL) {
            continue;
        }
        for (k = 0; k < HUB_TT_CLEARS; k++) {
            if (h->TtClear[k].State == TT_SENDING && h->TtClear[k].Pipe == Pipe) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* CLEAR_TT_BUFFER to the hub's endpoint 0, high speed and never split:
   bmRequestType 23h, wValue as built by the caller, wIndex the translator's
   port, no data (USB 2.0, section 11.24.2.3) */
static int TtRequest(HUB *h, USHORT Value, UCHAR Port)
{
    return UsbControl(h->Dev, USB_RT_OUT | USB_RT_CLASS | USB_RT_OTHER, HUB_REQ_CLEAR_TT_BUFFER, Value, Port,
                      0, NULL, 1000, NULL);
}

/* One entry's request, then its end. A request that fails (stalled, or not
   answered in its 1,000 ms) is logged once and the hold released all the
   same: an endpoint held for ever would be worse than one that may fail
   again (record 0023, question 4). Worker context, no lock held. */
static void TtSendOne(HUB *h, TT_CLEAR *t)
{
    /* wValue: endpoint number 3:0, device address 10:4, endpoint type 12:11
       (0 control, 2 bulk, as USB_EP_*), direction 15, IN as 1 */
    USHORT value = (USHORT)(t->Endpoint | ((USHORT)t->Address << 4) | ((USHORT)t->Type << 11));
    OS_IRQL irql;
    BOOLEAN ended;
    int r = USB_OK;
    int r2;

    /* a hub gone takes its translator with it: nothing to send */
    if (!h->Dev->Gone) {
        if (t->Type == USB_EP_CONTROL) {
            /* a control endpoint moves data both ways: one request for each
               direction (record 0023, question 2) */
            r = TtRequest(h, value, t->Port);
            r2 = TtRequest(h, (USHORT)(value | 0x8000), t->Port);
            if (r == USB_OK) {
                r = r2;
            }
        } else {
            r = TtRequest(h, (USHORT)(value | (t->DirIn ? 0x8000 : 0)), t->Port);
        }
        if (r != USB_OK) {
            UsbLog(LOG_ERR, "device %u: clear TT buffer of address %u endpoint %u failed (%d); released\n",
                   h->Dev->Index, t->Address, t->Endpoint, r);
        }
    }
    /* a request the cancel word ended: the entry is not ended, so no held
       transfer is given to the core; the stop's retirement ends the pipe's
       queue and the hub's detach the entry (design record 0056, section 4) */
    if (RdcuSvcWaitCancelled(h->Hc->Host) != RDCU_CANCEL_NONE) {
        return;
    }
    irql = HsLock(h->Dev->Hc);
    ended = TtEnd(h, t);
    HsUnlock(h->Dev->Hc, irql);
    if (ended) {
        HsPollAfter(h->Dev->Hc);
    }
}

void UsbTtClearSend(USB_HC *Hc, USB_PIPE *Pipe)
{
    ULONG upto;
    ULONG t0 = OsTimeMs();
    OS_IRQL irql;

    irql = HsLock(Hc);
    upto = Hc->TtSeq;
    HsUnlock(Hc, irql);
    for (;;) {
        HUB *h = NULL;
        TT_CLEAR *t;
        BOOLEAN wait = FALSE;
        BOOLEAN ended = FALSE;

        /* with the cancel word set nothing more is sent, and no hold is
           released to the core (design record 0056, section 4) */
        if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
            break;
        }
        irql = HsLock(Hc);
        t = TtNext(Hc, Pipe, upto, &h);
        if (t != NULL) {
            t->State = TT_SENDING;
        } else if (Pipe != NULL && Pipe->TtHold != 0) {
            if (TtSending(Pipe)) {
                wait = TRUE;
            } else if (TtAsleep(Pipe)) {
                /* its entry waits for its hub's resume: left held */
            } else {
                /* held with nothing queued for it: never left held */
                ended = TtRelease(Pipe);
            }
        }
        HsUnlock(Hc, irql);
        if (ended) {
            HsPollAfter(Hc);
        }
        if (t != NULL) {
            TtSendOne(h, t);
            continue;
        }
        if (!wait || OsTimeMs() - t0 > HUB_TT_WAIT_MS) {
            break;
        }
        /* class B of section 4 (design record 0056): on the contract the
           wait for another sender abandoned, the pipe left held */
        HsSleepB(Hc, 1, break);
    }
}

void UsbTtClearForget(USB_PIPE *Pipe)
{
    OS_IRQL irql;
    int i;
    int k;

    irql = HsLock(Pipe->Dev->Hc);
    if (Pipe->TtHold != 0) {
        for (i = 0; i < USB_MAX_DEVICES; i++) {
            HUB *h = Pipe->Dev->Hc->Hubs[i];
            if (h == NULL) {
                continue;
            }
            for (k = 0; k < HUB_TT_CLEARS; k++) {
                if (h->TtClear[k].Pipe == Pipe) {
                    h->TtClear[k].Pipe = NULL;
                }
            }
        }
        Pipe->TtHold = 0;
    }
    HsUnlock(Pipe->Dev->Hc, irql);
}

void UsbTtClearOpen(USB_PIPE *Pipe)
{
    USB_DEV *tt = Pipe->Dev->TtHub;
    OS_IRQL irql;
    HUB *h;
    int k;

    irql = HsLock(Pipe->Dev->Hc);
    h = (tt != NULL) ? (HUB *)tt->Hub : NULL;
    if (h != NULL && (Pipe->Type == USB_EP_CONTROL || Pipe->Type == USB_EP_BULK)) {
        for (k = 0; k < HUB_TT_CLEARS; k++) {
            TT_CLEAR *t = &h->TtClear[k];
            /* a request still to be answered for the endpoint: its new pipe
               waits for it, as the closed one did */
            if (t->State != TT_FREE && t->Pipe == NULL && TtMatch(t, Pipe)) {
                t->Pipe = Pipe;
                Pipe->TtHold |= USB_TT_HELD;
                break;
            }
        }
    }
    HsUnlock(Pipe->Dev->Hc, irql);
}

BOOLEAN UsbTtClearKeepAddress(USB_DEV *Dev)
{
    OS_IRQL irql;
    BOOLEAN kept = FALSE;
    HUB *h;
    int k;

    irql = HsLock(Dev->Hc);
    h = (Dev->TtHub != NULL) ? (HUB *)Dev->TtHub->Hub : NULL;
    if (h != NULL && Dev->Address != 0) {
        for (k = 0; k < HUB_TT_CLEARS; k++) {
            TT_CLEAR *t = &h->TtClear[k];
            if (t->State != TT_FREE && t->Dev == Dev && t->Address == Dev->Address) {
                t->KeepAddr = 1;
                kept = TRUE;
            }
        }
    }
    HsUnlock(Dev->Hc, irql);
    return kept;
}

/* The hub detached: its entries dropped, their pipes released and their
   addresses given back, and the hub out of the table, under the lock, so
   that no report finds it after. Its children are removed first, so their
   pipes are closed by now. Worker context, no lock held. */
static void TtDrop(HUB *h)
{
    OS_IRQL irql;
    BOOLEAN ended = FALSE;
    int k;

    irql = HsLock(h->Dev->Hc);
    for (k = 0; k < HUB_TT_CLEARS; k++) {
        TT_CLEAR *t = &h->TtClear[k];
        if (t->State != TT_FREE && TtEnd(h, t)) {
            ended = TRUE;
        }
    }
    h->Dev->Hc->Hubs[h->Dev->Index] = NULL;
    h->Dev->Hub = NULL;
    HsUnlock(h->Dev->Hc, irql);
    if (ended) {
        HsPollAfter(h->Dev->Hc);
    }
}

static int HubPortFeature(HUB *h, UCHAR Req, USHORT Feature, int Port)
{
    return UsbControl(h->Dev, USB_RT_OUT | USB_RT_CLASS | USB_RT_OTHER, Req, Feature, (USHORT)Port,
                      0, NULL, 1000, NULL);
}

static int HubPortStatus(HUB *h, int Port, USHORT *Status, USHORT *Change)
{
    UCHAR buf[4];
    ULONG got = 0;
    int r;

    r = UsbControl(h->Dev, USB_RT_IN | USB_RT_CLASS | USB_RT_OTHER, USB_REQ_GET_STATUS, 0, (USHORT)Port,
                   4, buf, 1000, &got);
    if (r != USB_OK) {
        return r;
    }
    if (got < 4) {
        return USB_ERR_IO;
    }
    *Status = GET16(buf);
    *Change = GET16(buf + 2);
    return USB_OK;
}

static void HubIntrDone(USB_XFER *X)
{
    HUB *h = (HUB *)X->Context;

    h->IntrActive = 0;
    if (X->Status == USB_OK) {
        h->Changed = 1;
    } else if (X->Status != USB_ERR_ABORTED && X->Status != USB_ERR_NODEV) {
        h->IntrError = 1;
    }
    /* the hub's own controller: its device's slot may be taken again by
       the time a detached hub's callback runs (design record 0056, step
       5b) */
    HsWake(h->Hc);
}

static void HubArm(HUB *h)
{
    ULONG len = (h->Ports + 8) / 8;

    if (h->IntrActive || !h->Intr.Opened || h->Dev->Gone) {
        return;
    }
    UsbMemSet(&h->Xfer, 0, sizeof(h->Xfer));
    h->Xfer.Pipe = &h->Intr;
    h->Xfer.Buf = h->Dev->Page + USB_DEV_SCRATCH_OFF;
    h->Xfer.Phys = h->Dev->PagePhys + USB_DEV_SCRATCH_OFF;
    h->Xfer.Length = (len > h->Intr.MaxPacket) ? h->Intr.MaxPacket : len;
    h->Xfer.DirIn = 1;
    h->Xfer.Complete = HubIntrDone;
    h->Xfer.Context = h;
    h->IntrActive = 1;
    if (UsbSubmit(&h->Xfer) != USB_OK) {
        h->IntrActive = 0;
    }
}

/* The status endpoint of a hub's multiple-TT setting: the interface
   descriptor of If's interface with alternate setting 1, class 09h and
   protocol 2, and the first interrupt IN endpoint descriptor after it,
   before the next interface descriptor (USB 2.0, section 11.23.1); NULL
   when the configuration has none (design record 0046, section 3.2).
   UsbNextDesc and UsbFindDesc keep a descriptor within End by its bLength
   alone, so a field is read only from a descriptor whose bLength holds it:
   9 bytes for an interface, 7 for an endpoint (USB 2.0, sections 9.6.5
   and 9.6.6); a shorter one is passed over. Worker context, no lock
   held. */
static const UCHAR *HubMttEndpoint(const UCHAR *If, const UCHAR *End)
{
    const UCHAR *d = If;
    const UCHAR *ep;

    while ((d = UsbNextDesc(d, End)) != NULL) {
        if (d[1] != USB_DT_INTERFACE || d[0] < 9 || d[2] != If[2] || d[3] != 1 || d[5] != USB_CLASS_HUB ||
            d[7] != 2) {
            continue;
        }
        ep = d;
        while ((ep = UsbFindDesc(ep, End, USB_DT_ENDPOINT)) != NULL) {
            if (ep[0] >= 7 && (ep[3] & 3) == USB_EP_INTERRUPT && (ep[2] & 0x80)) {
                return ep;
            }
        }
        return NULL;
    }
    return NULL;
}

/*
 * A high speed hub of device protocol 2 has a TT per port, run as one until
 * its alternate setting 1 is selected (USB 2.0, section 11.23.1). With
 * RdcUsbHubMultiTt 1 that setting is selected here, before the status pipe
 * is opened and any port powered, so before any device behind the hub
 * exists; with the default, 0, nothing is sent and the hub runs single-TT
 * (design record 0046, sections 3.2 to 3.4). *Ep becomes the setting's
 * status endpoint and *Mtt 1 only once the request is answered. A stall
 * leaves the hub in setting 0; any other failure leaves its setting
 * unknown, so setting 0 is asked for again, and the attach fails with
 * USB_ERR_IO when that fails too. Worker context, no lock held.
 */
static int HubSelectTt(USB_DEV *Dev, const UCHAR *If, const UCHAR *End, const UCHAR **Ep, UCHAR *Mtt)
{
    const UCHAR *ep;
    int r;

    *Mtt = 0;
    if (Dev->Speed != USB_SPEED_HIGH || Dev->DevDesc[6] != 2 || HsGetConfig(Dev->Hc, RDCU_SET_HUB_MULTI_TT, "RdcUsbHubMultiTt", 0) != 1) {
        return USB_OK;
    }
    ep = HubMttEndpoint(If, End);
    if (ep == NULL) {
        UsbLog(LOG_INFO, "device %u: hub reports multiple TTs but has no setting for them; single TT\n", Dev->Index);
        return USB_OK;
    }
    r = UsbSetInterface(Dev, If[2], 1);
    if (r == USB_OK) {
        *Ep = ep;
        *Mtt = 1;
        return USB_OK;
    }
    if (r != USB_ERR_STALL) {
        r = UsbSetInterface(Dev, If[2], 0);
        if (r != USB_OK) {
            UsbLog(LOG_ERR, "device %u: hub setting failed (%d)\n", Dev->Index, r);
            return USB_ERR_IO;
        }
    }
    UsbLog(LOG_INFO, "device %u: multiple TTs refused; single TT\n", Dev->Index);
    return USB_OK;
}

int HubAttach(USB_DEV *Dev, const UCHAR *If, const UCHAR *End)
{
    const UCHAR *ep = If;
    HUB *h;
    UCHAR desc[16];
    UCHAR mtt = 0;
    ULONG got = 0;
    int r;
    int port;

    if (Dev->Depth + 1 >= USB_MAX_DEPTH) {
        UsbLog(LOG_ERR, "device %u: hub nested too deep\n", Dev->Index);
        return USB_ERR_PARAM;
    }
    while ((ep = UsbFindDesc(ep, End, USB_DT_ENDPOINT)) != NULL) {
        if ((ep[3] & 3) == USB_EP_INTERRUPT && (ep[2] & 0x80)) {
            break;
        }
    }
    if (ep == NULL) {
        return USB_ERR_PARAM;
    }

    if (Dev->Speed == USB_SPEED_SUPER && !HsGetConfig(Dev->Hc, RDCU_SET_USB3_HUBS, "RdcUsbUsb3Hubs", 1)) {
        UsbLog(LOG_INFO, "device %u: USB 3 hub, its USB 2 part is used\n", Dev->Index);
        return USB_ERR_PARAM;
    }
    r = UsbControl(Dev, USB_RT_IN | USB_RT_CLASS | USB_RT_DEVICE, USB_REQ_GET_DESCRIPTOR,
                   (USHORT)(((Dev->Speed == USB_SPEED_SUPER) ? USB_DT_SS_HUB : USB_DT_HUB) << 8), 0,
                   (USHORT)((Dev->Speed == USB_SPEED_SUPER) ? 12 : sizeof(desc)), desc, 1000, &got);
    if (r != USB_OK || got < 7) {
        UsbLog(LOG_ERR, "device %u: hub descriptor failed (%d)\n", Dev->Index, r);
        return USB_ERR_IO;
    }

    h = (HUB *)OsAlloc(sizeof(HUB));
    if (h == NULL) {
        return USB_ERR_NOMEM;
    }
    h->Dev = Dev;
    h->Hc = Dev->Hc;
    h->Ports = desc[2];
    if (h->Ports > HUB_MAX_PORTS) {
        h->Ports = HUB_MAX_PORTS;
    }
    h->PowerGoodMs = (ULONG)desc[5] * 2;
    if (h->PowerGoodMs < 100) {
        h->PowerGoodMs = 100;
    }

    h->Ss = (UCHAR)(Dev->Speed == USB_SPEED_SUPER);
    if (h->Ss) {
        r = UsbControl(Dev, USB_RT_OUT | USB_RT_CLASS | USB_RT_DEVICE, HUB_REQ_SET_DEPTH, Dev->Depth, 0,
                       0, NULL, 1000, NULL);
        if (r != USB_OK) {
            UsbLog(LOG_ERR, "device %u: set hub depth failed (%d)\n", Dev->Index, r);
            OsFree(h);
            return USB_ERR_IO;
        }
    }
    r = HubSelectTt(Dev, If, End, &ep, &mtt);
    if (r != USB_OK) {
        OsFree(h);
        return r;
    }

    Dev->IsHub = 1;
    Dev->Function |= USB_FUNC_HUB;
    Dev->HubPorts = h->Ports;
    Dev->HubTtt = (UCHAR)(h->Ss ? 0 : (GET16(desc + 3) >> 5) & 3);
    Dev->HubMtt = mtt;
    Dev->Hub = h;
    Dev->Hc->Hubs[Dev->Index] = h;

    r = UsbOpenPipe(Dev, &h->Intr, ep);
    if (r != USB_OK) {
        UsbLog(LOG_ERR, "device %u: hub pipe failed (%d)\n", Dev->Index, r);
        Dev->Hc->Hubs[Dev->Index] = NULL;
        Dev->Hub = NULL;
        OsFree(h);
        return r;
    }

    for (port = 1; port <= h->Ports; port++) {
        HubPortFeature(h, USB_REQ_SET_FEATURE, HUB_PORT_POWER, port);
    }
    /* class B of section 4 (design record 0056): abandoned on the
       contract; the hub stays the device's, its pipe open, for HubDetach
       at the device's detach, as after any failure of its attach */
    HsSleepB(Dev->Hc, h->PowerGoodMs, return HsAbandon(Dev->Hc));

    UsbLog(LOG_INFO, "device %u: %shub with %u ports%s\n", Dev->Index, h->Ss ? "SuperSpeed " : "", h->Ports,
           mtt ? ", a TT per port" : "");
    h->PollAll = 1;
    HsWake(Dev->Hc);
    return USB_OK;
}

void HubRemoveChildren(USB_DEV *Dev)
{
    HUB *h = (HUB *)Dev->Hub;
    int port;

    if (h == NULL) {
        return;
    }
    for (port = 1; port <= h->Ports; port++) {
        if (h->Child[port] != NULL) {
            UsbDevDetach(h->Child[port]);
            h->Child[port] = NULL;
        }
    }
}

void HubDetach(USB_DEV *Dev)
{
    HUB *h = (HUB *)Dev->Hub;

    if (h == NULL) {
        return;
    }
    HubRemoveChildren(Dev);
    UsbClosePipe(&h->Intr);
    TtDrop(h);
    /* its status transfer, ended by the close or the retirement, is called
       back by a later deferred run or the release, not by the close: the
       hub is freed only after that (UsbHubReap; design record 0056, step
       5b) */
    {
        OS_IRQL irql = HsLock(Dev->Hc);
        h->SpentNext = Dev->Hc->HubsSpent;
        Dev->Hc->HubsSpent = h;
        HsUnlock(Dev->Hc, irql);
    }
}

/* The hubs detached whose status transfer is ended and called back: not
   busy and not on the done list, so that no deferred run or release will
   touch them again; All, every one, at the release, whose callbacks have
   run. Freed with the lock let go. Work or deferred context, never beside
   a run of the controller's callbacks; no lock held. */
void UsbHubReap(USB_HC *Hc, BOOLEAN All)
{
    OS_IRQL irql;
    HUB **at;
    HUB *h;
    HUB *gone = NULL;
    USB_XFER *x;
    BOOLEAN queued;

    irql = HsLock(Hc);
    /* after a halt not proven every one stays: the core's kept state may
       name its pipe (design record 0056, section 5.5) */
    if (Hc->DmaKept) {
        HsUnlock(Hc, irql);
        return;
    }
    at = &Hc->HubsSpent;
    while ((h = *at) != NULL) {
        queued = FALSE;
        for (x = Hc->DoneHead; x != NULL; x = x->DoneNext) {
            if (x == &h->Xfer) {
                queued = TRUE;
            }
        }
        if (All || (!h->Xfer.Busy && !queued)) {
            *at = h->SpentNext;
            h->SpentNext = gone;
            gone = h;
        } else {
            at = &h->SpentNext;
        }
    }
    HsUnlock(Hc, irql);
    while (gone != NULL) {
        h = gone;
        gone = h->SpentNext;
        OsFree(h);
    }
}

static int HubResetPort(HUB *h, int Port, UCHAR *Speed)
{
    USHORT st = 0, ch = 0;
    HS_SEEN seen;
    int r;
    BOOLEAN warm = FALSE;

    if (h->Ss) {
        r = HubPortStatus(h, Port, &st, &ch);
        if (r != USB_OK) {
            return r;
        }
        warm = (BOOLEAN)((st & SSPS_LINK_MASK) == SSPS_LINK_INACTIVE);
    }
    r = HubPortFeature(h, USB_REQ_SET_FEATURE, (USHORT)(warm ? SSH_BH_RESET : HUB_PORT_RESET), Port);
    if (r != USB_OK) {
        return r;
    }
    HsSeenStart(&seen, OsTimeMs());
    for (;;) {
        /* class B of section 4 (design record 0056): abandoned on the
           contract; a port left in reset ends with the stop's halt */
        HsSleepB(h->Dev->Hc, 20, return HsAbandon(h->Dev->Hc));
        r = HubPortStatus(h, Port, &st, &ch);
        if (r != USB_OK) {
            return r;
        }
        if (!(st & HPS_CONNECTION)) {
            return USB_ERR_NODEV;
        }
        if (!(st & HPS_RESET) && (ch & (HPS_RESET | (h->Ss ? SSPC_BH_RESET : 0)))) {
            break;
        }
        if (HsSeenMs(&seen, OsTimeMs(), 500 + 1) > 500) {
            return USB_ERR_TIMEOUT;
        }
    }
    HubPortFeature(h, USB_REQ_CLEAR_FEATURE, HUB_C_RESET, Port);
    if (h->Ss) {
        if (ch & SSPC_BH_RESET) {
            HubPortFeature(h, USB_REQ_CLEAR_FEATURE, SSH_C_BH_RESET, Port);
        }
        if (ch & SSPC_LINK_STATE) {
            HubPortFeature(h, USB_REQ_CLEAR_FEATURE, SSH_C_LINK_STATE, Port);
        }
    }
    if (!(st & HPS_ENABLE)) {
        return USB_ERR_IO;
    }
    if (h->Ss) {
        *Speed = USB_SPEED_SUPER;
    } else if (st & HPS_LOW_SPEED) {
        *Speed = USB_SPEED_LOW;
    } else if (st & HPS_HIGH_SPEED) {
        *Speed = USB_SPEED_HIGH;
    } else {
        *Speed = USB_SPEED_FULL;
    }
    HsSleepB(h->Dev->Hc, 20, return HsAbandon(h->Dev->Hc));
    return USB_OK;
}

int HubResetChild(USB_DEV *Dev, UCHAR *Speed)
{
    USB_DEV *parent = Dev->Parent;
    if (parent == NULL || parent->Gone || parent->Hub == NULL) return USB_ERR_NODEV;
    return HubResetPort((HUB *)parent->Hub, Dev->Port, Speed);
}

/* usbnt.h: the device detached, then its port read again by the hub's next
   service as a new connection, which resets it and enumerates what it finds
   (design record 0056, step 7's rest, question 1239) */
void HubDropChild(USB_DEV *Dev)
{
    HUB *h = (Dev->Parent != NULL) ? (HUB *)Dev->Parent->Hub : NULL;
    UCHAR port = Dev->Port;

    UsbDevDetach(Dev);
    if (h != NULL && port >= 1 && port <= h->Ports && h->Child[port] == Dev) {
        h->Child[port] = NULL;
        h->Retry[port] = 0;
        h->PollAll = 1;
    }
}

static void HubServicePort(HUB *h, int Port)
{
    USHORT st = 0, ch = 0;
    USB_DEV *child;
    UCHAR speed = USB_SPEED_FULL;

    if (HubPortStatus(h, Port, &st, &ch) != USB_OK) {
        return;
    }
    if (ch & HPS_CONNECTION) HubPortFeature(h, USB_REQ_CLEAR_FEATURE, HUB_C_CONNECTION, Port);
    if (h->Ss) {
        if (ch & SSPC_BH_RESET)     HubPortFeature(h, USB_REQ_CLEAR_FEATURE, SSH_C_BH_RESET, Port);
        if (ch & SSPC_LINK_STATE)   HubPortFeature(h, USB_REQ_CLEAR_FEATURE, SSH_C_LINK_STATE, Port);
        if (ch & SSPC_CONFIG_ERROR) HubPortFeature(h, USB_REQ_CLEAR_FEATURE, SSH_C_CONFIG_ERROR, Port);
    } else {
        if (ch & HPS_ENABLE)     HubPortFeature(h, USB_REQ_CLEAR_FEATURE, HUB_C_ENABLE, Port);
        if (ch & 0x0004)         HubPortFeature(h, USB_REQ_CLEAR_FEATURE, HUB_C_SUSPEND, Port);
    }
    if (ch & HPS_OVER_CURRENT) {
        HubPortFeature(h, USB_REQ_CLEAR_FEATURE, HUB_C_OVER_CURRENT, Port);
        UsbLog(LOG_ERR, "device %u: hub port %d over current\n", h->Dev->Index, Port);
    }
    if (ch & HPS_RESET)      HubPortFeature(h, USB_REQ_CLEAR_FEATURE, HUB_C_RESET, Port);

    child = h->Child[Port];
    if (child != NULL && (!(st & HPS_CONNECTION) || (ch & HPS_CONNECTION) || !(st & HPS_ENABLE))) {
        UsbDevDetach(child);
        h->Child[Port] = NULL;
        child = NULL;
    }
    if (!(st & HPS_CONNECTION)) {
        h->Retry[Port] = 0;
        return;
    }
    if (child != NULL || h->Retry[Port] >= 3) {
        return;
    }
    if (!(st & (h->Ss ? SSPS_POWER : HPS_POWER))) {
        HubPortFeature(h, USB_REQ_SET_FEATURE, HUB_PORT_POWER, Port);
        /* class B of section 4 (design record 0056): abandoned on the
           contract, nothing more sent */
        HsSleepB(h->Dev->Hc, h->PowerGoodMs, return);
    }
    HsSleepB(h->Dev->Hc, 100, return);
    if (HubPortStatus(h, Port, &st, &ch) != USB_OK || !(st & HPS_CONNECTION)) {
        return;
    }
    if (h->Ss && (st & HPS_ENABLE)) {
        speed = USB_SPEED_SUPER;
    } else if (HubResetPort(h, Port, &speed) != USB_OK) {
        h->Retry[Port]++;
        return;
    }
    child = UsbDevAttach(h->Dev->Hc, h->Dev, Port, speed);
    if (child == NULL) {
        h->Retry[Port]++;
        if (!h->Ss) {
            HubPortFeature(h, USB_REQ_CLEAR_FEATURE, HUB_PORT_ENABLE, Port);
        }
        return;
    }
    h->Child[Port] = child;
    h->Retry[Port] = 0;
}

static void HubService(HUB *h)
{
    ULONG now = OsTimeMs();
    UCHAR bits[4];
    int port;

    if (h->Dev->Gone) {
        return;
    }
    if (h->IntrError) {
        h->IntrError = 0;
        if (h->Intr.Halted) {
            UsbClearHalt(&h->Intr);
        }
        h->PollAll = 1;
    }
    if (!h->Changed && !h->PollAll && now - h->LastPoll < 2000) {
        HubArm(h);
        return;
    }
    UsbMemSet(bits, 0xFF, sizeof(bits));
    if (h->Changed && !h->PollAll) {
        UsbMemCpy(bits, h->Dev->Page + USB_DEV_SCRATCH_OFF, sizeof(bits));
    }
    h->Changed = 0;
    h->PollAll = 0;
    h->LastPoll = now;

    for (port = 1; port <= h->Ports && !h->Dev->Gone; port++) {
        if (bits[port >> 3] & (1 << (port & 7))) {
            HubServicePort(h, port);
        }
    }
    HubArm(h);
}

void HubServiceAll(USB_HC *Hc)
{
    int i;

    /* a hub that sleeps with its controller is passed over: its requests
       would wait out their time-outs on a halted controller and then
       detach its children (design record 0042, section 4) */
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        /* the pass ends with the cancel word set, no hub served or armed
           after it (design record 0056, section 4); a hub's own requests
           are refused by UsbSubmit from that point */
        if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
            return;
        }
        if (Hc->Hubs[i] != NULL && !Hc->Hubs[i]->Dev->Sleeping) {
            HubService(Hc->Hubs[i]);
        }
    }
}

/* usbnt.h; design record 0042, section 3.2 */
void HubResumed(USB_DEV *Dev)
{
    HUB *h = (HUB *)Dev->Hub;

    if (h != NULL) {
        h->PollAll = 1;
    }
}
