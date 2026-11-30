/*
 * usbenum.c - device enumeration, the root-port poll and the worker's USB
 * half: WINUSB 1.4's src/usbcore.c in the NT-line 1.3 snapshot,
 * lines 671-1325 less what design record 0008 leaves out, the class
 * drivers reached through the class table (docs/provenance/
 * ranges.json).
 */

#include "usbnt.h"

/* ------------------------------------------------------------------ */
/* Enumeration                                                          */
/* ------------------------------------------------------------------ */

static const char *SpeedName(UCHAR s)
{
    switch (s) {
    case USB_SPEED_LOW:   return "low";
    case USB_SPEED_HIGH:  return "high";
    case USB_SPEED_SUPER: return "super";
    default:              return "full";
    }
}

static UCHAR AllocAddress(USB_HC *Hc)
{
    int a;

    for (a = 1; a < 128; a++) {
        if (!(Hc->AddrMap[a >> 3] & (1 << (a & 7)))) {
            Hc->AddrMap[a >> 3] |= (UCHAR)(1 << (a & 7));
            return (UCHAR)a;
        }
    }
    return 0;
}

static void FreeAddress(USB_HC *Hc, UCHAR a)
{
    if (a != 0 && a < 128) {
        Hc->AddrMap[a >> 3] &= (UCHAR)~(1 << (a & 7));
    }
}

static USB_DEV *DevAlloc(USB_HC *Hc)
{
    int i;

    /* Hc is not read while the host services are the seam's macros (record
       0056); kept for the per-controller one */
    (void)Hc;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *d = HsDev(Hc, i);
        OS_IRQL irql;
        /* a slot whose absence is not yet done, or whose default pipe has
           a client's request outstanding, is passed over (design record
           0056, question 1162) */
        if (!d->InUse && (d->CtlBounce != NULL || !UsbDlSlotFree(Hc, d))) {
            continue;
        }
        if (!d->InUse) {
            UCHAR *page = d->Page;
            ULONG phys = d->PagePhys;
            /* the slot cleared a byte at a time inside the lock's hold,
               which the snapshot's copy holds, so that it never reads a
               pointer of the slot half cleared (design record 0072,
               section 2) */
            irql = HsLock(Hc);
            UsbMemSet(d, 0, sizeof(*d));
            HsUnlock(Hc, irql);
            if (page == NULL) {
                page = (UCHAR *)HsPageAlloc(Hc, USB_PAGE_SIZE, &phys);
                if (page == NULL) {
                    return NULL;
                }
            } else {
                UsbMemSet(page, 0, USB_PAGE_SIZE);
            }
            d->Page = page;
            d->PagePhys = phys;
            d->Index = (UCHAR)i;
            d->InUse = 1;
            /* the heads of the device and its default pipe (record 0057,
               question 555; design record 0056, step 5b) */
            d->Head.Ctl = (RDCU_CTL *)(void *)&Hc->Head;
            d->Ep0.Head.Ctl = d->Head.Ctl;
            HsEventInit(Hc, &d->CtlEvent);
            return d;
        }
    }
    return NULL;
}

/* On the contract nothing: a device's presentation is the upcalls of the
   device layer, RdcuSvcDevPresent and RdcuSvcDevAbsent, made with record
   0056's step 7 (section 6.3) */
void UsbNotifyChange(void)
{
}

/* Reads string descriptor Index as ASCII */
static int ReadString(USB_DEV *Dev, UCHAR Index, USHORT Lang, char *Out, ULONG Size)
{
    UCHAR buf[128];
    ULONG got = 0;
    ULONG i;
    ULONG n = 0;

    int r;

    Out[0] = 0;
    if (Index == 0) return USB_OK;
    r = UsbGetDescriptor(Dev, USB_DT_STRING, Index, Lang, buf, sizeof(buf), &got);
    if (r != USB_OK) return r;
    if (got < 4 || buf[1] != USB_DT_STRING || buf[0] < 4) return USB_ERR_IO;
    if (got > buf[0]) {
        got = buf[0];
    }
    /* the serial number's descriptor as read, for RdcuDevInfo (design
       record 0056, question 1161) */
    if (Out == Dev->Serial) {
        UsbMemCpy(Dev->SerialDesc, buf, got);
        Dev->SerialLen = (UCHAR)got;
    }
    for (i = 2; i + 1 < got && n + 1 < Size; i += 2) {
        USHORT ch = GET16(buf + i);
        if (ch == 0) {
            break;                          /* some devices pad with NULs */
        }
        if (n == 0 && (ch == ' ' || ch == '\t')) {
            continue;                       /* leading blanks */
        }
        /* Latin-1 maps 1:1 to the ANSI code page; a few common punctuation marks */
        if (ch == 0x2122) {
            ch = 0x99;                      /* trade mark */
        } else if (ch == 0x2013 || ch == 0x2014) {
            ch = '-';
        } else if (ch == 0x2018 || ch == 0x2019) {
            ch = '\'';
        }
        Out[n++] = (char)((ch >= 32 && ch < 127) || (ch >= 0xA0 && ch <= 0xFF) || ch == 0x99 ? ch : '?');
    }
    while (n > 0 && Out[n - 1] == ' ') {
        n--;
    }
    Out[n] = 0;
    return USB_OK;
}

static void ReadStrings(USB_DEV *Dev)
{
    UCHAR buf[32];
    ULONG got = 0;
    USHORT lang = 0x0409;

    if (Dev->DevDesc[14] == 0 && Dev->DevDesc[15] == 0 && Dev->DevDesc[16] == 0) {
        return;
    }
    if (UsbGetDescriptor(Dev, USB_DT_STRING, 0, 0, buf, sizeof(buf), &got) == USB_OK && got >= 4) {
        ULONG i;
        lang = GET16(buf + 2);
        for (i = 2; i + 1 < got && i + 1 < buf[0]; i += 2) {
            if (GET16(buf + i) == 0x0409) {
                lang = 0x0409;              /* English when the device has it */
            }
        }
    }
    ReadString(Dev, Dev->DevDesc[14], lang, Dev->Mfg, sizeof(Dev->Mfg));
    ReadString(Dev, Dev->DevDesc[15], lang, Dev->Product, sizeof(Dev->Product));
    ReadString(Dev, Dev->DevDesc[16], lang, Dev->Serial, sizeof(Dev->Serial));
}

/* Compare the same normalized strings used to create the existing PDO IDs.
 * Cached strings are never changed. Transport errors remain retryable. Devices without unique serials remain indistinguishable when all
 * descriptors match, as with ordinary USB port identity. */
int UsbCheckDeviceStrings(USB_DEV *Dev)
{
    UCHAR langs[32];
    char text[48];
    const char *old;
    ULONG got = 0, i, n;
    USHORT lang = 0x0409;
    int r;
    if (Dev->DevDesc[14] || Dev->DevDesc[15] || Dev->DevDesc[16]) {
        r = UsbGetDescriptor(Dev, USB_DT_STRING, 0, 0, langs, sizeof(langs), &got);
        if (r != USB_OK) return r;
        if (got < 4 || langs[0] < 4 || langs[1] != USB_DT_STRING) return USB_ERR_IO;
        lang = GET16(langs + 2);
        for (i = 2; i + 1 < got && i + 1 < langs[0]; i += 2)
            if (GET16(langs + i) == 0x0409) lang = 0x0409;
    }
    for (n = 0; n < 3; n++) {
        old = n == 0 ? Dev->Mfg : (n == 1 ? Dev->Product : Dev->Serial);
        r = ReadString(Dev, Dev->DevDesc[14 + n], lang, text, n == 1 ? 48 : 32);
        if (r != USB_OK) return r;
        for (i = 0; ; i++) {
            if (old[i] != text[i]) return USB_ERR_NODEV;
            if (!text[i]) break;
        }
    }
    return USB_OK;
}


/* Work sequence, no lock held. Returns a CPU-owned copy on success. */
static int ReadConfig(USB_DEV *Dev, UCHAR Index, UCHAR **Config, USHORT *Len)
{
    UCHAR head[9], *cfg;
    ULONG got = 0;
    USHORT total;
    int r;

    r = UsbGetDescriptor(Dev, USB_DT_CONFIG, Index, 0, head, sizeof(head), &got);
    if (r != USB_OK) {
        return r;
    }
    if (got < sizeof(head) || head[0] < sizeof(head) || head[1] != USB_DT_CONFIG) {
        return USB_ERR_IO;
    }
    total = GET16(head + 2);
    if (total < sizeof(head)) {
        total = sizeof(head);
    }
    cfg = (UCHAR *)OsAlloc(total);
    if (cfg == NULL) {
        return USB_ERR_NOMEM;
    }
    if (got >= total) {
        UsbMemCpy(cfg, head, total);
        got = total;
    } else {
        r = UsbGetDescriptor(Dev, USB_DT_CONFIG, Index, 0, cfg, total, &got);
        if (r != USB_OK) {
            OsFree(cfg);
            return r;
        }
        if (got < total) {
            UsbLog(LOG_ERR, "device %u: configuration descriptor too short (expected %u, got %u)\n",
                   Dev->Index, (ULONG)total, got);
        }
        if (got < sizeof(head) || cfg[0] < sizeof(head) || cfg[1] != USB_DT_CONFIG) {
            OsFree(cfg);
            return USB_ERR_IO;
        }
    }
    *Config = cfg;
    *Len = (USHORT)got;
    return USB_OK;
}

/* bInterfaceClass / bInterfaceSubClass of the first interface, or -1. */
static int FirstIfClass(const UCHAR *Cfg, USHORT Len, UCHAR *Sub)
{
    const UCHAR *d = UsbFindDesc(Cfg, Cfg + Len, USB_DT_INTERFACE);
    if (d == NULL || d[0] < 9) {
        return -1;
    }
    *Sub = d[6];
    return d[5];
}

/* Configuration choice.  USB_CONFIG 0 unless the first configuration is a
   CDC networking one (ECM 0x06, NCM 0x0D) and a later configuration is
   vendor specific: no OS path USBNT serves has a CDC networking driver,
   and the vendor mode of such adapters (Realtek r8152 family and others)
   is the one the vendor drivers use.  Linux chooses the vendor
   configuration of these adapters the same way (r8152 cfgselector: "the
   vendor mode is not always config #1").  UsbVendorConfig = 0 disables. */
static int ChooseConfig(USB_DEV *Dev)
{
    UCHAR n = Dev->DevDesc[17], i, sub = 0;
    int cls;

    if (n < 2 || Dev->Config == NULL || !HsGetConfig(Dev->Hc, RDCU_SET_VENDOR_CONFIG, "RdcUsbVendorConfig", 1)) {
        return USB_OK;
    }
    cls = FirstIfClass(Dev->Config, Dev->ConfigLen, &sub);
    if (cls != 0x02 || (sub != 0x06 && sub != 0x0D)) {
        return USB_OK;
    }
    for (i = 1; i < n && i < 8; i++) {
        USHORT len = 0;
        UCHAR *cfg, s2 = 0;
        int r = ReadConfig(Dev, i, &cfg, &len);
        if (Dev->SyncLeft || r == USB_ERR_ABORTED || r == USB_ERR_NODEV) {
            return r;
        }
        if (r == USB_ERR_NOMEM) {
            UsbLog(LOG_ERR, "device %u: no memory for configuration index %u, keeping index 0\n",
                   Dev->Index, i);
            return USB_OK;
        }
        if (r != USB_OK) {
            continue;
        }
        if (FirstIfClass(cfg, len, &s2) == 0xFF) {
            UsbLog(LOG_INFO, "device %u: vendor configuration %u (index %u) instead of CDC %02x\n",
                   Dev->Index, cfg[5], i, sub);
            OsFree(Dev->Config);
            Dev->Config = cfg;
            Dev->ConfigLen = len;
            Dev->ConfigIndex = i;
            return USB_OK;
        }
        OsFree(cfg);
    }
    return USB_OK;
}

static int Enumerate(USB_DEV *Dev)
{
    const HCD_OPS *ops = Dev->Hc->Ops;
    UCHAR buf[18];
    ULONG got = 0;
    int r;
    int tries;
    UCHAR mps0;

    switch (Dev->Speed) {
    case USB_SPEED_HIGH:  Dev->Ep0.MaxPacket = 64; break;
    case USB_SPEED_SUPER: Dev->Ep0.MaxPacket = 512; break;
    default:              Dev->Ep0.MaxPacket = 8; break;
    }
    Dev->Ep0.Dev = Dev;
    Dev->Ep0.Type = USB_EP_CONTROL;

    r = ops->DevInit(Dev);
    if (r != USB_OK) {
        return r;
    }
    r = ops->PipeOpen(&Dev->Ep0);
    if (r != USB_OK) {
        return r;
    }
    Dev->Ep0.Opened = 1;
    /* a request still queued for address 0's endpoint 0 (an earlier device
       that failed there) is answered before this one's first request
       (record 0023, section 8) */
    UsbTtClearOpen(&Dev->Ep0);

    if (ops->DevSetAddress != NULL) {
        r = ops->DevSetAddress(Dev);
        if (r != USB_OK) {
            return r;
        }
        /* the sleeps of the enumeration are class B of section 4 (design
           record 0056): abandoned on the contract by the failure path */
        HsSleepB(Dev->Hc, 2, return HsAbandon(Dev->Hc));
    }

    r = USB_ERR_IO;
    for (tries = 0; tries < 3 && r != USB_OK; tries++) {
        r = UsbGetDescriptor(Dev, USB_DT_DEVICE, 0, 0, buf, 8, &got);
        if (r == USB_OK && got < 8) {
            r = USB_ERR_IO;
        }
        if (r != USB_OK) {
            HsSleepB(Dev->Hc, 50, return HsAbandon(Dev->Hc));
        }
    }
    if (r != USB_OK) {
        UsbLog(LOG_ERR, "device %u: cannot read device descriptor (%d)\n", Dev->Index, r);
        return r;
    }

    mps0 = buf[7];
    if (Dev->Speed == USB_SPEED_SUPER) {
        Dev->Ep0.MaxPacket = (USHORT)((mps0 >= 5 && mps0 <= 12) ? (1 << mps0) : 512);
    } else if (mps0 == 8 || mps0 == 16 || mps0 == 32 || mps0 == 64) {
        Dev->Ep0.MaxPacket = mps0;
    }

    if (ops->DevSetAddress == NULL) {
        UCHAR addr = AllocAddress(Dev->Hc);
        if (addr == 0) {
            return USB_ERR_NOMEM;
        }
        r = UsbControl(Dev, USB_RT_OUT | USB_RT_STD | USB_RT_DEVICE, USB_REQ_SET_ADDRESS,
                       addr, 0, 0, NULL, 1000, NULL);
        if (r != USB_OK) {
            FreeAddress(Dev->Hc, addr);
            UsbLog(LOG_ERR, "device %u: set address failed (%d)\n", Dev->Index, r);
            return r;
        }
        HsSleepB(Dev->Hc, 10, FreeAddress(Dev->Hc, addr); return HsAbandon(Dev->Hc));
        Dev->Address = addr;
    }
    if (ops->DevUpdate != NULL) {
        r = ops->DevUpdate(Dev);
        if (r != USB_OK) {
            return r;
        }
    }

    r = UsbGetDescriptor(Dev, USB_DT_DEVICE, 0, 0, Dev->DevDesc, 18, &got);
    if (r != USB_OK || got < 18) {
        UsbLog(LOG_ERR, "device %u: device descriptor failed (%d)\n", Dev->Index, r);
        return (r != USB_OK) ? r : USB_ERR_IO;
    }

    Dev->ConfigIndex = 0;
    r = ReadConfig(Dev, 0, &Dev->Config, &Dev->ConfigLen);
    if (r == USB_OK) {
        r = ChooseConfig(Dev);
    }
    if (r != USB_OK) {
        UsbLog(LOG_ERR, "device %u: config descriptor failed (%d)\n", Dev->Index, r);
        return r;
    }
    Dev->ConfigValue = Dev->Config[5];

    r = UsbControl(Dev, USB_RT_OUT | USB_RT_STD | USB_RT_DEVICE, USB_REQ_SET_CONFIGURATION,
                   Dev->ConfigValue, 0, 0, NULL, 1000, NULL);
    if (r != USB_OK) {
        UsbLog(LOG_ERR, "device %u: set configuration failed (%d)\n", Dev->Index, r);
        return r;
    }

    ReadStrings(Dev);
    UsbLog(LOG_INFO, "device %u: %04x:%04x class %02x, %s speed%s, %s port %u%s%u, addr %u\n",
           Dev->Index, GET16(Dev->DevDesc + 8), GET16(Dev->DevDesc + 10), Dev->DevDesc[4],
           SpeedName(Dev->Speed), Dev->LinkGbps == 10 ? " 10 Gbit/s" : (Dev->LinkGbps == 20 ? " 20 Gbit/s" : ""),
           Dev->Hc->Ops->Name, Dev->RootPort,
           Dev->Parent ? " hub port " : " depth ", Dev->Parent ? Dev->Port : Dev->Depth, Dev->Address);
    if (Dev->Product[0] != 0 || Dev->Mfg[0] != 0) {
        UsbLog(LOG_INFO, "device %u: %s %s\n", Dev->Index, Dev->Mfg, Dev->Product);
    }
    BindInterfaces(Dev);
    Dev->Gen = ++Dev->Hc->DevGen;
    Dev->Ready = 1;
    UsbClassArrival(Dev);               /* offer the device to generic clients */
    UsbNotifyChange();
    return USB_OK;
}

static void DevRelease(USB_DEV *Dev)
{
    /* a device whose control wait the cancel word ended has its transfer
       still accepted, whose end is the stop's retirement: its slot, its
       default pipe and the core's state stay until UsbDevForgetAll, after
       the retirement (design record 0056, section 5.3) */
    if (Dev->SyncLeft) {
        return;
    }
    if (Dev->Ep0.Opened) {
        UsbCancelPipe(&Dev->Ep0);
        /* after a halt not proven the core's state of the pipe and of the
           device is its kept list's (its Retire): nothing is freed that the
           controller may still read (design record 0056, section 5.5) */
        if (!Dev->Hc->DmaKept)
        if (Dev->Hc->Ops->PipeClose != NULL) {
            Dev->Hc->Ops->PipeClose(&Dev->Ep0);
        }
        UsbTtClearForget(&Dev->Ep0);
        Dev->Ep0.Opened = 0;
    }
    if (!Dev->Hc->DmaKept)
    if (Dev->Hc->Ops->DevFree != NULL) {
        Dev->Hc->Ops->DevFree(Dev);
    }
    /* an address with a Clear TT Buffer queued for it stays taken until the
       request is sent, so that no new device takes the address a stale
       translator buffer answers for (record 0023, section 4.4) */
    if (Dev->Hc->Ops->DevSetAddress == NULL && !UsbTtClearKeepAddress(Dev)) {
        FreeAddress(Dev->Hc, Dev->Address);
    }
    if (Dev->Config != NULL) {
        OsFree(Dev->Config);
        Dev->Config = NULL;
    }
    Dev->InUse = 0;
}

USB_DEV *UsbDevAttach(USB_HC *Hc, USB_DEV *Parent, int Port, UCHAR Speed)
{
    USB_DEV *d = DevAlloc(Hc);
    int r;

    if (d == NULL) {
        UsbLog(LOG_ERR, "too many devices\n");
        return NULL;
    }
    d->Hc = Hc;
    d->Parent = Parent;
    d->Port = (UCHAR)Port;
    d->Speed = Speed;
    if (Parent != NULL) {
        d->Depth = (UCHAR)(Parent->Depth + 1);
        d->RootPort = Parent->RootPort;
        d->Route = Parent->Route | ((ULONG)(Port > 15 ? 15 : Port) << (4 * Parent->Depth));
        if (Speed == USB_SPEED_LOW || Speed == USB_SPEED_FULL) {
            if (Parent->Speed == USB_SPEED_HIGH) {
                d->TtHub = Parent;
                d->TtPort = (UCHAR)Port;
            } else {
                d->TtHub = Parent->TtHub;
                d->TtPort = Parent->TtPort;
            }
        }
    } else {
        d->RootPort = (UCHAR)Port;
    }
    if (Speed == USB_SPEED_SUPER) {
        d->LinkGbps = (Parent == NULL && Hc->PortGbps[Port] != 0) ? Hc->PortGbps[Port] : 5;
    }

    r = Enumerate(d);
    if (r != USB_OK) {
        d->Gone = 1;
        HubDetach(d);
        UsbClassDetach(d);
        DevRelease(d);
        return NULL;
    }
    return d;
}

void UsbDevDetach(USB_DEV *Dev)
{
    if (Dev == NULL || !Dev->InUse || Dev->Gone) {
        return;
    }
    UsbLog(LOG_INFO, "device %u: removed\n", Dev->Index);
    Dev->Gone = 1;
    Dev->Ready = 0;
    HubRemoveChildren(Dev);
    UsbClassDetach(Dev);
    HubDetach(Dev);
    DevRelease(Dev);
    UsbNotifyChange();
}

/* usbnt.h: after the retirement no device has a transfer queued, so each
   device kept by its left wait is released now, its hubs and clients
   detached already by the path that put its release off. Free each slot's
   kept control bounce when the stop allows DMA memory to be released. */
void UsbDevForgetAll(USB_HC *Hc)
{
    int i;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *d = HsDev(Hc, i);
        if (d->InUse && d->SyncLeft) {
            d->SyncLeft = 0;
            d->Gone = 1;
            d->Ready = 0;
            DevRelease(d);
        }
        if (!Hc->DmaKept && d->CtlBounce != NULL) {
            HsPageFree(Hc, d->CtlBounce, d->CtlBounceLen);
            d->CtlBounce = NULL;
            d->CtlBounceLen = 0;
        }
    }
}

/* One line at LOG_DBG for each root port status change the poll sees, the
   change bit set or the kept bits not those last seen, and none for a
   poll that finds none; the change counted (design record 0072, section
   6). The speed is kept only for a port that reads connected. Work
   context, no lock held. */
static void PortSeen(USB_HC *Hc, int Port, ULONG St)
{
    ULONG key = St & USB_PORT_SEEN;
    OS_IRQL irql;

    if (!(St & PS_CONNECT)) {
        key &= ~(0xFUL << PS_SPEED_SHIFT);
    }
    if (!(St & PS_CHANGE) && key == Hc->PortSeen[Port]) {
        return;
    }
    irql = HsLock(Hc);
    Hc->PortSeen[Port] = key;
    USB_COUNT(Hc, RDCU_CTLC_PORT_CHANGES);
    HsUnlock(Hc, irql);
    UsbLog(LOG_DBG, "%s port %d: %s, %s%s%s, speed %u (status 0x%x)\n", Hc->Ops->Name, Port,
           (St & PS_CONNECT) ? "connected" : "disconnected", (St & PS_ENABLE) ? "enabled" : "disabled",
           (St & PS_OTHER_OWNER) ? ", companion's" : "", (St & PS_OVERCURRENT) ? ", over current" : "",
           (unsigned)PS_SPEED(St), St);
}

/* A root port read connected, not enabled and its change bit set on
   USB_PORT_STAND_PASSES polls in a row, the change cleared on each: the
   shape of xHCI98 issue 2's stranded port (PORTSC 00020AE1, a change no
   one acknowledged). Here every poll clears the change, so a run that
   long means the controller is not taking the port's writes or the
   connection bounces on every pass; logged once for each such run, as
   a diagnosis, with nothing else changed: the poll goes on resetting the
   port as before (design record 0074, section 5). Work context, no lock
   held. */
#define USB_PORT_STAND_PASSES   3

static void PortStand(USB_HC *Hc, int Port, ULONG St)
{
    if ((St & (PS_CONNECT | PS_ENABLE | PS_CHANGE | PS_OTHER_OWNER | PS_SS_PORT)) !=
        (PS_CONNECT | PS_CHANGE)) {
        Hc->PortStand[Port] = 0;
        return;
    }
    if (Hc->PortStand[Port] < 255) {
        Hc->PortStand[Port]++;
    }
    if (Hc->PortStand[Port] == USB_PORT_STAND_PASSES) {
        UsbLog(LOG_ERR, "%s port %d: change set on %u polls in a row, cleared on each (status 0x%x); "
               "the controller may not be taking the port's writes\n", Hc->Ops->Name, Port,
               (unsigned)USB_PORT_STAND_PASSES, St);
    }
}

/* Root port polling, worker context */
void UsbPortPoll(USB_HC *Hc)
{
    int port;

    /* EHCI stop temporarily routes its ports to companions. They must not
       enumerate a second owner while retained EHCI children are asleep. */
    if (Hc->Sleeping || (Hc->Ehci != NULL && !Hc->Ehci->Removed && Hc->Ehci->Sleeping)) return;

    for (port = 1; port <= Hc->NumPorts; port++) {
        ULONG st;
        UCHAR speed = USB_SPEED_FULL;
        USB_DEV *dev;
        int r;

        /* the pass ends with the cancel word set: the stop follows */
        if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
            return;
        }
        st = Hc->Ops->PortStatus(Hc, port);
        dev = Hc->RootDev[port];
        PortSeen(Hc, port, st);
        PortStand(Hc, port, st);

        if (st & PS_CHANGE) {
            Hc->Ops->PortClearChange(Hc, port);
        }
        if (dev != NULL && (!(st & PS_CONNECT) || (st & PS_CHANGE) || (st & PS_OTHER_OWNER) ||
                            (!(st & PS_ENABLE) && !(st & PS_SS_PORT)))) {
            UsbDevDetach(dev);
            Hc->RootDev[port] = NULL;
            dev = NULL;
        }
        if (!(st & PS_CONNECT) || (st & PS_OTHER_OWNER)) {
            Hc->PortRetry[port] = 0;
            continue;
        }
        if (dev != NULL || Hc->PortRetry[port] >= 3) {
            continue;
        }

        /* class B of section 4 (design record 0056): the poll abandoned on
           the contract, nothing more sent; a port left in reset ends with
           the stop's halt */
        HsSleepB(Hc, 100, return);
        st = Hc->Ops->PortStatus(Hc, port);
        if (!(st & PS_CONNECT)) {
            continue;
        }
        r = Hc->Ops->PortReset(Hc, port, &speed);
        /* a reset the cancel word ended: nothing more written to the port
           (design record 0056, section 4, class B) */
        if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
            return;
        }
        /* at the level of the port status change lines (design record
           0072, section 6) */
        UsbLog(LOG_DBG, "%s port %d reset: %d speed %u\n", Hc->Ops->Name, port, r, speed);
        if (r == USB_PORT_HANDOFF) {
            continue;
        }
        Hc->Ops->PortClearChange(Hc, port);
        if (r != USB_OK) {
            Hc->PortRetry[port]++;
            continue;
        }
        HsSleepB(Hc, 20, return);
        dev = UsbDevAttach(Hc, NULL, port, speed);
        /* an attach the cancel word ended: nothing more written to the
           port (design record 0056, section 4, class B) */
        if (dev == NULL && RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
            return;
        }
        if (dev == NULL) {
            Hc->PortRetry[port]++;
            if (Hc->Ops->PortDisable != NULL) {
                Hc->Ops->PortDisable(Hc, port);
            }
            Hc->Ops->PortClearChange(Hc, port);
            continue;
        }
        Hc->RootDev[port] = dev;
        Hc->PortRetry[port] = 0;
    }
}

/* The work entry of one controller (UsbCtlWork, rdcuctl.c; design record
   0056, section 6.1), where the interim seam walked its table */
