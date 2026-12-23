/*
 * test_ct_hub.c - the hub class's multiple-TT selection and its Clear TT
 * Buffer service, with the shared layer's hold, on the fake host of the
 * contract (src/common's contract build over the model core of
 * ct_model.h, whose hub answers its requests): the interim seam's cases of
 * test_hubmtt.c, test_ttclear.c and test_twohc.c that test_ctlcommon.c,
 * test_ctdev.c and the cores' contract suites do not cover (design record
 * 0056, section 13.4; release 2's task 2.3-2;
 * docs/testing/seam-cases-common.md).
 *
 * The test includes src/common/usbhub.c, as the seam's test_sleep.c did,
 * to read a hub's state (HUB, its Clear TT Buffer entries); the rest of
 * the shared layer is linked as it is. Every device is enumerated through
 * the work entry's pass (UsbCtlWork): the hub on root port 1 by the port
 * poll and the hub class (HubAttach), its children by the hub's service.
 * The model's core stands in for the EHCI core where that core reports a
 * Clear TT Buffer (a split's error that is not a stall, the cancel of a
 * split in flight; record 0023, section 2): the cases of which errors the
 * EHCI core reports are the EHCI core's, not this suite's.
 *
 * The multiple-TT cases (record 0046, section 10): a high speed hub of
 * protocol 2 and its configuration as each case gives it, with
 * RdcUsbHubMultiTt as each case sets it. The Clear TT Buffer cases
 * (record 0023, section 7; record 0046, section 10): a high speed hub of
 * four ports, single TT, on root port 1; on its port 3 a full speed device
 * with a bulk IN endpoint 2, a bulk OUT endpoint 1 and an interrupt IN
 * endpoint 3; on its port 2 a high speed device with a bulk IN endpoint 2.
 * And two controllers, each with a hub of its own at the same index
 * (design record 0056, step 3c).
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "usbnt.h"
#include "fakehost.h"

#include "../../src/common/usbhub.c"

static int Fails;
static int Checks;
static const char *Case = "";

/* each check names its case whole in brackets, so that an altered copy's
   judge reads the whole name (tests/test-common-seam-mutations.py) */
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

#include "ct_model.h"

/* ---- The hub's configurations (USB 2.0, section 11.23.1) -------------- */

#define IF(n, alt, proto)   9, USB_DT_INTERFACE, (n), (alt), 1, USB_CLASS_HUB, 0, (proto), 0
#define EPI(ep, mps)        7, USB_DT_ENDPOINT, (ep), USB_EP_INTERRUPT, (mps), 0, 12

/* setting 0 of protocol 1, its status endpoint 81h of 1 byte; setting 1
   of protocol 2, 82h of 2 bytes: the endpoint tells the settings apart */
static const UCHAR CfgMtt[] = { IF(0, 0, 1), EPI(0x81, 1), IF(0, 1, 2), EPI(0x82, 2) };
static const UCHAR CfgOne[] = { IF(0, 0, 0), EPI(0x81, 1) };
static const UCHAR CfgP1[] = { IF(0, 0, 1), EPI(0x81, 1), IF(0, 1, 1), EPI(0x82, 2) };
static const UCHAR CfgOther[] = { IF(0, 0, 1), EPI(0x81, 1), IF(1, 1, 2), EPI(0x82, 2) };
static const UCHAR CfgNoInt[] = { IF(0, 0, 1), EPI(0x81, 1), IF(0, 1, 2),
                                  7, USB_DT_ENDPOINT, 0x82, USB_EP_BULK, 2, 0, 0 };
static const UCHAR CfgEp2[] = { IF(0, 0, 1), EPI(0x81, 1), IF(0, 1, 2), 2, USB_DT_ENDPOINT };
static const UCHAR CfgEp6[] = { IF(0, 0, 1), EPI(0x81, 1), IF(0, 1, 2), 6, USB_DT_ENDPOINT, 0x82, USB_EP_INTERRUPT, 2, 0 };
static const UCHAR CfgIf8[] = { IF(0, 0, 1), EPI(0x81, 1), 8, USB_DT_INTERFACE, 0, 1, 1, USB_CLASS_HUB, 0, 2,
                                EPI(0x82, 2) };

static CM *M;
static USB_HC *Hc;
static USB_DEV *Hub, *Fs, *Hs;
static USB_PIPE BulkIn, BulkOut, IntIn, HsIn;
static USB_XFER Xa, Xb;
static UCHAR Data[4][64];
static ULONG Completed;
static int Rearm;
static int RearmStatus;

static void Done(USB_XFER *x)
{
    Completed++;
    if (Rearm && x == &Xa) {
        Rearm = 0;
        RearmStatus = UsbSubmit(&Xb);
    }
}

/* the position of the first setup to the hub matching type and request
   (and, when value is not -1, wValue) from 0 on; -1 none */
static int SeenAt(UCHAR type, UCHAR req, int value)
{
    int i;

    for (i = 0; i < CmNSeen; i++) {
        const UCHAR *s = CmSeenAt[i].Setup;
        if (CmSeenAt[i].Dev == Hub && s[0] == type && s[1] == req &&
            (value < 0 || (s[2] | (s[3] << 8)) == value)) {
            return i;
        }
    }
    return -1;
}

/* the controller started, its hub configured as given, with
   RdcUsbHubMultiTt setting (state given) and the hub's bDeviceProtocol
   proto at speed, attached on root port 1 by a work pass */
static int HubUp(const char *name, const UCHAR *cfg, int len, UCHAR proto, RDCU_U32 setting, RDCU_U32 state,
                 UCHAR speed)
{
    Case = name;
    CmFresh();
    M = &Cm[0];
    Hub = Fs = Hs = NULL;
    Hc = CmNew(0, HC_EHCI);
    if (Hc == NULL) {
        return 0;
    }
    M->HubRoot = 1;
    M->HubProto = proto;
    CmHubCfgSet(cfg, len);
    M->Settings[RDCU_SET_HUB_MULTI_TT].Value = setting;
    M->Settings[RDCU_SET_HUB_MULTI_TT].State = state;
    CHECK(CmStartIt(M) == USB_OK, "started");
    Hub = CmAttach(M, 1, speed);
    CHECK(Hub != NULL, "the device on root port 1 enumerated");
    return Hub != NULL;
}

static void Down(void)
{
    if (BulkIn.Opened) UsbClosePipe(&BulkIn);
    if (BulkOut.Opened) UsbClosePipe(&BulkOut);
    if (IntIn.Opened) UsbClosePipe(&IntIn);
    if (HsIn.Opened) UsbClosePipe(&HsIn);
    CmFinish(M);
    if (Cm[1].Hc != NULL) {
        CmFinish(&Cm[1]);
    }
    CHECK(FhMemLive == 0, "every block of plain memory given back");
    NoViolation();
}

/* ---- The multiple-TT setting (test_hubmtt.c) -------------------------- */

static void CheckSingle(UCHAR ep, USHORT mps)
{
    CHECK(Hub->IsHub && Hub->Hub != NULL && Hc->Hubs[Hub->Index] == Hub->Hub, "a hub, published");
    CHECK(Hub->HubMtt == 0, "single TT");
    CHECK(M->IntDev == Hub && M->IntEp == ep && M->IntMps == mps, "its status pipe on the endpoint given");
    CHECK(M->PortPowers == 4, "four ports powered");
}

static void Selected(void)
{
    int hubDesc, setIf, power;

    if (!HubUp("a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1", CfgMtt, sizeof(CfgMtt), 2, 1,
               RDCU_SET_FOUND, USB_SPEED_HIGH)) {
        Down();
        return;
    }
    hubDesc = SeenAt(0xA0, USB_REQ_GET_DESCRIPTOR, USB_DT_HUB << 8);
    setIf = SeenAt(0x01, USB_REQ_SET_INTERFACE, -1);
    power = SeenAt(0x23, USB_REQ_SET_FEATURE, 8);
    CHECK(M->SetIfs == 1 && setIf >= 0, "one SET_INTERFACE");
    if (setIf >= 0) {
        const UCHAR *s = CmSeenAt[setIf].Setup;
        CHECK(s[2] == 1 && s[3] == 0 && s[4] == 0 && s[5] == 0 && s[6] == 0 && s[7] == 0,
              "interface 0, setting 1, no data");
    }
    CHECK(hubDesc >= 0 && hubDesc < setIf, "after the hub descriptor");
    CHECK(power > setIf, "before the first PORT_POWER");
    CHECK(M->SetIfMtt == 0 && !M->SetIfPublished && !M->SetIfPipe && M->SetIfPowers == 0,
          "sent with HubMtt 0, the hub not published, no status pipe open and no port powered");
    CHECK(Hub->HubMtt == 1, "HubMtt 1 after");
    CHECK(M->IntDev == Hub && M->IntEp == 0x82 && M->IntMps == 2, "the status pipe on 82h, setting 1's");
    CHECK(M->PortPowers == 4, "four ports powered");
    CHECK(CmLogCount("hub with 4 ports, a TT per port") == 1, "the log line with its suffix");
    Down();
}

static void Protocol1(const char *name, const UCHAR *cfg, int len)
{
    if (!HubUp(name, cfg, len, 1, 1, RDCU_SET_FOUND, USB_SPEED_HIGH)) {
        Down();
        return;
    }
    CHECK(M->SetIfs == 0, "no request");
    CHECK(CmLogCount("has no setting for them") == 0, "the setting not read");
    CheckSingle(0x81, 1);
    CHECK(CmLogCount("hub with 4 ports\n") == 1 && CmLogCount("a TT per port") == 0, "the log line as before");
    Down();
}

static void NoSetting(void)
{
    static const struct {
        const char *Name;
        const UCHAR *Cfg;
        int Len;
    } c[] = {
        { "protocol 2, no setting 1", CfgOne, sizeof(CfgOne) },
        { "protocol 2, setting 1 of protocol 1", CfgP1, sizeof(CfgP1) },
        { "protocol 2, setting 1 on another interface", CfgOther, sizeof(CfgOther) },
        { "protocol 2, setting 1 with no interrupt IN endpoint", CfgNoInt, sizeof(CfgNoInt) },
        { "protocol 2, setting 1's endpoint of bLength 2 as the last bytes", CfgEp2, sizeof(CfgEp2) },
        { "protocol 2, setting 1's endpoint of bLength 6", CfgEp6, sizeof(CfgEp6) },
        { "protocol 2, setting 1's interface descriptor of bLength 8", CfgIf8, sizeof(CfgIf8) }
    };
    int i;

    for (i = 0; i < (int)(sizeof(c) / sizeof(c[0])); i++) {
        if (!HubUp(c[i].Name, c[i].Cfg, c[i].Len, 2, 1, RDCU_SET_FOUND, USB_SPEED_HIGH)) {
            Down();
            continue;
        }
        CHECK(M->SetIfs == 0, "no request");
        CheckSingle(0x81, 1);
        CHECK(CmLogCount("hub reports multiple TTs but has no setting for them; single TT") == 1, "logged once");
        Down();
    }
}

/* SET_INTERFACE answered a1 for setting 1 and a0 for setting 0 */
static void SetIfCase(const char *name, int a1, int a0)
{
    int s1, s0, power;

    Case = name;
    CmFresh();
    M = &Cm[0];
    Hc = CmNew(0, HC_EHCI);
    if (Hc == NULL) {
        Down();
        return;
    }
    M->HubRoot = 1;
    M->HubProto = 2;
    M->SetIf[1] = a1;
    M->SetIf[0] = a0;
    CmHubCfgSet(CfgMtt, sizeof(CfgMtt));
    M->Settings[RDCU_SET_HUB_MULTI_TT].Value = 1;
    CHECK(CmStartIt(M) == USB_OK, "started");
    Hub = CmAttach(M, 1, USB_SPEED_HIGH);
    CHECK(Hub != NULL, "the device on root port 1 enumerated");
    if (Hub == NULL) {
        Down();
        return;
    }
    s1 = SeenAt(0x01, USB_REQ_SET_INTERFACE, 1);
    s0 = SeenAt(0x01, USB_REQ_SET_INTERFACE, 0);
    power = SeenAt(0x23, USB_REQ_SET_FEATURE, 8);
    if (a1 == CM_STALL) {
        CHECK(M->SetIfs == 1 && s1 >= 0 && s0 < 0, "no second request");
        CheckSingle(0x81, 1);
        CHECK(CmLogCount("multiple TTs refused; single TT") == 1, "logged once");
    } else if (a0 == CM_OK) {
        CHECK(s1 >= 0 && s0 > s1, "both sent, setting 1 then setting 0");
        CHECK(power > s0, "before the ports are powered");
        CheckSingle(0x81, 1);
        CHECK(CmLogCount("multiple TTs refused; single TT") == 1, "logged once");
    } else {
        CHECK(s1 >= 0 && s0 > s1, "both sent");
        CHECK(!Hub->IsHub && Hub->Hub == NULL && Hc->Hubs[Hub->Index] == NULL, "the attach failed: the hub freed, not published");
        CHECK(M->IntDev != Hub, "no status pipe");
        CHECK(M->PortPowers == 0 && power < 0, "no port powered");
        CHECK(CmLogCount("hub setting failed") == 1, "logged");
    }
    Down();
}

static void SettingOff(void)
{
    static const struct {
        const char *Name;
        RDCU_U32 Value, State;
    } c[] = {
        { "a hub of protocol 2, RdcUsbHubMultiTt 0", 0, RDCU_SET_FOUND },
        { "a hub of protocol 2, RdcUsbHubMultiTt not set", 0, RDCU_SET_ABSENT },
        { "a hub of protocol 2, RdcUsbHubMultiTt 2", 2, RDCU_SET_FOUND }
    };
    int i;

    for (i = 0; i < 3; i++) {
        if (!HubUp(c[i].Name, CfgMtt, sizeof(CfgMtt), 2, c[i].Value, c[i].State, USB_SPEED_HIGH)) {
            Down();
            continue;
        }
        CHECK(M->SetIfs == 0, "no request");
        CheckSingle(0x81, 1);
        CHECK(CmLogCount("TT") == 0, "nothing logged of the TTs");
        Down();
    }
}

/* a hub at full speed: the setting is a high speed hub's; on a root port
   here, where the seam's case put it behind a high speed hub's TT, the
   rule reading the hub's own speed alone */
static void FullSpeed(UCHAR proto)
{
    if (!HubUp(proto == 0 ? "a hub at full speed of protocol 0" : "a hub at full speed reporting protocol 2",
               CfgMtt, sizeof(CfgMtt), proto, 1, RDCU_SET_FOUND, USB_SPEED_FULL)) {
        Down();
        return;
    }
    CHECK(Hub->Speed == USB_SPEED_FULL, "at full speed");
    CHECK(M->SetIfs == 0 && CmLogCount("has no setting") == 0, "no request, the setting not read");
    CheckSingle(0x81, 1);
    Down();
}

/* ---- Clear TT Buffer (test_ttclear.c) --------------------------------- */

/* the bus of the Clear TT Buffer cases; mtt: the hub's HubMtt after its
   attach, as a hub whose setting 1 was selected */
static int Bus(const char *name, int mtt)
{
    Case = name;
    CmFresh();
    M = &Cm[0];
    Hub = Fs = Hs = NULL;
    memset(&BulkIn, 0, sizeof(BulkIn));
    memset(&BulkOut, 0, sizeof(BulkOut));
    memset(&IntIn, 0, sizeof(IntIn));
    memset(&HsIn, 0, sizeof(HsIn));
    Hc = CmNew(0, HC_EHCI);
    if (Hc == NULL) {
        return 0;
    }
    M->HubRoot = 1;
    M->HubProto = 1;
    CmHubCfgSet(CfgOne, sizeof(CfgOne));
    M->HubPort[2].Present = 1;
    M->HubPort[2].Speed = USB_SPEED_HIGH;
    M->HubPort[3].Present = 1;
    M->HubPort[3].Speed = USB_SPEED_FULL;
    CHECK(CmStartIt(M) == USB_OK, "started");
    Hub = CmAttach(M, 1, USB_SPEED_HIGH);
    if (Hub != NULL) {
        Fs = CmChild(Hub, 3);
        Hs = CmChild(Hub, 2);
    }
    CHECK(Hub != NULL && Hub->IsHub && Hub->Speed == USB_SPEED_HIGH, "a high speed hub on root port 1");
    CHECK(Fs != NULL && Fs->Speed == USB_SPEED_FULL && Fs->TtHub == Hub && Fs->TtPort == 3,
          "a full speed device on its port 3, behind its TT");
    CHECK(Hs != NULL && Hs->Speed == USB_SPEED_HIGH && Hs->TtHub == NULL, "a high speed device on its port 2");
    if (Hub == NULL || Fs == NULL || Hs == NULL) {
        return 0;
    }
    Hub->HubMtt = (UCHAR)mtt;
    CHECK(CmOpen(&BulkIn, Fs, 2, 1, USB_EP_BULK, 64) == USB_OK, "bulk IN 2 opened");
    CHECK(CmOpen(&BulkOut, Fs, 1, 0, USB_EP_BULK, 64) == USB_OK, "bulk OUT 1 opened");
    CHECK(CmOpen(&IntIn, Fs, 3, 1, USB_EP_INTERRUPT, 8) == USB_OK, "interrupt IN 3 opened");
    CHECK(CmOpen(&HsIn, Hs, 2, 1, USB_EP_BULK, 512) == USB_OK, "the high speed bulk IN opened");
    CmNSeen = 0;
    CmNLog = 0;
    M->Host.Wakes = 0;
    Completed = 0;
    Rearm = 0;
    return 1;
}

static void Prepare(USB_XFER *x, USB_PIPE *p, UCHAR *buf)
{
    CmPrep(x, p, buf, Done);
}

/* held and not the core's: on its pipe's held list, deferred, never given */
static int Deferred(USB_PIPE *p, USB_XFER *x, int submits)
{
    return x->Busy && p->HeldHead == x && (p->TtHold & USB_TT_DEFERRED) && !CmInFlight(x) && M->Submits == submits;
}

static void Send(void)
{
    FhSetContext(FH_CTX_WORK);
    UsbTtClearSend(Hc, NULL);
}

static void BulkInError(void)
{
    int from, submits, wakes;

    if (!Bus("a split bulk IN ended by a transaction error, its callback submitting again", 0)) {
        Down();
        return;
    }
    Prepare(&Xa, &BulkIn, Data[0]);
    Prepare(&Xb, &BulkIn, Data[1]);
    Rearm = 1;
    RearmStatus = -100;
    CHECK(UsbSubmit(&Xa) == USB_OK && CmInFlight(&Xa), "submitted");
    submits = M->Submits;
    wakes = M->Host.Wakes;
    CmEnd(&Xa, USB_ERR_IO, 1);
    CmDeferred(M);
    CHECK(Completed == 1 && Xa.Status == USB_ERR_IO, "ended with USB_ERR_IO");
    CHECK(BulkIn.TtHold & USB_TT_HELD, "the pipe held");
    CHECK(M->Host.Wakes == wakes + 1, "the worker woken after the poll");
    CHECK(CmClears(0, Hub) == 0, "nothing sent from the poll");
    CHECK(RearmStatus == USB_OK, "the callback's transfer accepted");
    CHECK(Deferred(&BulkIn, &Xb, submits), "deferred, not given to the core");
    CmDeferred(M);
    CHECK(Deferred(&BulkIn, &Xb, submits), "still not, after another deferred run");
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 1, "the worker sends one request");
    CmCheckClear(CmClearAt(from, Hub, 0), 2, Fs->Address, 2, 1, 1);
    CHECK(BulkIn.TtHold == 0, "the hold released");
    CHECK(Xb.Busy && CmInFlight(&Xb) && BulkIn.HeldHead == NULL && BulkIn.Cur == &Xb, "the deferred transfer given to the core");
    if (!CmInFlight(&Xb)) {
        Down();
        return;
    }
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 0, "no second request");
    CmEnd(&Xb, USB_OK, 0);
    CmDeferred(M);
    CHECK(!Xb.Busy && Xb.Status == USB_OK && Completed == 2, "it completes");
    CHECK(CmLogCount("clear TT buffer") == 0, "nothing logged");
    Down();
}

static void BulkOutBabble(void)
{
    int from, submits;

    if (!Bus("a split bulk OUT ended by babble", 0)) {
        Down();
        return;
    }
    Prepare(&Xa, &BulkOut, Data[0]);
    CHECK(UsbSubmit(&Xa) == USB_OK, "submitted");
    CmEnd(&Xa, USB_ERR_BABBLE, 1);
    CmDeferred(M);
    CHECK(Xa.Status == USB_ERR_BABBLE, "ended with USB_ERR_BABBLE");
    CHECK(BulkOut.TtHold == USB_TT_HELD, "the pipe held, nothing deferred");
    submits = M->Submits;
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 1, "one request");
    CmCheckClear(CmClearAt(from, Hub, 0), 1, Fs->Address, 2, 0, 1);
    CHECK(BulkOut.TtHold == 0 && M->Submits == submits + 1, "released; nothing given to the core but the request");
    Down();
}

static void ControlError(void)
{
    UCHAR buf[18];
    int from, i, first = -1, retry = -1;

    if (!Bus("a split control transfer ended by a transaction error, then retried", 0)) {
        Down();
        return;
    }
    M->DevAnswer = CM_XACT;
    CHECK(UsbGetDescriptor(Fs, USB_DT_DEVICE, 0, 0, buf, 18, NULL) == USB_ERR_IO, "USB_ERR_IO");
    CHECK(Fs->Ep0.TtHold == USB_TT_HELD, "endpoint 0 held");
    CHECK(CmClears(0, Hub) == 0, "nothing sent yet");
    M->DevAnswer = CM_OK;
    from = CmNSeen;
    CHECK(UsbGetDescriptor(Fs, USB_DT_DEVICE, 0, 0, buf, 18, NULL) == USB_OK, "the retry succeeds");
    CHECK(CmClears(from, Hub) == 2, "two requests");
    CmCheckClear(CmClearAt(from, Hub, 0), 0, Fs->Address, 0, 0, 1);
    CmCheckClear(CmClearAt(from, Hub, 1), 0, Fs->Address, 0, 1, 1);
    for (i = from; i < CmNSeen; i++) {
        if (CmSeenAt[i].Dev == Hub && CmSeenAt[i].Setup[1] == 8 && first < 0) {
            first = i;
        }
        if (CmSeenAt[i].Dev == Fs && retry < 0) {
            retry = i;
        }
    }
    CHECK(first >= 0 && retry > first + 1, "both sent before the retry reached the device");
    CHECK(Fs->Ep0.TtHold == 0, "the hold released");
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 0, "the worker sends none after");
    Down();
}

static void CancelActive(void)
{
    int from, wakes;

    if (!Bus("a cancel of an active split", 0)) {
        Down();
        return;
    }
    Prepare(&Xa, &BulkIn, Data[0]);
    CHECK(UsbSubmit(&Xa) == USB_OK && CmInFlight(&Xa), "submitted, left active");
    wakes = M->Host.Wakes;
    FhSetContext(FH_CTX_WORK);
    UsbCancelPipe(&BulkIn);
    CmDeferred(M);
    CHECK(M->Cancels == 1 && !CmInFlight(&Xa), "the core's cancel asked");
    CHECK(!Xa.Busy && Xa.Status == USB_ERR_ABORTED && Completed == 1, "aborted");
    CHECK(BulkIn.TtHold == USB_TT_HELD, "held");
    CHECK(M->Host.Wakes > wakes, "the worker woken");
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 1, "one request");
    CmCheckClear(CmClearAt(from, Hub, 0), 2, Fs->Address, 2, 1, 1);
    CHECK(BulkIn.TtHold == 0, "released");
    Down();
}

static void CancelDeferred(void)
{
    int from, cancels, submits;

    if (!Bus("a cancel of a deferred transfer", 0)) {
        Down();
        return;
    }
    Prepare(&Xa, &BulkIn, Data[0]);
    Prepare(&Xb, &BulkIn, Data[1]);
    CHECK(UsbSubmit(&Xa) == USB_OK, "submitted");
    CmEnd(&Xa, USB_ERR_IO, 1);
    CmDeferred(M);
    submits = M->Submits;
    CHECK(UsbSubmit(&Xb) == USB_OK && Deferred(&BulkIn, &Xb, submits), "the next deferred");
    cancels = M->Cancels;
    FhSetContext(FH_CTX_WORK);
    UsbCancelPipe(&BulkIn);
    CmDeferred(M);
    CHECK(!Xb.Busy && Xb.Status == USB_ERR_ABORTED && BulkIn.Cur == NULL && BulkIn.HeldHead == NULL, "ended as aborted");
    CHECK(M->Cancels == cancels && M->Submits == submits, "the core's cancel not called, nothing given to it");
    CHECK(BulkIn.TtHold == USB_TT_HELD, "still held, nothing deferred");
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 1 && BulkIn.TtHold == 0, "sent, released");
    CHECK(M->Submits == submits + 1 && BulkIn.Cur == NULL, "nothing given to the core but the request");
    Down();
}

static void HubFails(int ans)
{
    int from, submits;

    if (!Bus(ans == CM_STALL ? "the hub stalls the request" : "the hub does not answer the request", 0)) {
        Down();
        return;
    }
    Prepare(&Xa, &BulkIn, Data[0]);
    Prepare(&Xb, &BulkIn, Data[1]);
    CHECK(UsbSubmit(&Xa) == USB_OK, "submitted");
    CmEnd(&Xa, USB_ERR_IO, 1);
    CmDeferred(M);
    submits = M->Submits;
    CHECK(UsbSubmit(&Xb) == USB_OK && Deferred(&BulkIn, &Xb, submits), "the next deferred");
    M->TtAnswer = ans;
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 1, "the request tried once");
    CHECK(CmLogCount("clear TT buffer of address") == 1 && CmLogCount("endpoint 2 failed") == 1, "logged once");
    CHECK(CmLogCount(ans == CM_STALL ? "failed (-1)" : "failed (-3)") == 1, "with its status");
    CHECK(BulkIn.TtHold == 0, "the hold released");
    CHECK(Xb.Busy && CmInFlight(&Xb) && BulkIn.Cur == &Xb, "the deferred transfer given to the core");
    M->TtAnswer = CM_OK;
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 0, "not retried");
    Down();
}

static void ControlBothFail(void)
{
    UCHAR buf[18];

    if (!Bus("a control endpoint's two requests both stalled", 0)) {
        Down();
        return;
    }
    M->DevAnswer = CM_XACT;
    CHECK(UsbGetDescriptor(Fs, USB_DT_DEVICE, 0, 0, buf, 18, NULL) == USB_ERR_IO, "USB_ERR_IO");
    M->DevAnswer = CM_OK;
    M->TtAnswer = CM_STALL;
    Send();
    CHECK(CmClears(0, Hub) == 2, "both tried");
    CHECK(CmLogCount("endpoint 0 failed") == 1, "logged once");
    CHECK(Fs->Ep0.TtHold == 0, "released");
    Down();
}

static void Report(USB_PIPE *p)
{
    OS_IRQL t;

    FhSetContext(FH_CTX_DEFERRED);
    t = HsLock(Hc);
    UsbTtClearReport(p);
    HsUnlock(Hc, t);
    FhSetContext(FH_CTX_WORK);
}

static BOOLEAN Take(void)
{
    BOOLEAN r;
    OS_IRQL t;

    FhSetContext(FH_CTX_DEFERRED);
    t = HsLock(Hc);
    r = UsbTtClearTake(Hc);
    HsUnlock(Hc, t);
    FhSetContext(FH_CTX_WORK);
    return r;
}

static void Merge(void)
{
    if (!Bus("a report merged with one queued", 0)) {
        Down();
        return;
    }
    Report(&BulkIn);
    Report(&BulkIn);
    Report(&BulkOut);
    CHECK(Take() && !Take(), "taken once");
    Send();
    CHECK(CmClears(0, Hub) == 2, "one request for each endpoint");
    CmCheckClear(CmClearAt(0, Hub, 0), 2, Fs->Address, 2, 1, 1);
    CmCheckClear(CmClearAt(0, Hub, 1), 1, Fs->Address, 2, 0, 1);
    CHECK(BulkIn.TtHold == 0 && BulkOut.TtHold == 0, "both released");
    Down();
}

/* the full speed device released from the hub's port 3, its pipes
   closed first; the hub's port then reads empty */
static void Release(void)
{
    if (BulkIn.Opened) UsbClosePipe(&BulkIn);
    if (BulkOut.Opened) UsbClosePipe(&BulkOut);
    if (IntIn.Opened) UsbClosePipe(&IntIn);
    M->HubPort[3].Present = 0;
    HubDropChild(Fs);
}

static int AddrTaken(UCHAR a)
{
    return (Hc->AddrMap[a >> 3] & (1 << (a & 7))) != 0;
}

static void Released(int mtt)
{
    UCHAR a;
    int from;

    if (!Bus(mtt ? "a device released from port 3 with a request queued, a translator per port"
                 : "a device released with a request queued", mtt)) {
        Down();
        return;
    }
    a = Fs->Address;
    Prepare(&Xa, &BulkIn, Data[0]);
    CHECK(UsbSubmit(&Xa) == USB_OK, "submitted, left active");
    UsbClosePipe(&BulkIn);
    CmDeferred(M);
    CHECK(Xa.Status == USB_ERR_ABORTED, "aborted by the close");
    CHECK(BulkIn.TtHold == 0, "the closed pipe not held");
    Release();
    CHECK(!Fs->InUse, "released");
    CHECK(AddrTaken(a), "its address kept taken");
    from = CmNSeen;
    if (mtt) {
        CmWork(M);
        CHECK(CmClears(from, Hub) == 1, "the request sent by the work entry's pass");
    } else {
        Send();
        CHECK(CmClears(from, Hub) == 1, "the request sent for the gone device");
    }
    CmCheckClear(CmClearAt(from, Hub, 0), 2, a, 2, 1, (USHORT)(mtt ? 3 : 1));
    CHECK(!AddrTaken(a), "its address given back");
    CHECK(AddrTaken(Hub->Address) && AddrTaken(Hs->Address), "the others kept");
    Down();
}

static void ReleasedNothing(void)
{
    UCHAR a;

    if (!Bus("a device released with nothing queued", 0)) {
        Down();
        return;
    }
    a = Fs->Address;
    Release();
    CHECK(!AddrTaken(a), "its address given back at once");
    Down();
}

static void HubGone(void)
{
    int submits;

    if (!Bus("the hub detached with a request queued", 0)) {
        Down();
        return;
    }
    Prepare(&Xa, &BulkIn, Data[0]);
    Prepare(&Xb, &BulkIn, Data[1]);
    CHECK(UsbSubmit(&Xa) == USB_OK, "submitted");
    CmEnd(&Xa, USB_ERR_IO, 1);
    CmDeferred(M);
    submits = M->Submits;
    CHECK(UsbSubmit(&Xb) == USB_OK && Deferred(&BulkIn, &Xb, submits), "the next deferred");
    /* unplugged from its root port: the port poll alone, without the
       work pass's send before it, detaches it, its children first
       (UsbDevDetach, HubDetach) */
    M->Port[1] = PS_CHANGE;
    FhSetContext(FH_CTX_WORK);
    UsbPortPoll(Hc);
    CmDeferred(M);
    CHECK(Hc->RootDev[1] == NULL && !Hub->InUse && Hub->Hub == NULL && Hc->Hubs[Hub->Index] == NULL, "detached");
    CHECK(BulkIn.TtHold == 0, "the hold released");
    CHECK(BulkIn.HeldHead == NULL && !Xb.Busy && Xb.Status == USB_ERR_NODEV && !CmInFlight(&Xb) && M->Submits == submits,
          "the deferred transfer, its device gone with the hub, ended with USB_ERR_NODEV, never given to the core");
    Send();
    CHECK(CmClears(0, Hub) == 0, "nothing sent");
    Report(&BulkOut);
    CHECK(BulkOut.TtHold == 0, "a later report ignored");
    Down();
}

static void WorkFirst(void)
{
    int from;

    if (!Bus("the work entry's pass sends the requests first", 0)) {
        Down();
        return;
    }
    ((HUB *)Hub->Hub)->PollAll = 1;
    Report(&BulkIn);
    from = CmNSeen;
    CmWork(M);
    CHECK(CmClears(from, Hub) == 1, "one request");
    CHECK(CmNSeen > from + 1 && CmSeenAt[from].Dev == Hub && CmSeenAt[from].Setup[1] == 8,
          "before the hub's own requests");
    Down();
}

static void MultiTt(void)
{
    if (!Bus("a translator per port", 1)) {
        Down();
        return;
    }
    Report(&BulkIn);
    Send();
    CmCheckClear(CmClearAt(0, Hub, 0), 2, Fs->Address, 2, 1, 3);
    Down();
}

/* a device of the test's own in a free slot of the controller, full speed
   at addr behind the hub's TT on port; its endpoint 0 bare: what is read
   is the hub class's entries */
static USB_DEV *Behind(int slot, UCHAR addr, UCHAR port)
{
    USB_DEV *d = &Hc->Devs[slot];

    CHECK(!d->InUse, "a free slot");
    memset(d, 0, sizeof(*d));
    d->InUse = 1;
    d->Index = (UCHAR)slot;
    d->Hc = Hc;
    d->Address = addr;
    d->Speed = USB_SPEED_FULL;
    d->Parent = Hub;
    d->Port = port;
    d->Depth = 1;
    d->TtHub = Hub;
    d->TtPort = port;
    d->Ep0.Dev = d;
    d->Ep0.Type = USB_EP_CONTROL;
    return d;
}

static void Unmake(USB_DEV *d)
{
    memset(d, 0, sizeof(*d));
}

/* A device fails at address 0 on port 2 and is released with its request
   left (its endpoint 0 forgotten, as the release does); another comes to
   address 0 on port 4, then (a translator per port) one on port 2: the
   open's hold, as enumeration makes it (record 0046, sections 6.1 and 10) */
static void PortHold(int mtt)
{
    USB_DEV *gone, *other, *same;
    USHORT port = (USHORT)(mtt ? 2 : 1);

    if (!Bus(mtt ? "a request left for address 0 on port 2, a translator per port"
                 : "a request left for address 0 on port 2, a single translator", mtt)) {
        Down();
        return;
    }
    gone = Behind(40, 0, 2);
    Report(&gone->Ep0);
    CHECK(gone->Ep0.TtHold == USB_TT_HELD, "the first's endpoint 0 held");
    UsbTtClearForget(&gone->Ep0);
    Unmake(gone);
    other = Behind(41, 0, 4);
    UsbTtClearOpen(&other->Ep0);
    if (mtt) {
        CHECK(other->Ep0.TtHold == 0, "endpoint 0 at address 0 on port 4 not held");
        same = Behind(42, 0, 2);
        UsbTtClearOpen(&same->Ep0);
        CHECK(same->Ep0.TtHold == USB_TT_HELD, "endpoint 0 at address 0 on port 2 held");
    } else {
        same = other;
        CHECK(other->Ep0.TtHold == USB_TT_HELD, "endpoint 0 at address 0 on port 4 held: one translator");
    }
    Send();
    CHECK(CmClears(0, Hub) == 2, "the left request sent, both ways");
    CmCheckClear(CmClearAt(0, Hub, 0), 0, 0, 0, 0, port);
    CmCheckClear(CmClearAt(0, Hub, 1), 0, 0, 0, 1, port);
    CHECK(same->Ep0.TtHold == 0 && other->Ep0.TtHold == 0, "released");
    Unmake(other);
    Unmake(same);
    Down();
}

/* two reports for one address, endpoint, type and direction from ports 2
   and 4, the first's pipe forgotten between them */
static void PortMerge(int mtt)
{
    static USB_PIPE a, b;
    USB_DEV *da, *db;

    if (!Bus(mtt ? "reports from ports 2 and 4 not merged, a translator per port"
                 : "reports from ports 2 and 4 merged, a single translator", mtt)) {
        Down();
        return;
    }
    da = Behind(40, 7, 2);
    db = Behind(41, 7, 4);
    memset(&a, 0, sizeof(a));
    a.Dev = da;
    a.Endpoint = 2;
    a.Type = USB_EP_BULK;
    a.DirIn = 1;
    b = a;
    b.Dev = db;
    Report(&a);
    UsbTtClearForget(&a);
    Report(&b);
    CHECK(b.TtHold == USB_TT_HELD, "the second held");
    Send();
    if (mtt) {
        CHECK(CmClears(0, Hub) == 2, "a request for each port");
        CmCheckClear(CmClearAt(0, Hub, 0), 2, 7, 2, 1, 2);
        CmCheckClear(CmClearAt(0, Hub, 1), 2, 7, 2, 1, 4);
    } else {
        CHECK(CmClears(0, Hub) == 1, "one request");
        CmCheckClear(CmClearAt(0, Hub, 0), 2, 7, 2, 1, 1);
    }
    CHECK(b.TtHold == 0, "released");
    Unmake(da);
    Unmake(db);
    Down();
}

static void Full(void)
{
    static USB_PIPE p[9];
    int i, held = 0;

    if (!Bus("a full table", 0)) {
        Down();
        return;
    }
    for (i = 0; i < 9; i++) {
        memset(&p[i], 0, sizeof(p[i]));
        p[i].Dev = Fs;
        p[i].Endpoint = (UCHAR)(i + 1);
        p[i].Type = USB_EP_BULK;
        Report(&p[i]);
        held += p[i].TtHold != 0;
    }
    CHECK(held == 8 && p[8].TtHold == 0, "eight held, the ninth not");
    CHECK(CmLogCount("no room to clear a TT buffer of endpoint 9") == 1, "logged");
    Send();
    CHECK(CmClears(0, Hub) == 8, "eight requests");
    CmCheckClear(CmClearAt(0, Hub, 0), 1, Fs->Address, 2, 0, 1);
    CmCheckClear(CmClearAt(0, Hub, 7), 8, Fs->Address, 2, 0, 1);
    Down();
}

static void NoRequest(void)
{
    USB_PIPE iso;
    int wakes;

    if (!Bus("no request for a high speed device, an interrupt or isochronous pipe", 0)) {
        Down();
        return;
    }
    wakes = M->Host.Wakes;
    Prepare(&Xa, &HsIn, Data[0]);
    CHECK(UsbSubmit(&Xa) == USB_OK, "submitted");
    CmEnd(&Xa, USB_ERR_IO, 1);
    CmDeferred(M);
    CHECK(Xa.Status == USB_ERR_IO && HsIn.TtHold == 0, "a high speed device's error not held");
    Prepare(&Xa, &IntIn, Data[0]);
    Xa.Length = 8;
    CHECK(UsbSubmit(&Xa) == USB_OK && CmInFlight(&Xa), "an interrupt transfer submitted");
    UsbCancelPipe(&IntIn);
    CmDeferred(M);
    CHECK(Xa.Status == USB_ERR_ABORTED && IntIn.TtHold == 0, "an interrupt pipe's cancel not held");
    memset(&iso, 0, sizeof(iso));
    iso.Dev = Fs;
    iso.Type = USB_EP_ISOCH;
    Report(&iso);
    CHECK(iso.TtHold == 0, "an isochronous pipe not held");
    Send();
    CHECK(CmClears(0, Hub) == 0 && M->Host.Wakes == wakes, "no request, the worker not woken");
    Down();

    if (!Bus("no request for a controller marked removed", 0)) {
        Down();
        return;
    }
    Prepare(&Xa, &BulkIn, Data[0]);
    CHECK(UsbSubmit(&Xa) == USB_OK, "submitted");
    {
        OS_IRQL t = HsLock(Hc);
        Hc->Removed = 1;
        HsUnlock(Hc, t);
    }
    UsbCancelPipe(&BulkIn);
    CmDeferred(M);
    CHECK(Xa.Status == USB_ERR_ABORTED && BulkIn.TtHold == 0, "a cancel not held");
    Report(&BulkOut);
    CHECK(BulkOut.TtHold == 0, "a report ignored");
    Send();
    CHECK(CmClears(0, Hub) == 0, "no request");
    {
        OS_IRQL t = HsLock(Hc);
        Hc->Removed = 0;
        HsUnlock(Hc, t);
    }
    Down();
}

/* a device fails, its slot is then another's that fails at another
   address: each address gets its own requests */
static void SlotReused(void)
{
    USB_DEV *again;
    UCHAR a, slot;

    if (!Bus("a device's slot taken again with a request still queued for the first", 0)) {
        Down();
        return;
    }
    a = Fs->Address;
    slot = Fs->Index;
    Report(&Fs->Ep0);
    Release();
    CHECK(AddrTaken(a), "the first's address kept");
    again = Behind(slot, 9, 3);
    Report(&again->Ep0);
    CHECK(again->Ep0.TtHold == USB_TT_HELD, "the second's endpoint 0 held");
    Send();
    CHECK(CmClears(0, Hub) == 4, "two requests for each address");
    CmCheckClear(CmClearAt(0, Hub, 0), 0, a, 0, 0, 1);
    CmCheckClear(CmClearAt(0, Hub, 2), 0, 9, 0, 0, 1);
    CHECK(again->Ep0.TtHold == 0, "released");
    CHECK(!AddrTaken(a), "the first's address given back");
    Unmake(again);
    Down();
}

static void Reopened(void)
{
    int from, submits;

    if (!Bus("a pipe closed and opened again with its request queued", 0)) {
        Down();
        return;
    }
    Report(&BulkIn);
    UsbClosePipe(&BulkIn);
    UsbClosePipe(&BulkOut);
    CHECK(CmOpen(&BulkIn, Fs, 2, 1, USB_EP_BULK, 64) == USB_OK, "bulk IN opened again");
    CHECK(CmOpen(&BulkOut, Fs, 1, 0, USB_EP_BULK, 64) == USB_OK, "bulk OUT opened again");
    CHECK(BulkIn.TtHold == USB_TT_HELD, "the reopened pipe held");
    CHECK(BulkOut.TtHold == 0, "the other direction not");
    Prepare(&Xa, &BulkIn, Data[0]);
    submits = M->Submits;
    CHECK(UsbSubmit(&Xa) == USB_OK && Deferred(&BulkIn, &Xa, submits), "its transfer deferred");
    from = CmNSeen;
    Send();
    CHECK(CmClears(from, Hub) == 1, "one request");
    CHECK(BulkIn.TtHold == 0 && CmInFlight(&Xa) && BulkIn.Cur == &Xa, "released, the transfer given to the core");
    Down();
}

/* A hold that comes between the synchronous transfer's test of it and its
   submission (record 0023, section 8): another context's report taken at
   the first free of the lock in the synchronous transfer, as a deferred
   run on another processor would make it. The transfer is held behind
   it, and the caller sends the two requests itself. */
static void ReportAtUnlock(RDCU_HOST *h, void *c)
{
    int ctx = FhContext();
    OS_IRQL t;

    (void)h;
    (void)c;
    FhSetContext(FH_CTX_DEFERRED);
    t = HsLock(Hc);
    UsbTtClearReport(&Fs->Ep0);
    HsUnlock(Hc, t);
    FhSetContext(ctx);
}

static void HeldAtSubmit(void)
{
    UCHAR buf[18];
    int first = -1, toDev = -1, i;

    if (!Bus("a synchronous control transfer held between its test and its submission", 0)) {
        Down();
        return;
    }
    CHECK(Fs->Ep0.TtHold == 0, "endpoint 0 not held at the call");
    FhCtlUnlockHook = ReportAtUnlock;
    CHECK(UsbGetDescriptor(Fs, USB_DT_DEVICE, 0, 0, buf, 18, NULL) == USB_OK, "the caller's transfer completes");
    FhCtlUnlockHook = NULL;
    CHECK(CmClears(0, Hub) == 2, "the caller sends the two requests");
    for (i = 0; i < CmNSeen; i++) {
        if (CmSeenAt[i].Dev == Hub && CmSeenAt[i].Setup[1] == 8 && first < 0) {
            first = i;
        }
        if (CmSeenAt[i].Dev == Fs && toDev < 0) {
            toDev = i;
        }
    }
    CHECK(first >= 0 && toDev > first + 1, "both before the transfer reached the device");
    CHECK(Fs->Ep0.TtHold == 0, "released");
    Down();
}

/* ---- The class table (test_class.c) ----------------------------------- */

/* the table's one entry, the hub class: an interface of another class or
   an alternate setting other than 0 offered to no entry; a hub interface
   of setting 0 offered to it. Read on the high speed device, its
   configuration put in place for the bind, so that the hub class's
   attach, where it is offered, sends its first request to it. */
static void ClassTable(void)
{
    static const UCHAR other[] = {
        9, USB_DT_CONFIG, 43, 0, 3, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 0, 0x08, 0x06, 0x50, 0,
        9, USB_DT_INTERFACE, 1, 0, 0, 0xFF, 0, 0, 0,
        9, USB_DT_INTERFACE, 2, 1, 1, USB_CLASS_HUB, 0, 0, 0,
        7, USB_DT_ENDPOINT, 0x81, USB_EP_INTERRUPT, 1, 0, 12
    };
    static const UCHAR hub[] = {
        9, USB_DT_CONFIG, 25, 0, 1, 1, 0, 0xE0, 50,
        9, USB_DT_INTERFACE, 0, 0, 1, USB_CLASS_HUB, 0, 0, 0,
        7, USB_DT_ENDPOINT, 0x81, USB_EP_INTERRUPT, 1, 0, 12
    };
    UCHAR *keep;
    USHORT keepLen;
    int from;

    if (!Bus("the class table, the hub class alone", 0)) {
        Down();
        return;
    }
    keep = Hs->Config;
    keepLen = Hs->ConfigLen;
    Hs->Config = (UCHAR *)other;
    Hs->ConfigLen = sizeof(other);
    Hs->NativeIf = 0;
    from = CmNSeen;
    FhSetContext(FH_CTX_WORK);
    BindInterfaces(Hs);
    CHECK(Hs->NativeIf == 0, "nothing claims a storage, a vendor or a hub interface of setting 1");
    CHECK(CmNSeen == from, "no entry offered them: nothing sent");
    CHECK(CmLogCount("no driver for this device (no class driver in this build)") == 1, "the build of the hub class alone says so");
    Hs->Config = (UCHAR *)hub;
    Hs->ConfigLen = sizeof(hub);
    from = CmNSeen;
    BindInterfaces(Hs);
    CHECK(CmNSeen == from + 1 && CmSeenAt[from].Dev == Hs && CmSeenAt[from].Setup[0] == 0xA0 &&
              CmSeenAt[from].Setup[3] == USB_DT_HUB, "a hub interface of setting 0 offered to the hub class: its descriptor asked");
    CHECK(Hs->NativeIf == 0 && !Hs->IsHub && CmLogCount("hub descriptor failed") == 1, "refused by its answer, nothing claimed");
    Hs->Config = keep;
    Hs->ConfigLen = keepLen;
    Down();
}

/* ---- Each controller its own hubs (test_twohc.c, step 3c) ------------ */

static USB_DEV *TwoHub(int i, USB_PIPE *bulk)
{
    CM *m = &Cm[i];
    USB_DEV *h, *f;

    if (CmNew(i, HC_EHCI) == NULL) {
        return NULL;
    }
    m->HubRoot = 1;
    m->HubProto = 1;
    m->HubPort[3].Present = 1;
    m->HubPort[3].Speed = USB_SPEED_FULL;
    CHECK(CmStartIt(m) == USB_OK, "started");
    h = CmAttach(m, 1, USB_SPEED_HIGH);
    f = h != NULL ? CmChild(h, 3) : NULL;
    CHECK(h != NULL && h->IsHub && f != NULL && f->TtHub == h, "a hub with a full speed child behind its TT");
    if (f != NULL) {
        CHECK(CmOpen(bulk, f, 2, 1, USB_EP_BULK, 64) == USB_OK, "its bulk pipe opened");
    }
    return f != NULL ? h : NULL;
}

static USB_PIPE B0, B1;

static void HubsOwn(void)
{
    USB_DEV *h0, *h1;
    HUB *u0, *u1;
    int w0, w1;

    Case = "each controller its own hubs";
    CmFresh();
    M = &Cm[0];
    CmHubCfgSet(CfgOne, sizeof(CfgOne));
    memset(&B0, 0, sizeof(B0));
    memset(&B1, 0, sizeof(B1));
    h0 = TwoHub(0, &B0);
    h1 = TwoHub(1, &B1);
    if (h0 == NULL || h1 == NULL) {
        CmFinish(&Cm[0]);
        CmFinish(&Cm[1]);
        return;
    }
    Hub = h0;
    u0 = (HUB *)h0->Hub;
    u1 = (HUB *)h1->Hub;
    CHECK(h0->Index == h1->Index && Cm[0].Hc->Hubs[h0->Index] == u0 && Cm[1].Hc->Hubs[h1->Index] == u1 && u0 != u1,
          "one index on both controllers, each its own hub");
    u0->PollAll = 1;
    u1->PollAll = 1;
    FhSetContext(FH_CTX_WORK);
    HubServiceAll(Cm[0].Hc);
    CHECK(u0->PollAll == 0 && u1->PollAll == 1, "the first's hub served, the second's not");
    HubServiceAll(Cm[1].Hc);
    CHECK(u1->PollAll == 0, "by its own controller's service");

    /* the reports, the wake and the send */
    CmNSeen = 0;
    Hc = Cm[0].Hc;
    Report(&B0);
    CHECK(Cm[0].Hc->TtSeq == 1 && Cm[1].Hc->TtSeq == 0, "numbered on its own controller");
    Hc = Cm[1].Hc;
    CHECK(!Take(), "the second has no wake");
    Hc = Cm[0].Hc;
    CHECK(Take() && !Take(), "the first's own wake, once");
    Hc = Cm[1].Hc;
    Report(&B1);
    CHECK(Cm[1].Hc->TtWake && !Cm[0].Hc->TtWake, "the second's wake");
    w0 = Cm[0].Host.Wakes;
    w1 = Cm[1].Host.Wakes;
    CmDeferred(&Cm[1]);
    CHECK(Cm[1].Host.Wakes == w1 + 1 && Cm[0].Host.Wakes == w0 && Cm[1].Hc->TtWake == 0,
          "the second's deferred run wakes its own worker alone");
    FhSetContext(FH_CTX_WORK);
    UsbTtClearSend(Cm[1].Hc, NULL);
    CHECK(CmClears(0, h1) == 1 && CmClears(0, h0) == 0 && B1.TtHold == 0, "the second's sent, to its own hub");
    CHECK((B0.TtHold & USB_TT_HELD) && u0->TtClear[0].State == TT_QUEUED, "the first's still queued");
    Report(&B1);
    CmWork(&Cm[1]);
    CHECK(B1.TtHold == 0 && (B0.TtHold & USB_TT_HELD), "the second's work pass sends its own alone");
    CmWork(&Cm[0]);
    CHECK(CmClears(0, h0) == 1 && B0.TtHold == 0, "the first's work pass sends the first's");

    /* a pipe's forgetting */
    Hc = Cm[0].Hc;
    Report(&B0);
    Hc = Cm[1].Hc;
    Report(&B1);
    UsbTtClearForget(&B1);
    CHECK(B1.TtHold == 0 && B0.TtHold != 0, "the second's forgotten alone");
    CHECK(u1->TtClear[0].Pipe == NULL && u0->TtClear[0].Pipe == &B0, "in its own table");
    UsbTtClearSend(Cm[0].Hc, &B0);
    CHECK(B0.TtHold == 0, "the first's sent by its own pipe");

    /* the first hub detached: the second's of the same index left */
    UsbClosePipe(&B0);
    Cm[0].Port[1] = PS_CHANGE;
    CmWork(&Cm[0]);
    CHECK(Cm[0].Hc->Hubs[h1->Index] == NULL && Cm[1].Hc->Hubs[h1->Index] == u1, "out of its own table");
    UsbClosePipe(&B1);
    CmFinish(&Cm[0]);
    CmFinish(&Cm[1]);
    CHECK(FhMemLive == 0, "every block of plain memory given back");
    NoViolation();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    Selected();
    Protocol1("a hub of protocol 1 with one setting", CfgOne, sizeof(CfgOne));
    Protocol1("a hub of protocol 1 whose configuration has a setting 1", CfgMtt, sizeof(CfgMtt));
    NoSetting();
    SetIfCase("setting 1 stalled", CM_STALL, CM_OK);
    SetIfCase("setting 1 not answered, setting 0 answered", CM_NONE, CM_OK);
    SetIfCase("setting 1 and setting 0 not answered", CM_NONE, CM_NONE);
    SetIfCase("setting 1 not answered, setting 0 stalled", CM_NONE, CM_STALL);
    SettingOff();
    FullSpeed(0);
    FullSpeed(2);
    BulkInError();
    BulkOutBabble();
    ControlError();
    CancelActive();
    CancelDeferred();
    HubFails(CM_STALL);
    HubFails(CM_NONE);
    ControlBothFail();
    Merge();
    Released(0);
    ReleasedNothing();
    HubGone();
    WorkFirst();
    MultiTt();
    PortHold(1);
    PortHold(0);
    Released(1);
    PortMerge(1);
    PortMerge(0);
    Full();
    NoRequest();
    SlotReused();
    Reopened();
    HeldAtSubmit();
    ClassTable();
    HubsOwn();
    if (Fails == 0) {
        printf("test_ct_hub: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ct_hub: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
