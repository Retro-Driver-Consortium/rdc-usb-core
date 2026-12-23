/*
 * cttclass.c - the test class of the harness's contract images (design
 * record 0056, section 7, step 8): what tclass.c reads through the seam's
 * class table and upper half, read here as a host of the host contract
 * reads it, through the presentation upcalls and the device layer
 * (rdcuhost.h: RdcuSvcDevPresent, RdcuSvcDevAbsent, RdcuDevInfo,
 * RdcuDevControl, RdcuDevPipe0, RdcuPipeOpen, RdcuPipeClose, RdcuPipeReset,
 * RdcuXferSubmit, RdcuXferCancel). Written new here; not from WINUSB 1.4.
 * It is not a class driver and answers for none: it reads what a device
 * sends and logs it, in tclass.c's lines, for the runner to judge the same
 * way.
 *
 *   - Every device presented (a hub is the core's own and is not, record
 *     0056, question 1161): its arrival logged, with the product's string
 *     read through RdcuDevControl; a GET_DESCRIPTOR of the device
 *     descriptor, compared with RdcuDevInfo's, and a GET_STATUS; then its
 *     interfaces of alternate 0 bound as tclass.c's entries bind them: a HID
 *     interface's interrupt IN endpoint opened and read, one transfer
 *     outstanding, each report logged from the harness's loop; a bulk-only
 *     storage interface's two bulk endpoints opened. At its absence every
 *     pipe the test class opened is closed (RdcuPipeClose).
 *   - The commands tbot, tbig, tcancel, tover, tctlout, tintout, tctl,
 *     tsched and tacct of tclass.c, each from the harness's loop (a work
 *     context of the host's own), a synchronous transfer being a submit and
 *     the deferred runs of its controller until its callback has run;
 *     tctllong, the control data stages of up to 8,192 bytes on the test
 *     device usb-ctlsplit of record 0055 (configuration uhci-chain). thuge
 *     and tuas are the interim xHCI core's, not on these images.
 *
 * A device is named in the lines and the commands by its record's index
 * here, the host's own; the core's slot is in its arrival line. "tsched",
 * "ls" and "tacct" read the core's state where tclass.c reads it (the
 * periodic lists from memory, a pipe's descriptor, the device slots in
 * use): the harness reads the core's layout, which no host of the contract
 * does.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "usbnt.h"
#include "cthost.h"

#define TC_MAX          32
#define TC_HID_MAX      4
#define TC_REPORT_MAX   64

/* Offsets in the record's own DMA page */
#define TC_CBW          0
#define TC_CSW          64
#define TC_DATA         128             /* one 512-byte block */
#define TC_REPORT       1024            /* TC_HID_MAX reports of TC_REPORT_MAX */
#define TC_BLOCK        512
#define TC_BIG_MAX      0x10000
#define TC_CS_MAX       8192            /* the longest control stage of tctlout and tctllong: above
                                           UHCI's 4,096, so that the core's own refusal is reached */

typedef struct _TC_HID {
    RDCU_PIPE      *Pipe;
    RDCU_XFER       Xfer;
    UCHAR           Open;
    volatile UCHAR  Pending;            /* submitted, not completed */
    volatile UCHAR  Done;               /* completed, not yet reported */
    UCHAR           If;
    ULONG           MaxPacket;
    ULONG           Reports;
    ULONG           Errors;
} TC_HID;

typedef struct _TC_DEV {
    UCHAR           Used;
    UCHAR           HidCount;
    UCHAR           BotOpen;
    UCHAR           BotIf;
    RDCU_HOST      *Host;
    RDCU_DEV       *Dev;
    ULONG           Slot;               /* the core's device slot */
    RDCU_DEV_INFO   Info;
    char            Product[48];
    RDCU_PIPE      *BulkIn;
    RDCU_PIPE      *BulkOut;
    ULONG           BulkMax;
    ULONG           Tag;
    TC_HID          Hid[TC_HID_MAX];
    UCHAR          *Page;               /* kept with the record for its next device */
    ULONG           PagePhys;
    RDCU_XFER       Sync;
    volatile ULONG  SyncDone;
} TC_DEV;

static TC_DEV TcDevs[TC_MAX];

static ULONG TcArrivals;
static ULONG TcDetaches;
static ULONG TcPipesOpened;
static ULONG TcPipesClosed;
static ULONG TcCtlOk;
static ULONG TcCtlFailed;
static ULONG TcReports;

static UCHAR *TcBigBuf;
static ULONG  TcBigPhys;
static UCHAR  TcBigExpect[TC_BIG_MAX];

static UCHAR *Scratch(TC_DEV *t, ULONG Off, ULONG *Phys)
{
    *Phys = t->PagePhys + Off;
    return t->Page + Off;
}

static ULONG HostIndex(TC_DEV *t)
{
    return t->Host->Index;
}

/* The seam's numbering of speeds (usbnt.h, USB_SPEED_*), which the runner
   reads in tclass.c's lines: full 0, low 1, high 2, super 3. */
static ULONG SeamSpeed(ULONG Speed)
{
    switch (Speed) {
    case RDCU_SPEED_LOW:    return 1;
    case RDCU_SPEED_FULL:   return 0;
    case RDCU_SPEED_HIGH:   return 2;
    default:                return 3;
    }
}

/* Its tier below the root port: a nibble of the route string each */
static ULONG Depth(ULONG Route)
{
    ULONG d = 0;

    while (Route != 0) {
        d++;
        Route >>= 4;
    }
    return d;
}

static int Ctl(TC_DEV *t, UCHAR Rt, UCHAR Req, USHORT Value, USHORT Index, USHORT Len, ULONG *Got)
{
    RDCU_U8 setup[8];
    RDCU_U32 got = 0;
    RDCU_U32 r;

    setup[0] = Rt;
    setup[1] = Req;
    setup[2] = (RDCU_U8)(Value & 0xFF);
    setup[3] = (RDCU_U8)(Value >> 8);
    setup[4] = (RDCU_U8)(Index & 0xFF);
    setup[5] = (RDCU_U8)(Index >> 8);
    setup[6] = (RDCU_U8)(Len & 0xFF);
    setup[7] = (RDCU_U8)(Len >> 8);
    r = RdcuDevControl(t->Dev, setup, Len, RDCU_CTL_POLICY_WITHDRAW, &got);
    if (Got != NULL) {
        *Got = got;
    }
    return (int)r;
}

/* The product's string (USB 2.0, 9.6.7), English, as ASCII */
static void ReadProduct(TC_DEV *t)
{
    UCHAR s[255];
    ULONG got = 0;
    ULONG i;
    ULONG n = 0;

    t->Product[0] = 0;
    if (t->Info.Device[15] == 0) {
        return;
    }
    if (Ctl(t, USB_RT_IN | USB_RT_STD | USB_RT_DEVICE, USB_REQ_GET_DESCRIPTOR,
            (USHORT)((USB_DT_STRING << 8) | t->Info.Device[15]), 0x0409, sizeof(s), &got) != RDCU_CTL_DONE) {
        return;
    }
    got = RdcuDevControlData(t->Dev, s, sizeof(s));
    for (i = 2; i + 1 < got && i + 1 < s[0] && n < sizeof(t->Product) - 1; i += 2) {
        t->Product[n++] = (s[i + 1] == 0 && s[i] >= 0x20 && s[i] < 0x7F) ? (char)s[i] : '?';
    }
    t->Product[n] = 0;
}

static int TcControl(TC_DEV *t)
{
    UCHAR desc[18];
    UCHAR st[2];
    ULONG got = 0;
    ULONG got2 = 0;
    int same;
    int r;
    int r2;

    UsbMemSet(desc, 0, sizeof(desc));
    UsbMemSet(st, 0xFF, sizeof(st));
    r = Ctl(t, USB_RT_IN | USB_RT_STD | USB_RT_DEVICE, USB_REQ_GET_DESCRIPTOR, USB_DT_DEVICE << 8, 0,
            sizeof(desc), &got);
    if (r == RDCU_CTL_DONE) {
        got = RdcuDevControlData(t->Dev, desc, sizeof(desc));
    }
    same = (r == RDCU_CTL_DONE && got == sizeof(desc) && UsbMemCmp(desc, t->Info.Device, sizeof(desc)) == 0);
    r2 = Ctl(t, USB_RT_IN | USB_RT_STD | USB_RT_DEVICE, USB_REQ_GET_STATUS, 0, 0, 2, &got2);
    if (r2 == RDCU_CTL_DONE) {
        got2 = RdcuDevControlData(t->Dev, st, sizeof(st));
    }
    if (same && r2 == RDCU_CTL_DONE && got2 == 2) {
        TcCtlOk++;
    } else {
        TcCtlFailed++;
    }
    HarnessPrintf("TCLASS ctl dev %u getdesc %d len %u same %u getstatus %d len %u status %04x\n",
                  (ULONG)(t - TcDevs), r, got, same, r2, got2, GET16(st));
    return same && r2 == RDCU_CTL_DONE && got2 == 2;
}

static RDCU_STATUS TcOpen(TC_DEV *t, const UCHAR *Ep, RDCU_PIPE **Pipe)
{
    RDCU_STATUS r = RdcuPipeOpen(t->Dev, Ep, Pipe);

    if (r == RDCU_OK) {
        TcPipesOpened++;
    }
    return r;
}

static void TcClose(RDCU_PIPE **Pipe)
{
    RDCU_STATUS r;

    if (*Pipe != RDCU_NULL) {
        r = RdcuPipeClose(*Pipe);
        if (r != RDCU_OK) {
            HarnessPrintf("TCLASS close %d\n", r);
        }
        TcPipesClosed++;
        *Pipe = RDCU_NULL;
    }
}

/* ---- Binding: the interfaces of alternate 0 ------------------------ */

static const UCHAR *NextDesc(const UCHAR *d, const UCHAR *End)
{
    return UsbNextDesc(d, End);
}

static void TcHidAttach(TC_DEV *t, const UCHAR *If, const UCHAR *End)
{
    const UCHAR *d;
    TC_HID *h;
    RDCU_STATUS r;

    for (d = NextDesc(If, End); d != NULL && d[1] != USB_DT_INTERFACE; d = NextDesc(d, End)) {
        if (d[1] == USB_DT_ENDPOINT && d[0] >= 7 && (d[2] & 0x80) && (d[3] & 3) == USB_EP_INTERRUPT) {
            break;
        }
    }
    if (d == NULL || d[1] != USB_DT_ENDPOINT || t->HidCount >= TC_HID_MAX) {
        return;
    }
    h = &t->Hid[t->HidCount];
    UsbMemSet(h, 0, sizeof(*h));
    r = TcOpen(t, d, &h->Pipe);
    if (r != RDCU_OK) {
        HarnessPrintf("TCLASS hid dev %u if %u pipe failed %d\n", (ULONG)(t - TcDevs), If[2], r);
        return;
    }
    h->If = If[2];
    h->Open = 1;
    h->MaxPacket = GET16(d + 4) & 0x7FF;
    t->HidCount++;
    HarnessPrintf("TCLASS hid dev %u if %u protocol %u ep %02x maxpacket %u interval %u\n",
                  (ULONG)(t - TcDevs), If[2], If[7], d[2], h->MaxPacket, d[6]);
}

static void TcBotAttach(TC_DEV *t, const UCHAR *If, const UCHAR *End)
{
    const UCHAR *d;
    const UCHAR *in = NULL;
    const UCHAR *out = NULL;
    RDCU_STATUS r;

    if (If[7] != 0x50 || t->BotOpen) {
        return;
    }
    for (d = NextDesc(If, End); d != NULL && d[1] != USB_DT_INTERFACE; d = NextDesc(d, End)) {
        if (d[1] == USB_DT_ENDPOINT && d[0] >= 7 && (d[3] & 3) == USB_EP_BULK) {
            if (d[2] & 0x80) {
                if (in == NULL) in = d;
            } else {
                if (out == NULL) out = d;
            }
        }
    }
    if (in == NULL || out == NULL) {
        return;
    }
    r = TcOpen(t, in, &t->BulkIn);
    if (r == RDCU_OK) {
        r = TcOpen(t, out, &t->BulkOut);
        if (r != RDCU_OK) {
            TcClose(&t->BulkIn);
        }
    }
    if (r != RDCU_OK) {
        HarnessPrintf("TCLASS bot dev %u pipes failed %d\n", (ULONG)(t - TcDevs), r);
        return;
    }
    t->BotOpen = 1;
    t->BotIf = If[2];
    t->BulkMax = GET16(in + 4) & 0x7FF;
    HarnessPrintf("TCLASS bot dev %u if %u in %02x out %02x maxpacket %u\n", (ULONG)(t - TcDevs), If[2], in[2],
                  out[2], t->BulkMax);
}

static void TcBind(TC_DEV *t)
{
    const UCHAR *cfg = t->Info.Config;
    const UCHAR *end;
    const UCHAR *d;

    if (cfg == RDCU_NULL || t->Info.ConfigLength < 9) {
        return;
    }
    end = cfg + t->Info.ConfigLength;
    for (d = cfg; d != NULL; d = NextDesc(d, end)) {
        if (d[1] != USB_DT_INTERFACE || d[0] < 9 || d[3] != 0) {
            continue;
        }
        if (d[5] == 0x03) {
            TcHidAttach(t, d, end);
        } else if (d[5] == 0x08 && d[6] == 0x06) {
            TcBotAttach(t, d, end);
        }
    }
}

/* ---- The upcalls ----------------------------------------------------- */

/* Work context, inside the core's work entry, no lock held (rdcuhost.h):
   the device's information, its product's string, the control transfers,
   the pipes opened. */
RDCU_STATUS TcPresent(RDCU_HOST *Host, RDCU_DEV *Dev)
{
    TC_DEV *t = NULL;
    UCHAR *page;
    ULONG phys;
    int i;

    for (i = 0; i < TC_MAX; i++) {
        if (!TcDevs[i].Used) {
            t = &TcDevs[i];
            break;
        }
    }
    if (t == NULL) {
        HarnessPrintf("TCLASS arrival refused: no record\n");
        return RDCU_E_NOMEM;
    }
    page = t->Page;
    phys = t->PagePhys;
    if (page == NULL) {
        page = (UCHAR *)CtDmaAlloc(4096, &phys);
        if (page == NULL) {
            return RDCU_E_NOMEM;
        }
    }
    UsbMemSet(t, 0, sizeof(*t));
    t->Page = page;
    t->PagePhys = phys;
    t->Used = 1;
    t->Host = Host;
    t->Dev = Dev;
    t->Slot = ((USB_DEV *)(void *)Dev)->Index;
    if (RdcuDevInfo(Dev, &t->Info) != RDCU_OK) {
        t->Used = 0;
        return RDCU_E_GONE;
    }
    ReadProduct(t);
    TcArrivals++;
    HarnessPrintf("TCLASS arrival dev %u %04x:%04x hc %u speed %u hub 0 depth %u port %u slot %u product '%s'\n",
                  (ULONG)(t - TcDevs), GET16(t->Info.Device + 8), GET16(t->Info.Device + 10), HostIndex(t),
                  SeamSpeed(t->Info.Speed), Depth(t->Info.Route), t->Info.Port, t->Slot, t->Product);
    TcControl(t);
    TcBind(t);
    return RDCU_OK;
}

static TC_DEV *Find(RDCU_DEV *Dev)
{
    int i;

    for (i = 0; i < TC_MAX; i++) {
        if (TcDevs[i].Used && TcDevs[i].Dev == Dev) {
            return &TcDevs[i];
        }
    }
    return NULL;
}

/* Work context, the device's absence begun: every pipe of the test class
   closed; nothing left to wait for. */
RDCU_U32 TcAbsent(RDCU_HOST *Host, RDCU_DEV *Dev)
{
    TC_DEV *t = Find(Dev);
    ULONG before = TcPipesClosed;
    int i;

    (void)Host;
    TcDetaches++;
    if (t == NULL) {
        HarnessPrintf("TCLASS detach of a device not presented\n");
        return 0;
    }
    for (i = 0; i < t->HidCount; i++) {
        TcClose(&t->Hid[i].Pipe);
        t->Hid[i].Open = 0;
    }
    TcClose(&t->BulkIn);
    TcClose(&t->BulkOut);
    t->BotOpen = 0;
    t->Used = 0;
    HarnessPrintf("TCLASS detach dev %u pipes closed %u\n", (ULONG)(t - TcDevs), TcPipesClosed - before);
    return 0;
}

/* ---- HID: the interrupt IN endpoint read ------------------------------ */

/* Deferred context, no lock held. */
static void TcIntDone(RDCU_XFER *Xfer)
{
    TC_HID *h = (TC_HID *)Xfer->Context;

    h->Pending = 0;
    h->Done = 1;
}

static void TcHidSubmit(TC_DEV *t, TC_HID *h, int Slot)
{
    ULONG phys;
    UCHAR *buf = Scratch(t, TC_REPORT + (ULONG)Slot * TC_REPORT_MAX, &phys);
    RDCU_STATUS r;

    UsbMemSet(&h->Xfer, 0, sizeof(h->Xfer));
    h->Xfer.Pipe = h->Pipe;
    h->Xfer.Buffer = buf;
    h->Xfer.DevAddr = phys;
    h->Xfer.Length = h->MaxPacket > TC_REPORT_MAX ? TC_REPORT_MAX : h->MaxPacket;
    h->Xfer.Direction = RDCU_DIR_IN;
    h->Xfer.Flags = RDCU_XFER_SHORT_OK;
    h->Xfer.Complete = TcIntDone;
    h->Xfer.Context = h;
    h->Pending = 1;
    r = RdcuXferSubmit(h->Pipe, &h->Xfer);
    if (r != RDCU_OK) {
        h->Pending = 0;
        h->Errors++;
        HarnessPrintf("TCLASS int dev %u if %u submit failed %d\n", (ULONG)(t - TcDevs), h->If, r);
    }
}

/* The harness's loop, a work context of the host's own, no lock held. */
void TcService(void)
{
    int i;
    int j;

    for (i = 0; i < TC_MAX; i++) {
        TC_DEV *t = &TcDevs[i];
        if (!t->Used) {
            continue;
        }
        for (j = 0; j < t->HidCount; j++) {
            TC_HID *h = &t->Hid[j];
            if (!h->Open) {
                continue;
            }
            if (h->Done) {
                h->Done = 0;
                if (h->Xfer.Status == RDCU_OK) {
                    char hex[3 * TC_REPORT_MAX + 1];
                    UCHAR *buf = (UCHAR *)h->Xfer.Buffer;
                    ULONG k;
                    int n = 0;
                    h->Reports++;
                    TcReports++;
                    hex[0] = 0;
                    for (k = 0; k < h->Xfer.Actual && k < TC_REPORT_MAX; k++) {
                        n += UsbFormat(hex + n, (int)sizeof(hex) - n, "%s%02x", k ? " " : "", buf[k]);
                    }
                    HarnessPrintf("TCLASS int dev %u if %u report %u len %u data %s\n", (ULONG)i, h->If,
                                  h->Reports, (ULONG)h->Xfer.Actual, hex);
                } else if (h->Xfer.Status != RDCU_E_CANCELLED) {
                    h->Errors++;
                    HarnessPrintf("TCLASS int dev %u if %u status %d\n", (ULONG)i, h->If, h->Xfer.Status);
                }
            }
            if (!h->Pending && h->Errors < 8) {
                TcHidSubmit(t, h, j);
            }
        }
    }
}

/* ---- A synchronous transfer: a submit and the deferred runs ----------- */

static void TcSyncDone(RDCU_XFER *Xfer)
{
    ((TC_DEV *)Xfer->Context)->SyncDone = 1;
}

/* One transfer: its status (RDCU_E_TIMEOUT after Ms, the transfer then
   cancelled by the work form). */
static int TcXferOne(TC_DEV *t, RDCU_PIPE *Pipe, void *Buf, ULONG Phys, ULONG Len, int In, ULONG Ms, ULONG *Got)
{
    RDCU_XFER *x = &t->Sync;
    ULONG start;
    RDCU_STATUS r;

    *Got = 0;
    UsbMemSet(x, 0, sizeof(*x));
    x->Pipe = Pipe;
    x->Buffer = Buf;
    x->DevAddr = Phys;
    x->Length = Len;
    x->Direction = In ? RDCU_DIR_IN : RDCU_DIR_OUT;
    x->Flags = In ? RDCU_XFER_SHORT_OK : 0;
    x->Complete = TcSyncDone;
    x->Context = t;
    t->SyncDone = 0;
    r = RdcuXferSubmit(Pipe, x);
    if (r != RDCU_OK) {
        return r;
    }
    start = CtTimeMs();
    while (!t->SyncDone && CtTimeMs() - start <= Ms) {
        CtServe(t->Host);
        RdcuSvcStall(100);
    }
    if (!t->SyncDone) {
        (void)RdcuXferCancel(Pipe);
        *Got = x->Actual;
        return RDCU_E_TIMEOUT;
    }
    *Got = x->Actual;
    return x->Status;
}

/* A synchronous transfer as the seam's UsbTransfer makes one: in segments
   of at most the core's MaxTransfer (RDCU_DEV_INFO; splitting is the
   owner's on the contract, record 0056, P9), none crossing a 64 KB line,
   each but the last a whole number of the endpoint's packets, ending at
   the first error or short segment; a short IN is not an error. */
static int TcXferMp(TC_DEV *t, RDCU_PIPE *Pipe, ULONG MaxP, void *Buf, ULONG Phys, ULONG Len, int In, ULONG Ms,
                    ULONG *Got)
{
    ULONG done = 0;
    ULONG hcmax = t->Info.MaxTransfer;
    int r = RDCU_OK;

    if (MaxP == 0) {
        MaxP = 8;
    }
    do {
        ULONG seg = Len - done;
        ULONG bound = 0x10000 - ((Phys + done) & 0xFFFF);
        ULONG act = 0;
        if (seg > bound) {
            seg = bound;
        }
        if (hcmax != 0 && seg > hcmax) {
            seg = hcmax;
        }
        if (seg < Len - done) {
            seg -= seg % MaxP;
            if (seg == 0) {
                r = RDCU_E_PARAM;
                break;
            }
        }
        r = TcXferOne(t, Pipe, (UCHAR *)Buf + done, Phys + done, seg, In, Ms, &act);
        done += act;
        if (r != RDCU_OK || act < seg) {
            break;
        }
    } while (done < Len);
    *Got = done;
    return r;
}

/* On the bulk pipes, whose packet is BulkMax */
static int TcXfer(TC_DEV *t, RDCU_PIPE *Pipe, void *Buf, ULONG Phys, ULONG Len, int In, ULONG Ms, ULONG *Got)
{
    return TcXferMp(t, Pipe, t->BulkMax, Buf, Phys, Len, In, Ms, Got);
}

static void TcSleep(TC_DEV *t, ULONG Ms)
{
    ULONG start = CtTimeMs();

    while (CtTimeMs() - start <= Ms) {
        CtServe(t->Host);
        RdcuSvcStall(100);
    }
}

/* ---- Bulk-only storage (tclass.c's commands) --------------------------- */

static int TcBot(TC_DEV *t, const UCHAR *Cb, UCHAR CbLen, int In, ULONG Len, ULONG *Got, UCHAR *Status)
{
    ULONG cbwPhys, cswPhys, dataPhys;
    UCHAR *cbw = Scratch(t, TC_CBW, &cbwPhys);
    UCHAR *csw = Scratch(t, TC_CSW, &cswPhys);
    UCHAR *data = Scratch(t, TC_DATA, &dataPhys);
    ULONG act = 0;
    int r;

    *Got = 0;
    *Status = 0xFF;
    UsbMemSet(cbw, 0, 31);
    PUT32(cbw, 0x43425355UL);
    PUT32(cbw + 4, ++t->Tag);
    PUT32(cbw + 8, Len);
    cbw[12] = (UCHAR)(In ? 0x80 : 0x00);
    cbw[14] = CbLen;
    UsbMemCpy(cbw + 15, Cb, CbLen);
    r = TcXfer(t, t->BulkOut, cbw, cbwPhys, 31, 0, 5000, &act);
    if (r != RDCU_OK) {
        return r;
    }
    if (Len != 0) {
        RDCU_PIPE *p = In ? t->BulkIn : t->BulkOut;
        r = TcXfer(t, p, data, dataPhys, Len, In, 5000, Got);
        if (r == RDCU_E_STALL) {
            r = RdcuPipeReset(p);
        }
        if (r != RDCU_OK) {
            return r;
        }
    }
    UsbMemSet(csw, 0, 13);
    r = TcXfer(t, t->BulkIn, csw, cswPhys, 13, 1, 5000, &act);
    if (r == RDCU_E_STALL) {
        r = RdcuPipeReset(t->BulkIn);
        if (r == RDCU_OK) {
            r = TcXfer(t, t->BulkIn, csw, cswPhys, 13, 1, 5000, &act);
        }
    }
    if (r != RDCU_OK) {
        return r;
    }
    if (act != 13 || GET32(csw) != 0x53425355UL || GET32(csw + 4) != t->Tag) {
        return RDCU_E_IO;
    }
    *Status = csw[12];
    return RDCU_OK;
}

static void TcPattern(UCHAR *Buf, ULONG Seed)
{
    ULONG i;

    for (i = 0; i < TC_BLOCK; i++) {
        Buf[i] = (UCHAR)(i * 7 + (i >> 8) + Seed);
    }
}

static TC_DEV *TcBotDev(ULONG Index, const char *What)
{
    if (Index >= TC_MAX || !TcDevs[Index].Used || !TcDevs[Index].BotOpen) {
        HarnessPrintf("TCLASS %s dev %u not a storage device of the test class\n", What, Index);
        return NULL;
    }
    return &TcDevs[Index];
}

static int TcBigAlloc(void)
{
    if (TcBigBuf == NULL) {
        TcBigBuf = (UCHAR *)CtDmaAlloc(TC_BIG_MAX, &TcBigPhys);
    }
    return TcBigBuf != NULL;
}

static void TcBotRun(ULONG Index, ULONG Lba, ULONG Seed)
{
    TC_DEV *t = TcBotDev(Index, "bot");
    UCHAR cb[16];
    UCHAR st;
    ULONG got;
    ULONG phys;
    UCHAR *data;
    UCHAR expect[TC_BLOCK];
    char vendor[9];
    char product[17];
    ULONG lastLba = 0;
    ULONG blockLen = 0;
    ULONG bad;
    ULONG i;
    int r;

    if (t == NULL) {
        return;
    }
    data = Scratch(t, TC_DATA, &phys);
    UsbMemSet(cb, 0, sizeof(cb));
    cb[0] = 0x12;                       /* INQUIRY (SPC) */
    cb[4] = 36;
    r = TcBot(t, cb, 6, 1, 36, &got, &st);
    UsbMemSet(vendor, 0, sizeof(vendor));
    UsbMemSet(product, 0, sizeof(product));
    if (r == RDCU_OK && got >= 32) {
        UsbMemCpy(vendor, data + 8, 8);
        UsbMemCpy(product, data + 16, 16);
    }
    HarnessPrintf("TCLASS bot dev %u inquiry %d csw %u len %u type %02x vendor '%s' product '%s'\n",
                  Index, r, st, got, r == RDCU_OK ? data[0] : 0xFF, vendor, product);
    for (i = 0; i < 3; i++) {
        UsbMemSet(cb, 0, sizeof(cb));   /* TEST UNIT READY; a unit attention clears with the first */
        r = TcBot(t, cb, 6, 0, 0, &got, &st);
        HarnessPrintf("TCLASS bot dev %u tur %d csw %u\n", Index, r, st);
        if (r != RDCU_OK || st == 0) {
            break;
        }
        UsbMemSet(cb, 0, sizeof(cb));
        cb[0] = 0x03;                   /* REQUEST SENSE */
        cb[4] = 18;
        r = TcBot(t, cb, 6, 1, 18, &got, &st);
        HarnessPrintf("TCLASS bot dev %u sense %d csw %u key %x asc %02x\n", Index, r, st,
                      r == RDCU_OK && got >= 13 ? data[2] & 0xF : 0xFF, r == RDCU_OK && got >= 13 ? data[12] : 0xFF);
    }
    UsbMemSet(cb, 0, sizeof(cb));
    cb[0] = 0x25;                       /* READ CAPACITY (10) (SBC) */
    r = TcBot(t, cb, 10, 1, 8, &got, &st);
    if (r == RDCU_OK && got == 8) {
        lastLba = GETBE32(data);
        blockLen = GETBE32(data + 4);
    }
    HarnessPrintf("TCLASS bot dev %u capacity %d csw %u last %u block %u\n", Index, r, st, lastLba, blockLen);
    if (r != RDCU_OK || st != 0 || blockLen != TC_BLOCK || Lba > lastLba) {
        HarnessPrintf("TCLASS bot dev %u result fail (no write and read)\n", Index);
        return;
    }
    TcPattern(expect, Seed);
    UsbMemCpy(data, expect, TC_BLOCK);
    UsbMemSet(cb, 0, sizeof(cb));
    cb[0] = 0x2A;                       /* WRITE (10) */
    PUTBE32(cb + 2, Lba);
    PUTBE16(cb + 7, 1);
    r = TcBot(t, cb, 10, 0, TC_BLOCK, &got, &st);
    HarnessPrintf("TCLASS bot dev %u write %d csw %u len %u lba %u\n", Index, r, st, got, Lba);
    if (r != RDCU_OK || st != 0) {
        HarnessPrintf("TCLASS bot dev %u result fail (write)\n", Index);
        return;
    }
    UsbMemSet(data, 0xEE, TC_BLOCK);
    cb[0] = 0x28;                       /* READ (10) */
    r = TcBot(t, cb, 10, 1, TC_BLOCK, &got, &st);
    bad = 0;
    for (i = 0; i < TC_BLOCK; i++) {
        if (data[i] != expect[i]) {
            bad++;
        }
    }
    HarnessPrintf("TCLASS bot dev %u read %d csw %u len %u lba %u bad %u\n", Index, r, st, got, Lba, bad);
    HarnessPrintf("TCLASS bot dev %u result %s\n", Index,
                  (r == RDCU_OK && st == 0 && got == TC_BLOCK && bad == 0) ? "pass" : "fail");
}

static void TcBigRun(ULONG Index, ULONG Lba, ULONG Blocks, ULONG Seed)
{
    TC_DEV *t = TcBotDev(Index, "big");
    UCHAR cb[16];
    UCHAR st = 0xFF;
    ULONG got = 0;
    ULONG len = Blocks * TC_BLOCK;
    ULONG bad;
    ULONG i;
    int pass;
    int r = RDCU_OK;

    if (t == NULL) {
        return;
    }
    if (Blocks == 0 || len > TC_BIG_MAX || !TcBigAlloc()) {
        HarnessPrintf("TCLASS big dev %u blocks %u out of range or no buffer\n", Index, Blocks);
        return;
    }
    for (i = 0; i < len; i++) {
        TcBigExpect[i] = (UCHAR)(i * 13 + (i >> 9) + Seed);
    }
    UsbMemCpy(TcBigBuf, TcBigExpect, len);
    UsbMemSet(cb, 0, sizeof(cb));
    PUTBE32(cb + 2, Lba);
    PUTBE16(cb + 7, Blocks);
    for (pass = 0; pass < 2; pass++) {
        int in = pass == 1;
        ULONG cbwPhys, cswPhys, act = 0;
        UCHAR *cbw = Scratch(t, TC_CBW, &cbwPhys);
        UCHAR *csw = Scratch(t, TC_CSW, &cswPhys);
        UsbMemSet(cbw, 0, 31);
        PUT32(cbw, 0x43425355UL);
        PUT32(cbw + 4, ++t->Tag);
        PUT32(cbw + 8, len);
        cbw[12] = (UCHAR)(in ? 0x80 : 0x00);
        cbw[14] = 10;
        cb[0] = (UCHAR)(in ? 0x28 : 0x2A);
        UsbMemCpy(cbw + 15, cb, 10);
        if (in) {
            UsbMemSet(TcBigBuf, 0xEE, len);
        }
        st = 0xFF;
        got = 0;
        r = TcXfer(t, t->BulkOut, cbw, cbwPhys, 31, 0, 5000, &act);
        if (r == RDCU_OK) {
            r = TcXfer(t, in ? t->BulkIn : t->BulkOut, TcBigBuf, TcBigPhys, len, in, 10000, &got);
        }
        if (r == RDCU_OK) {
            UsbMemSet(csw, 0, 13);
            r = TcXfer(t, t->BulkIn, csw, cswPhys, 13, 1, 5000, &act);
            if (r == RDCU_OK && (act != 13 || GET32(csw) != 0x53425355UL || GET32(csw + 4) != t->Tag)) {
                r = RDCU_E_IO;
            }
            if (r == RDCU_OK) {
                st = csw[12];
            }
        }
        HarnessPrintf("TCLASS big dev %u %s %d csw %u len %u lba %u blocks %u\n", Index, in ? "read" : "write", r,
                      st, got, Lba, Blocks);
        if (r != RDCU_OK || st != 0 || got != len) {
            HarnessPrintf("TCLASS big dev %u blocks %u result fail (%s)\n", Index, Blocks, in ? "read" : "write");
            return;
        }
    }
    bad = 0;
    for (i = 0; i < len; i++) {
        if (TcBigBuf[i] != TcBigExpect[i]) {
            bad++;
        }
    }
    HarnessPrintf("TCLASS big dev %u blocks %u bad %u result %s\n", Index, Blocks, bad, bad == 0 ? "pass" : "fail");
}

/* ---- Transfers in parts, for the OHCI core's OUT packet budget -------- */

static RDCU_XFER       TcAsync;
static volatile ULONG  TcAsyncDone;

static void TcAsyncComplete(RDCU_XFER *Xfer)
{
    (void)Xfer;
    TcAsyncDone++;
}

static int TcCbw(TC_DEV *t, int In, ULONG Lba, ULONG Blocks, ULONG DataLen)
{
    ULONG cbwPhys, act = 0;
    UCHAR *cbw = Scratch(t, TC_CBW, &cbwPhys);

    UsbMemSet(cbw, 0, 31);
    PUT32(cbw, 0x43425355UL);
    PUT32(cbw + 4, ++t->Tag);
    PUT32(cbw + 8, DataLen);
    cbw[12] = (UCHAR)(In ? 0x80 : 0x00);
    cbw[14] = 10;
    cbw[15] = (UCHAR)(In ? 0x28 : 0x2A);
    PUTBE32(cbw + 17, Lba);
    PUTBE16(cbw + 22, Blocks);
    return TcXfer(t, t->BulkOut, cbw, cbwPhys, 31, 0, 5000, &act);
}

static int TcCsw(TC_DEV *t, UCHAR *Status)
{
    ULONG cswPhys, act = 0;
    UCHAR *csw = Scratch(t, TC_CSW, &cswPhys);
    int r;

    *Status = 0xFF;
    UsbMemSet(csw, 0, 13);
    r = TcXfer(t, t->BulkIn, csw, cswPhys, 13, 1, 5000, &act);
    if (r == RDCU_OK && (act != 13 || GET32(csw) != 0x53425355UL)) {
        r = RDCU_E_IO;
    }
    if (r == RDCU_OK) {
        *Status = csw[12];
    }
    return r;
}

/* Bulk-Only Mass Storage Reset, through RdcuDevControl (no data stage),
   and both halts cleared (RdcuPipeReset). */
static void TcBotRecover(TC_DEV *t, const char *What)
{
    int r1 = Ctl(t, USB_RT_OUT | USB_RT_CLASS | USB_RT_INTERFACE, 0xFF, 0, t->BotIf, 0, NULL);
    int r2 = RdcuPipeReset(t->BulkIn);
    int r3 = RdcuPipeReset(t->BulkOut);

    HarnessPrintf("TCLASS %s dev %u recovery reset %d clear-in %d clear-out %d\n", What, (ULONG)(t - TcDevs), r1,
                  r2, r3);
}

static void TcCancelRun(ULONG Index, ULONG Lba, ULONG Blocks, ULONG WaitMs)
{
    TC_DEV *t = TcBotDev(Index, "cancel");
    ULONG len = Blocks * TC_BLOCK;
    ULONG queued = 0;
    ULONG before;
    USB_XFER *req;
    int r;

    if (t == NULL) {
        return;
    }
    if (Blocks == 0 || len > TC_BIG_MAX || !TcBigAlloc()) {
        HarnessPrintf("TCLASS cancel dev %u blocks %u out of range or no buffer\n", Index, Blocks);
        return;
    }
    UsbMemSet(TcBigBuf, 0x5A, len);
    r = TcCbw(t, 0, Lba, Blocks, len);
    if (r != RDCU_OK) {
        HarnessPrintf("TCLASS cancel dev %u cbw %d\n", Index, r);
        return;
    }
    UsbMemSet(&TcAsync, 0, sizeof(TcAsync));
    TcAsync.Pipe = t->BulkOut;
    TcAsync.Buffer = TcBigBuf;
    TcAsync.DevAddr = TcBigPhys;
    TcAsync.Length = len;
    TcAsync.Direction = RDCU_DIR_OUT;
    TcAsync.Complete = TcAsyncComplete;
    TcAsyncDone = 0;
    r = RdcuXferSubmit(t->BulkOut, &TcAsync);
    if (r != RDCU_OK) {
        HarnessPrintf("TCLASS cancel dev %u submit %d\n", Index, r);
        return;
    }
    RdcuSvcStall(WaitMs * 1000);        /* no deferred run: no next part is queued */
    /* the core's request (record 0056, section 6.5: Core[0]), still the
       core's: the parts it has given, as tclass.c reads them */
    req = (USB_XFER *)(void *)TcAsync.Core[0];
    if (req != NULL) {
        queued = req->Hc[1];
    }
    before = TcAsyncDone;
    r = RdcuXferCancel(t->BulkOut);
    TcSleep(t, 50);                     /* deferred runs: a late completion would count */
    HarnessPrintf("TCLASS cancel dev %u blocks %u wait %u queued %u before %u completions %u status %d len %u "
                  "cancel %d\n", Index, Blocks, WaitMs, queued, before, TcAsyncDone, TcAsync.Status,
                  (ULONG)TcAsync.Actual, r);
    TcBotRecover(t, "cancel");
}

static void TcOverRun(ULONG Index, ULONG Lba)
{
    TC_DEV *t = TcBotDev(Index, "over");
    ULONG got = 0;
    ULONG bad = 0;
    ULONG i;
    UCHAR st;
    int r, rc, rs;

    if (t == NULL || !TcBigAlloc()) {
        return;
    }
    for (i = 0; i < 4096; i++) {
        TcBigExpect[i] = (UCHAR)(i * 5 + (i >> 8) + 0x33);
    }
    UsbMemCpy(TcBigBuf, TcBigExpect, 4096);
    r = TcCbw(t, 0, Lba, 4, 2048);
    if (r == RDCU_OK) {
        r = TcXfer(t, t->BulkOut, TcBigBuf, TcBigPhys, 4096, 0, 5000, &got);
    }
    rc = RdcuPipeReset(t->BulkOut);
    rs = TcCsw(t, &st);
    HarnessPrintf("TCLASS over dev %u write %d len %u clear %d csw %d status %u\n", Index, r, got, rc, rs, st);
    if (rs != RDCU_OK) {
        TcBotRecover(t, "over");
    }
    UsbMemSet(TcBigBuf, 0xEE, 2048);
    r = TcCbw(t, 1, Lba, 4, 2048);
    got = 0;
    if (r == RDCU_OK) {
        r = TcXfer(t, t->BulkIn, TcBigBuf, TcBigPhys, 2048, 1, 5000, &got);
    }
    rs = TcCsw(t, &st);
    for (i = 0; i < 2048; i++) {
        if (TcBigBuf[i] != TcBigExpect[i]) {
            bad++;
        }
    }
    HarnessPrintf("TCLASS over dev %u read %d len %u csw %d status %u bad %u\n", Index, r, got, rs, st, bad);
}

/* "tctlout <dev> <len>": one control OUT of len bytes, a client's control
   transfer on the default pipe (RdcuDevPipe0, RdcuXferSubmit with Setup),
   an RNDIS KEEPALIVE message padded to len (RNDIS 1.0, 2.2.12; CDC 1.2,
   6.2.1), then GET_ENCAPSULATED_RESPONSE through RdcuDevControl. Up to
   TC_CS_MAX bytes, so that a length above a core's own limit reaches the
   core and is refused there. */
static void TcCtlOutRun(ULONG Index, ULONG Len)
{
    TC_DEV *t;
    UCHAR resp[64];
    ULONG got = 0;
    ULONG got2 = 0;
    ULONG i;
    int r, r2;
    int submit;

    if (Index >= TC_MAX || !TcDevs[Index].Used || Len < 12 || Len > TC_CS_MAX || !TcBigAlloc()) {
        HarnessPrintf("TCLASS ctlout dev %u no device or length %u\n", Index, Len);
        return;
    }
    t = &TcDevs[Index];
    for (i = 0; i < Len; i++) {
        TcBigBuf[i] = (UCHAR)(i * 3 + 1);
    }
    PUT32(TcBigBuf, 0x00000008UL);      /* REMOTE_NDIS_KEEPALIVE_MSG */
    PUT32(TcBigBuf + 4, Len);
    PUT32(TcBigBuf + 8, 0x12340000UL | Len);  /* RequestID, of this length */
    UsbMemSet(&t->Sync, 0, sizeof(t->Sync));
    t->Sync.Setup[0] = USB_RT_OUT | USB_RT_CLASS | USB_RT_INTERFACE;
    t->Sync.Setup[1] = 0x00;
    t->Sync.Setup[6] = (RDCU_U8)(Len & 0xFF);
    t->Sync.Setup[7] = (RDCU_U8)(Len >> 8);
    {
        /* TcXfer fills a transfer of its own; the setup packet is set here */
        RDCU_XFER *x = &t->Sync;
        RDCU_PIPE *p0 = RdcuDevPipe0(t->Dev);
        ULONG start;
        x->Pipe = p0;
        x->Buffer = TcBigBuf;
        x->DevAddr = TcBigPhys;
        x->Length = Len;
        x->Direction = RDCU_DIR_OUT;
        x->Complete = TcSyncDone;
        x->Context = t;
        t->SyncDone = 0;
        r = RdcuXferSubmit(p0, x);
        submit = r;
        if (r == RDCU_OK) {
            start = CtTimeMs();
            while (!t->SyncDone && CtTimeMs() - start <= 2000) {
                CtServe(t->Host);
                RdcuSvcStall(100);
            }
            if (!t->SyncDone) {
                (void)RdcuXferCancel(p0);
                r = RDCU_E_TIMEOUT;
            } else {
                r = x->Status;
            }
            got = x->Actual;
        }
    }
    UsbMemSet(resp, 0, sizeof(resp));
    r2 = Ctl(t, USB_RT_IN | USB_RT_CLASS | USB_RT_INTERFACE, 0x01, 0, 0, sizeof(resp), &got2);
    if (r2 == RDCU_CTL_DONE) {
        got2 = RdcuDevControlData(t->Dev, resp, sizeof(resp));
    }
    HarnessPrintf("TCLASS ctlout dev %u config %u maxpacket %u send %d len %u response %d len %u type %08x id %08x "
                  "rstatus %08x submit %d first %02x\n",
                  Index, t->Info.Config != RDCU_NULL ? t->Info.Config[5] : 0, t->Info.Device[7], r, got, r2, got2,
                  got2 >= 12 ? GET32(resp) : 0, got2 >= 12 ? GET32(resp + 8) : 0, got2 >= 16 ? GET32(resp + 12) : 0,
                  submit, resp[0]);
}

/* ---- "tctllong": long control data stages on usb-ctlsplit ------------ */

/* The test device usb-ctlsplit of the uhci-chain configuration
   (docs/testing/control-data-split.md, "UHCI's control chain in a guest"):
   its vendor requests C1h (IN of a pattern, wIndex bytes of it), C2h (OUT,
   compared), C6h and C7h (the same, the packet carrying byte wIndex
   stalled), C3h (its counts) and C4h (the counts cleared). Byte i of the
   pattern of seed s is (i * 7 + (i >> 8) * 13 + s) & 255. */
static int Word(const char *s, const char *w, const char **Rest);

#define TC_CS_IN        0xC1
#define TC_CS_OUT       0xC2
#define TC_CS_COUNTS    0xC3
#define TC_CS_CLEAR     0xC4
#define TC_CS_INSTALL   0xC6
#define TC_CS_OUTSTALL  0xC7
#define TC_CS_NCOUNTS   12
#define TC_CS_GUARD     64              /* bytes past the stage checked untouched */

static UCHAR TcCsByte(ULONG i, ULONG Seed)
{
    return (UCHAR)(i * 7 + (i >> 8) * 13 + Seed);
}

/* What an IN's buffer holds before it: at each byte not the pattern's, so
   that a byte the request leaves untouched is not taken for data */
static UCHAR TcCsFill(ULONG i, ULONG Seed)
{
    return (UCHAR)~TcCsByte(i, Seed);
}

/* FNV-1a, 32 bits, over Len bytes */
static ULONG TcHash(const UCHAR *b, ULONG Len)
{
    ULONG h = 0x811C9DC5UL;
    ULONG i;

    for (i = 0; i < Len; i++) {
        h = (h ^ b[i]) * 0x01000193UL;
    }
    return h;
}

/* One client control transfer on the default pipe (RdcuDevPipe0,
   RdcuXferSubmit with Setup), Len bytes of TcBigBuf. *Submit is
   RdcuXferSubmit's answer; the transfer's status is returned (the submit's
   refusal where it refused). */
static int TcPipe0(TC_DEV *t, UCHAR Rt, UCHAR Req, USHORT Value, USHORT Index, ULONG Len, ULONG Ms,
                   int *Submit, ULONG *Got)
{
    RDCU_XFER *x = &t->Sync;
    RDCU_PIPE *p0 = RdcuDevPipe0(t->Dev);
    ULONG start;
    int r;

    *Got = 0;
    UsbMemSet(x, 0, sizeof(*x));
    x->Setup[0] = Rt;
    x->Setup[1] = Req;
    x->Setup[2] = (RDCU_U8)(Value & 0xFF);
    x->Setup[3] = (RDCU_U8)(Value >> 8);
    x->Setup[4] = (RDCU_U8)(Index & 0xFF);
    x->Setup[5] = (RDCU_U8)(Index >> 8);
    x->Setup[6] = (RDCU_U8)(Len & 0xFF);
    x->Setup[7] = (RDCU_U8)((Len >> 8) & 0xFF);
    x->Pipe = p0;
    x->Buffer = TcBigBuf;
    x->DevAddr = TcBigPhys;
    x->Length = Len;
    x->Direction = (Rt & USB_RT_IN) ? RDCU_DIR_IN : RDCU_DIR_OUT;
    x->Flags = (Rt & USB_RT_IN) ? RDCU_XFER_SHORT_OK : 0;
    x->Complete = TcSyncDone;
    x->Context = t;
    t->SyncDone = 0;
    r = RdcuXferSubmit(p0, x);
    *Submit = r;
    if (r != RDCU_OK) {
        return r;
    }
    start = CtTimeMs();
    while (!t->SyncDone && CtTimeMs() - start <= Ms) {
        CtServe(t->Host);
        RdcuSvcStall(100);
    }
    if (!t->SyncDone) {
        (void)RdcuXferCancel(p0);
        *Got = x->Actual;
        return RDCU_E_TIMEOUT;
    }
    *Got = x->Actual;
    return x->Status;
}

/* The device's counts (C3h, through RdcuDevControl) */
static void TcCsCounts(TC_DEV *t, ULONG Index)
{
    UCHAR c[TC_CS_NCOUNTS * 4];
    ULONG got = 0;
    ULONG i;
    int r;
    char line[TC_CS_NCOUNTS * 11 + 1];
    int n = 0;

    UsbMemSet(c, 0, sizeof(c));
    r = Ctl(t, USB_RT_IN | USB_RT_VENDOR | USB_RT_DEVICE, TC_CS_COUNTS, 0, 0, sizeof(c), &got);
    if (r == RDCU_CTL_DONE) {
        got = RdcuDevControlData(t->Dev, c, sizeof(c));
    }
    line[0] = 0;
    for (i = 0; i < TC_CS_NCOUNTS; i++) {
        n += UsbFormat(line + n, (int)sizeof(line) - n, " %u", i * 4 + 4 <= got ? GET32(c + i * 4) : 0);
    }
    HarnessPrintf("TCLASS ctlcounts dev %u r %d len %u counts%s\n", Index, r, got, line);
}

/* "tctllong <dev> <op> <len> <arg> <seed>", op:
     in        C1h IN of len bytes, the device answering arg of them
     out       C2h OUT of len bytes of the pattern
     install   C6h IN of len bytes, the packet carrying byte arg stalled
     outstall  C7h OUT of len bytes, the same
     cfg       GET_DESCRIPTOR of the configuration, len bytes
     dcin      C1h IN of len bytes through RdcuDevControl (arg as for in)
     enumcfg   the configuration enumeration read (RdcuDevInfo)
     counts    the device's counts; clear: set to zero
   The line: the submit's answer, the status, the bytes moved, the bytes of
   an IN that differ from the pattern (or, for cfg, the FNV-1a hash of what
   was read), the bytes past them that changed. */
static void TcCtlLongRun(ULONG Index, const char *Op, ULONG Len, ULONG Arg, ULONG Seed)
{
    TC_DEV *t;
    ULONG got = 0;
    ULONG bad = 0;
    ULONG past = 0;
    ULONG hash = 0;
    ULONG i;
    int submit = RDCU_OK;
    int r;
    UCHAR rt;
    UCHAR req;
    int in;
    int ctl = 0;

    if (Index >= TC_MAX || !TcDevs[Index].Used || Len > TC_CS_MAX || !TcBigAlloc()) {
        HarnessPrintf("TCLASS ctllong dev %u no device or length %u\n", Index, Len);
        return;
    }
    t = &TcDevs[Index];
    if (Word(Op, "counts", &Op)) {
        TcCsCounts(t, Index);
        return;
    }
    if (Word(Op, "clear", &Op)) {
        r = Ctl(t, USB_RT_OUT | USB_RT_VENDOR | USB_RT_DEVICE, TC_CS_CLEAR, 0, 0, 0, &got);
        HarnessPrintf("TCLASS ctlclear dev %u r %d\n", Index, r);
        return;
    }
    if (Word(Op, "enumcfg", &Op)) {
        ULONG n = t->Info.Config != RDCU_NULL ? (ULONG)t->Info.ConfigLength : 0;
        HarnessPrintf("TCLASS ctlenumcfg dev %u len %u total %u hash %08x\n", Index, n,
                      n >= 4 ? (ULONG)GET16(t->Info.Config + 2) : 0, n ? TcHash(t->Info.Config, n) : 0);
        return;
    }
    if (Word(Op, "dcin", &Op)) {
        ctl = 1;
        rt = USB_RT_IN | USB_RT_VENDOR | USB_RT_DEVICE;
        req = TC_CS_IN;
    } else if (Word(Op, "in", &Op)) {
        rt = USB_RT_IN | USB_RT_VENDOR | USB_RT_DEVICE;
        req = TC_CS_IN;
    } else if (Word(Op, "out", &Op)) {
        rt = USB_RT_OUT | USB_RT_VENDOR | USB_RT_DEVICE;
        req = TC_CS_OUT;
    } else if (Word(Op, "install", &Op)) {
        rt = USB_RT_IN | USB_RT_VENDOR | USB_RT_DEVICE;
        req = TC_CS_INSTALL;
    } else if (Word(Op, "outstall", &Op)) {
        rt = USB_RT_OUT | USB_RT_VENDOR | USB_RT_DEVICE;
        req = TC_CS_OUTSTALL;
    } else if (Word(Op, "cfg", &Op)) {
        rt = USB_RT_IN | USB_RT_STD | USB_RT_DEVICE;
        req = USB_REQ_GET_DESCRIPTOR;
        Seed = USB_DT_CONFIG << 8;
        Arg = 0;
    } else {
        HarnessPrintf("TCLASS ctllong dev %u unknown op\n", Index);
        return;
    }
    in = (rt & USB_RT_IN) != 0;
    if (in) {
        for (i = 0; i < Len + TC_CS_GUARD; i++) {
            TcBigBuf[i] = TcCsFill(i, Seed);
        }
    } else {
        for (i = 0; i < Len; i++) {
            TcBigBuf[i] = TcCsByte(i, Seed);
        }
        UsbMemSet(TcBigBuf + Len, 0xEE, TC_CS_GUARD);
    }
    if (ctl) {
        /* RdcuDevControl: its own data area; TcBigBuf receives a copy */
        RDCU_U8 setup[8];
        RDCU_U32 g = 0;
        setup[0] = rt;
        setup[1] = req;
        setup[2] = (RDCU_U8)(Seed & 0xFF);
        setup[3] = (RDCU_U8)((Seed >> 8) & 0xFF);
        setup[4] = (RDCU_U8)(Arg & 0xFF);
        setup[5] = (RDCU_U8)((Arg >> 8) & 0xFF);
        setup[6] = (RDCU_U8)(Len & 0xFF);
        setup[7] = (RDCU_U8)((Len >> 8) & 0xFF);
        submit = (int)RdcuDevControl(t->Dev, setup, Len, RDCU_CTL_POLICY_WITHDRAW, &g);
        got = g;
        r = submit;
        if (submit == RDCU_CTL_DONE) {
            got = RdcuDevControlData(t->Dev, TcBigBuf, Len);
        }
    } else {
        r = TcPipe0(t, rt, req, (USHORT)Seed, (USHORT)Arg, Len, 5000, &submit, &got);
    }
    if (in) {
        if (req == USB_REQ_GET_DESCRIPTOR) {
            hash = TcHash(TcBigBuf, got <= Len ? got : Len);
        } else {
            for (i = 0; i < got && i < Len; i++) {
                if (TcBigBuf[i] != TcCsByte(i, Seed)) {
                    bad++;
                }
            }
        }
        for (i = got; i < Len + TC_CS_GUARD; i++) {
            if (TcBigBuf[i] != TcCsFill(i, Seed)) {
                past++;
            }
        }
    } else {
        for (i = 0; i < Len; i++) {
            if (TcBigBuf[i] != TcCsByte(i, Seed)) {
                bad++;
            }
        }
        for (i = Len; i < Len + TC_CS_GUARD; i++) {
            if (TcBigBuf[i] != 0xEE) {
                past++;
            }
        }
    }
    HarnessPrintf("TCLASS ctllong dev %u op %02x%s len %u arg %u seed %u maxpacket %u submit %d status %d "
                  "actual %u bad %u past %u hash %08x\n", Index, req, ctl ? "c" : "", Len, Arg, Seed,
                  t->Info.Device[7], submit, r, got, bad, past, hash);
}

/* "tintout <dev> <len>": the device's first interrupt OUT endpoint opened,
   one transfer of len bytes of U2FHID INIT requests (tclass.c's), the pipe
   closed. */
static void TcIntOutRun(ULONG Index, ULONG Len)
{
    TC_DEV *t;
    RDCU_PIPE *pipe = RDCU_NULL;
    const UCHAR *d;
    const UCHAR *end;
    const UCHAR *ep = NULL;
    ULONG got = 0;
    ULONG i;
    int alt0 = 0;
    int r;

    if (Index >= TC_MAX || !TcDevs[Index].Used || TcDevs[Index].Info.Config == RDCU_NULL || Len == 0 ||
        Len > TC_BIG_MAX || !TcBigAlloc()) {
        HarnessPrintf("TCLASS intout dev %u no device, configuration or buffer\n", Index);
        return;
    }
    t = &TcDevs[Index];
    end = t->Info.Config + t->Info.ConfigLength;
    for (d = t->Info.Config; d != NULL; d = NextDesc(d, end)) {
        if (d[1] == USB_DT_INTERFACE) {
            alt0 = d[3] == 0;
        }
        if (alt0 && d[1] == USB_DT_ENDPOINT && d[0] >= 7 && !(d[2] & 0x80) && (d[3] & 3) == USB_EP_INTERRUPT) {
            ep = d;
            break;
        }
    }
    if (ep == NULL) {
        HarnessPrintf("TCLASS intout dev %u no interrupt OUT endpoint\n", Index);
        return;
    }
    r = TcOpen(t, ep, &pipe);
    if (r != RDCU_OK) {
        HarnessPrintf("TCLASS intout dev %u open %d\n", Index, r);
        return;
    }
    UsbMemSet(TcBigBuf, 0, Len);
    for (i = 0; i + 15 <= Len; i += 64) {
        UsbMemSet(TcBigBuf + i, 0xFF, 4);
        TcBigBuf[i + 4] = 0x86;
        TcBigBuf[i + 6] = 8;
        PUT32(TcBigBuf + i + 7, i);
    }
    r = TcXferMp(t, pipe, GET16(ep + 4) & 0x7FF, TcBigBuf, TcBigPhys, Len, 0, 5000, &got);
    HarnessPrintf("TCLASS intout dev %u ep %02x maxpacket %u send %d len %u\n", Index, ep[2],
                  (ULONG)(GET16(ep + 4) & 0x7FF), r, got);
    TcClose(&pipe);
}

/* ---- The periodic schedule as read from memory (tclass.c's tsched) ---- */

#define TC_SCHED_MAX    24

static void TcSchedFrame(USB_HC *Hc, ULONG Index, const char *Name, ULONG Frame)
{
    char line[400];
    int pos;
    ULONG n = 0;

    pos = UsbFormat(line, sizeof(line), "TCLASS sched hc %u %s frame %u", Index, Name, Frame);
    if (Hc->Type == HC_UHCI) {
        ULONG *fl = (ULONG *)(RdcuSvcIoIn32(Hc->IoBase + 0x08) & ~0xFFFUL);
        ULONG link = fl[Frame];
        while (!(link & 1) && n++ < TC_SCHED_MAX) {
            pos += UsbFormat(line + pos, (int)sizeof(line) - pos, " %c%08x", (link & 2) ? 'q' : 't', link & ~0xFUL);
            link = *(ULONG *)(link & ~0xFUL);
        }
    } else if (Hc->Type == HC_OHCI) {
        ULONG *hcca = (ULONG *)RdcuSvcRegRead32(Hc->Mmio, 0x18);
        ULONG p = hcca[Frame] & ~0xFUL;
        while (p != 0 && n++ < TC_SCHED_MAX) {
            pos += UsbFormat(line + pos, (int)sizeof(line) - pos, " e%08x", p);
            p = ((ULONG *)p)[3] & ~0xFUL;
        }
    } else if (Hc->Type == HC_EHCI) {
        UCHAR *op = Hc->Mmio + RdcuSvcRegRead8(Hc->Mmio, 0);
        ULONG *fl = (ULONG *)(RdcuSvcRegRead32(op, 0x14) & ~0xFFFUL);
        ULONG link = fl[Frame];
        while (!(link & 1) && n++ < TC_SCHED_MAX) {
            ULONG *e = (ULONG *)(link & ~0x1FUL);
            if (((link >> 1) & 3) == 1) {
                pos += UsbFormat(line + pos, (int)sizeof(line) - pos, " q%08x/%02x", (ULONG)e, e[2] & 0xFF);
            } else {
                pos += UsbFormat(line + pos, (int)sizeof(line) - pos, " i%08x", (ULONG)e);
            }
            link = e[0];
        }
    } else {
        return;
    }
    HarnessPrintf("%s%s\n", line, n > TC_SCHED_MAX ? " more" : " end");
}

static void TcSchedRun(void)
{
    ULONG i, f;
    int d, k;

    for (i = 0; i < CtHostCount; i++) {
        USB_HC *hc = (USB_HC *)(void *)CtHosts[i].Ctl;
        if (hc == NULL || !CtHosts[i].Started || !hc->Running || hc->Type == HC_XHCI) {
            continue;
        }
        for (f = 0; f < 32; f++) {
            TcSchedFrame(hc, i, CtHosts[i].Name, f);
        }
    }
    for (d = 0; d < TC_MAX; d++) {
        TC_DEV *t = &TcDevs[d];
        if (!t->Used) {
            continue;
        }
        for (k = 0; k < t->HidCount; k++) {
            TC_HID *h = &t->Hid[k];
            USB_PIPE *p = (USB_PIPE *)(void *)h->Pipe;
            if (h->Open && p != NULL && p->HcPriv != NULL) {
                HarnessPrintf("TCLASS sched pipe dev %u hc %u speed %u ep %02x interval %u desc %08x\n",
                              (ULONG)d, HostIndex(t), SeamSpeed(t->Info.Speed), p->Endpoint | 0x80, p->Interval,
                              (ULONG)*(ULONG **)p->HcPriv);
            }
        }
    }
    HarnessPrintf("TCLASS sched done\n");
}

/* ---- Registration, the accounting and the commands ---------------------- */

void TcInit(void)
{
    HarnessPrintf("TCLASS on the contract: presented devices, no class table\n");
}

static int Word(const char *s, const char *w, const char **Rest)
{
    while (*w) {
        if (*s++ != *w++) {
            return 0;
        }
    }
    if (*s != ' ' && *s != 0) {
        return 0;
    }
    *Rest = s;
    return 1;
}

static ULONG Num(const char **p)
{
    const char *s = *p;
    ULONG v = 0;

    while (*s == ' ') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (ULONG)(*s - '0');
        s++;
    }
    *p = s;
    return v;
}

/* devices: the slots in use of every controller, hubs included, as
   tclass.c counts UsbDevs; tracked: the test class's records; stale: a
   record whose device is gone from its slot. */
static void TcAccount(void)
{
    ULONG inUse = 0;
    ULONG stale = 0;
    ULONG tracked = 0;
    ULONG i;
    int d;

    for (i = 0; i < CtHostCount; i++) {
        USB_HC *hc = (USB_HC *)(void *)CtHosts[i].Ctl;
        if (hc == NULL) {
            continue;
        }
        for (d = 0; d < USB_MAX_DEVICES; d++) {
            if (hc->Devs[d].InUse) {
                inUse++;
            }
        }
    }
    for (d = 0; d < TC_MAX; d++) {
        if (TcDevs[d].Used) {
            USB_DEV *dv = (USB_DEV *)(void *)TcDevs[d].Dev;
            tracked++;
            if (!dv->InUse || dv->Gone) {
                stale++;
            }
        }
    }
    HarnessPrintf("TCLASS acct arrivals %u detaches %u devices %u tracked %u stale %u "
                  "opened %u closed %u open %u ctlok %u ctlfail %u reports %u\n",
                  TcArrivals, TcDetaches, inUse, tracked, stale, TcPipesOpened, TcPipesClosed,
                  TcPipesOpened - TcPipesClosed, TcCtlOk, TcCtlFailed, TcReports);
}

int TcCommand(const char *Line)
{
    const char *p;

    if (Word(Line, "tbot", &p)) {
        ULONG index = Num(&p);
        ULONG lba = Num(&p);
        ULONG seed = Num(&p);
        TcBotRun(index, lba, seed);
        return 1;
    }
    if (Word(Line, "tbig", &p)) {
        ULONG index = Num(&p);
        ULONG lba = Num(&p);
        ULONG blocks = Num(&p);
        ULONG seed = Num(&p);
        TcBigRun(index, lba, blocks, seed);
        return 1;
    }
    if (Word(Line, "tcancel", &p)) {
        ULONG index = Num(&p);
        ULONG lba = Num(&p);
        ULONG blocks = Num(&p);
        ULONG wait = Num(&p);
        TcCancelRun(index, lba, blocks, wait);
        return 1;
    }
    if (Word(Line, "tover", &p)) {
        ULONG index = Num(&p);
        ULONG lba = Num(&p);
        TcOverRun(index, lba);
        return 1;
    }
    if (Word(Line, "tctlout", &p)) {
        ULONG index = Num(&p);
        ULONG len = Num(&p);
        TcCtlOutRun(index, len);
        return 1;
    }
    if (Word(Line, "tintout", &p)) {
        ULONG index = Num(&p);
        ULONG len = Num(&p);
        TcIntOutRun(index, len);
        return 1;
    }
    if (Word(Line, "tctl", &p)) {
        ULONG index = Num(&p);
        if (index < TC_MAX && TcDevs[index].Used) {
            TcControl(&TcDevs[index]);
        } else {
            HarnessPrintf("TCLASS ctl dev %u no device\n", index);
        }
        return 1;
    }
    if (Word(Line, "tctllong", &p)) {
        ULONG index = Num(&p);
        const char *op;
        ULONG len;
        ULONG arg;
        ULONG seed;
        while (*p == ' ') {
            p++;
        }
        op = p;
        while (*p != ' ' && *p != 0) {
            p++;
        }
        len = Num(&p);
        arg = Num(&p);
        seed = Num(&p);
        TcCtlLongRun(index, op, len, arg, seed);
        return 1;
    }
    if (Word(Line, "thuge", &p) || Word(Line, "tuas", &p)) {
        HarnessPrintf("TCLASS not in the contract images: the interim xHCI core's\n");
        return 1;
    }
    if (Word(Line, "tsched", &p)) {
        TcSchedRun();
        return 1;
    }
    if (Word(Line, "tacct", &p)) {
        TcAccount();
        return 1;
    }
    return 0;
}
