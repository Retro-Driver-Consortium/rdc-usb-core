/*
 * test_xadapt_dev.c - host test of the xHCI core's adapter's device layer
 * (src/xhci/xhci_adapt_dev.c; design record 0061, section 4, step 4), on
 * the fake host (fakehost.c), through the front (src/common/rdcufront.c):
 *
 * - RdcuDevPipe0: the default pipe's host part;
 * - RdcuDevInfo: the speed of each class the core decodes, SuperSpeedPlus
 *   by the device's rate, an unknown class read as full speed; the device
 *   and configuration descriptors; the place at a root port and behind a
 *   hub, a hub whose device has left giving no parent; the limits; the
 *   transaction translators (contract 0.19, design record 0066): TtPort
 *   the record's TT port, HubMtt only for a hub object whose slot was
 *   marked with its multi-TT interface enabled; the address the
 *   controller gave, from the slot's output context (contract 0.51,
 *   design record 0127); the
 *   whole answer written, its reserved bytes zero; RDCU_E_GONE once the
 *   absence notice has begun and RDCU_OK again after a presentation;
 *   RDCU_E_PARAM for no answer's storage;
 * - the presentation's words: the serial descriptor made from the core's
 *   serial id (a short one, the longest, none, an unusable one), a new
 *   generation each time;
 * - RdcuDevControl: each policy reaching its form of the core's control
 *   transfer with the SETUP's fields, a "withdraw" of any request sent in
 *   the door's form (design record 0071, section 3.8; question 1458), each
 *   refusal sending nothing, each outcome mapped, the count
 *   clipped to the data stage; RdcuDevControlData copying what an IN the
 *   device took brought into the scratch, and nothing after a STALL, an
 *   OUT or a refusal;
 * - the submit's limits at and past each bound, a page list's offset,
 *   span and count among them.
 *
 * The core's control transfers and its speed decoding are this file's
 * fakes; the configuration's functions and the cycle the members of
 * design record 0071 reach (test_xadapt_pipes.c drives them) are stubs
 * here that count a call, none expected; the controller object, the core's state and the device record
 * are laid out here as the adapter and the core lay them out. The file
 * under test is included by XADAPT_DEV_SRC when it is defined, so that an
 * altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202)
#endif
#include "fakehost.h"
#ifdef XADAPT_DEV_SRC
#include XADAPT_DEV_SRC
#else
#include "../../src/xhci/xhci_adapt_dev.c"
#endif

static RDCU_CORE TestCore;
const RDCU_CORE *const RdcuCoreList[] = { &TestCore, RDCU_NULL };

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static RDCU_HOST HostA;

/* The slot contexts the address is read from (0.51), one for each slot. */
static ULONG FakeSlots[XHCI_MAX_SLOTS + 1][8];

ULONG XhciSlotContextOffset(const XHCI_HC_LAYOUT *layout, ULONG slotId,
                            ULONG *offset)
{
    (void)layout;
    *offset = slotId * (ULONG)sizeof(FakeSlots[0]);
    return slotId == 5 ? XHCI_LAYOUT_OK + 1 : XHCI_LAYOUT_OK;
}

volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    (void)ext;
    return (volatile ULONG *)((UCHAR *)FakeSlots + offset);
}

/* ---- The core's calls, faked --------------------------------------- */

static ULONG FakeOutcome;       /* HCD_CTL_* the next control answers   */
static ULONG FakeGot;           /* the bytes it says arrived            */
static int FakeOutcomeCalls;
static int FakeDoorCalls;      /* the door's form: HcdThreadControlSoft */
static PXHCI_CORE FakeHc;
static PHCD_USB_DEVICE FakeDev;
static UCHAR FakeType;
static UCHAR FakeRequest;
static USHORT FakeValue;
static USHORT FakeIndex;
static ULONG FakeLength;
static ULONG FakeSpeed;         /* XHCI_SPEED_* HcdDeviceSpeedClass answers */
static int FakeSpeedCalls;
static RDCU_PIPE *DrainTimeoutPipe;
static ULONG DrainCalls;

/* The device's data: each byte its index plus 0x40, written into the
 * scratch as a transfer that brought `got` bytes would. */
static VOID fakeFill(PXHCI_CORE hc, ULONG got)
{
    ULONG i;

    for (i = 0; i < got && i < HCD_SCRATCH_CONTROL_BYTES; i++) {
        ((PUCHAR)hc->ScratchVa)[i] = (UCHAR)(0x40 + i);
    }
}

ULONG HcdThreadControlOutcome(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              UCHAR requestType, UCHAR request,
                              USHORT value, USHORT index, ULONG length,
                              PULONG bytes)
{
    FakeOutcomeCalls++;
    FakeHc = hc;
    FakeDev = dev;
    FakeType = requestType;
    FakeRequest = request;
    FakeValue = value;
    FakeIndex = index;
    FakeLength = length;
    fakeFill(hc, FakeGot);
    *bytes = FakeGot;
    return FakeOutcome;
}

ULONG HcdThreadControlSoft(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           UCHAR requestType, UCHAR request, USHORT value,
                           USHORT index, ULONG length, PULONG bytes)
{
    FakeDoorCalls++;
    FakeHc = hc;
    FakeDev = dev;
    FakeType = requestType;
    FakeRequest = request;
    FakeValue = value;
    FakeIndex = index;
    FakeLength = length;
    fakeFill(hc, FakeGot);
    *bytes = FakeGot;
    return FakeOutcome;
}

/* The calls of design record 0071's members, none of which this suite
 * makes: each counts a stray call. */
static int StrayCalls;

LONG hcdCfgSelectOnce(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                      PXHCI_CFG_SELECT sel)
{
    (void)hc; (void)dev; (void)sel;
    StrayCalls++;
    return HCD_USBD_INTERNAL_HC_ERROR;
}

LONG hcdCfgSelectInterface(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           PXHCI_CFG_SELECT sel)
{
    (void)hc; (void)dev; (void)sel;
    StrayCalls++;
    return HCD_USBD_INTERNAL_HC_ERROR;
}

LONG hcdCfgSelectAnswer(PXHCI_CORE hc, PHCD_USB_DEVICE dev, LONG usbd)
{
    (void)hc; (void)dev;
    StrayCalls++;
    return usbd;
}

LONG hcdCfgReset(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                 ULONG parts)
{
    (void)hc; (void)dev; (void)pipe; (void)parts;
    StrayCalls++;
    return HCD_USBD_INTERNAL_HC_ERROR;
}

LONG hcdCfgResetPort(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev;
    StrayCalls++;
    return HCD_USBD_INTERNAL_HC_ERROR;
}

ULONG hcdCfgStreamsClose(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe)
{
    (void)hc; (void)dev; (void)pipe;
    StrayCalls++;
    return 0;
}

ULONG hcdCfgStreamsCount(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                         ULONG speedClass)
{
    (void)hc; (void)dev; (void)pipe; (void)speedClass;
    StrayCalls++;
    return 0;
}

ULONG hcdCfgStreamsOpen(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                        ULONG speedClass, PRDCU_STREAMS_REQUEST rq,
                        ULONG exact)
{
    (void)hc; (void)dev; (void)pipe; (void)speedClass; (void)rq; (void)exact;
    StrayCalls++;
    return 0;
}

RDCU_PIPE *RdcuXhciPipeHandle(struct _HCD_PIPE *pipe)
{
    (void)pipe;
    StrayCalls++;
    return RDCU_NULL;
}

VOID HcdCfgCycle(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev;
    StrayCalls++;
}

VOID HcdEnumCycle(PXHCI_CORE hc, ULONG port, ULONG serial)
{
    (void)hc; (void)port; (void)serial;
    StrayCalls++;
}

VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)hc; (void)pipe;
    StrayCalls++;
}

void HcdCfgSelectSource(struct _HCD_CONTROLLER *hc,
                        struct _HCD_USB_DEVICE *dev, RDCU_U32 *function,
                        RDCU_U32 *mask, const RDCU_U8 **record,
                        RDCU_U32 *recordLength)
{
    (void)hc; (void)dev;
    StrayCalls++;
    *function = 0;
    *mask = 0;
    *record = (const RDCU_U8 *)RDCU_NULL;
    *recordLength = 0;
}

RDCU_STATUS XhciAdaptPipeDrain(RDCU_PIPE *pipe)
{
    if (DrainTimeoutPipe != NULL) {
        DrainCalls++;
        return pipe == DrainTimeoutPipe ? RDCU_E_TIMEOUT : RDCU_OK;
    }
    StrayCalls++;
    return RDCU_OK;
}

ULONG XhciPipeDci(ULONG endpointAddress)
{
    (void)endpointAddress;
    StrayCalls++;
    return 0;
}

ULONG XhciPipeFindInterface(const UCHAR *config, ULONG length,
                            ULONG interfaceNumber, ULONG alternate,
                            PXHCI_PIPE_IFACE iface)
{
    (void)config; (void)length; (void)interfaceNumber; (void)alternate;
    (void)iface;
    StrayCalls++;
    return XHCI_PIPE_NOT_FOUND;
}

/* The controller lock the absence's word is written under (record 0071). */
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
}

ULONG HcdDeviceSpeedClass(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
    FakeSpeedCalls++;
    return FakeSpeed;
}

/* ---- The objects, laid out as the adapter and the core lay them ----- */

static XHCI_ADAPT_CTL Obj;
static PXHCI_CORE Core;
static UCHAR Scratch[HCD_SCRATCH_BYTES];
static HCD_PIPE_HOST Ep0Host;

/* A device record with its host part after it (hcdDeviceNew), its head
 * naming the controller (HcdIoPipeInitEp0) and its default pipe's host
 * part given. */
static PHCD_USB_DEVICE devNew(void)
{
    PHCD_USB_DEVICE dev;

    dev = (PHCD_USB_DEVICE)calloc(1, sizeof(HCD_USB_DEVICE) +
                                         sizeof(HCD_DEVICE_HOST));
    dev->Host = (struct _HCD_DEVICE_HOST *)(dev + 1);
    dev->Controller = (struct _HCD_CONTROLLER *)(PVOID)&HostA;
    dev->Host->Head.Ctl = (RDCU_CTL *)(PVOID)&Obj;
    dev->Host->Dev = dev;
    dev->Ep0Pipe.Host = &Ep0Host;
    return dev;
}

static void caseStart(const char *name)
{
    Case = name;
    FhReset();
    FhHostInit(&HostA);
    FhSetContext(FH_CTX_WORK);
    memset(&Obj, 0, sizeof(Obj));
    memset(Core, 0, sizeof(*Core));
    memset(Scratch, 0, sizeof(Scratch));
    Obj.Head.Core = &TestCore;
    Obj.Host = &HostA;
    Obj.Core = Core;
    Obj.Started = 1;
    Core->Host = (PVOID)&HostA;
    Core->CtlAdmitted = 1;
    Core->ScratchVa = Scratch;
    FakeOutcome = HCD_CTL_DONE;
    FakeGot = 0;
    FakeOutcomeCalls = 0;
    FakeDoorCalls = 0;
    FakeHc = NULL;
    FakeDev = NULL;
    FakeSpeed = XHCI_SPEED_HIGH;
    FakeSpeedCalls = 0;
}

static void caseEnd(void)
{
    int i;
    int svc;
    int why;

    for (i = 0; FhViolationAt(i, &svc, &why); i++) {
        printf("FAIL %s: violation %s (%s)\n", Case, FhServiceName(svc),
               FhWhyName(why));
        Fails++;
    }
}

static RDCU_DEV *handle(PHCD_USB_DEVICE dev)
{
    return (RDCU_DEV *)(PVOID)dev->Host;
}

/* ---- RdcuDevPipe0 --------------------------------------------------- */

static void testPipe0(void)
{
    PHCD_USB_DEVICE dev;

    caseStart("the default pipe");
    dev = devNew();
    CHECK(RdcuDevPipe0(handle(dev)) == (RDCU_PIPE *)(PVOID)&Ep0Host,
          "its host part");
    CHECK(XhciAdaptDevPipe0(RDCU_NULL) == RDCU_NULL, "no device, none");
    free(dev);
    caseEnd();
}

/* ---- RdcuDevInfo ---------------------------------------------------- */

static void testInfo(void)
{
    static const struct {
        ULONG Class;
        ULONG Plus;
        RDCU_U32 Speed;
    } speeds[] = {
        { XHCI_SPEED_LOW, 0, RDCU_SPEED_LOW },
        { XHCI_SPEED_FULL, 0, RDCU_SPEED_FULL },
        { XHCI_SPEED_HIGH, 0, RDCU_SPEED_HIGH },
        { XHCI_SPEED_SUPER, 0, RDCU_SPEED_SUPER },
        { XHCI_SPEED_SUPER, 1, RDCU_SPEED_SUPER_PLUS },
        { XHCI_SPEED_HIGH, 1, RDCU_SPEED_HIGH },
        { XHCI_SPEED_UNKNOWN, 0, RDCU_SPEED_FULL }
    };
    static UCHAR config[32];
    PHCD_USB_DEVICE dev;
    PHCD_USB_DEVICE hub;
    RDCU_DEV_INFO info;
    ULONG i;
    int whole;

    caseStart("info: a device at a root port");
    dev = devNew();
    for (i = 0; i < 18; i++) {
        dev->DeviceDesc[i] = (UCHAR)(0x10 + i);
    }
    dev->Config = config;
    dev->ConfigLength = sizeof(config);
    dev->Port = 3;
    dev->Location = 3;
    XhciAdaptDevPresenting(dev);
    memset(&info, 0xAA, sizeof(info));
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK, "RDCU_OK");
    CHECK(info.Speed == RDCU_SPEED_HIGH && FakeSpeedCalls == 1,
          "speed from the core's decoding");
    whole = 1;
    for (i = 0; i < 18; i++) {
        whole = whole && info.Device[i] == (RDCU_U8)(0x10 + i);
    }
    CHECK(whole, "the device descriptor");
    CHECK(info.Reserved[0] == 0 && info.Reserved[1] == 0, "reserved zero");
    CHECK(info.Config == config && info.ConfigLength == sizeof(config),
          "the configuration");
    CHECK(info.Port == 3 && info.Parent == RDCU_NULL && info.Route == 0,
          "the root port, no parent, route 0");
    CHECK(info.Serial == RDCU_NULL && info.SerialLength == 0,
          "no serial read");
    CHECK(info.MaxTransfer == 2UL * 1024UL * 1024UL &&
              info.SgMax == 2UL * 1024UL * 1024UL,
          "the largest transfer and page list");
    CHECK(info.IsoOk == RDCU_TRUE && info.QueueOk == RDCU_TRUE &&
              info.MaxControl == 0xFFFFUL,
          "isochronous on (record 0071, section 3.2), queues, the control "
          "limit");
    dev->Config = NULL;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.Config == RDCU_NULL && info.ConfigLength == 0,
          "no configuration read: none");
    caseEnd();

    caseStart("info: each speed");
    for (i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++) {
        FakeSpeed = speeds[i].Class;
        dev->Plus = speeds[i].Plus;
        CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
                  info.Speed == speeds[i].Speed,
              "the speed mapped");
    }
    caseEnd();

    caseStart("info: behind a hub");
    hub = devNew();
    Core->Hubs[0].Device = hub;
    Core->Ports[XHCI_MAX_ROOT_PORTS].Hub = &Core->Hubs[0];
    Core->Ports[XHCI_MAX_ROOT_PORTS].Number = 4;
    dev->Location = XHCI_MAX_ROOT_PORTS + 1;
    dev->Port = 2;
    dev->Route = 0x14;
    XhciAdaptDevPresenting(dev);
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK, "RDCU_OK");
    CHECK(info.Port == 4, "the port on the hub");
    CHECK(info.Parent == handle(hub), "the hub's handle");
    CHECK(info.Route == 0x14, "the route string");
    Core->Hubs[0].Device = NULL;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.Parent == RDCU_NULL && info.Port == 4,
          "a hub whose device left: no parent");
    free(hub);
    caseEnd();

    caseStart("info: the address");
    FakeSlots[3][3] = 0x18000000UL | 77;        /* Configured, address 77 */
    FakeSlots[4][3] = 0x10000000UL | 78;
    FakeSlots[5][3] = 0x10000000UL | 79;
    dev->SlotId = 0;
    memset(&info, 0xAA, sizeof(info));
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK && info.Address == 0,
          "no slot: not known");
    dev->SlotId = 3;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK && info.Address == 77,
          "the one in its own slot's context");
    FakeSlots[3][3] = 0x10000000UL | 77;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK && info.Address == 77,
          "a slot in Addressed state");
    FakeSlots[3][3] = 0x08000000UL | 77;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK && info.Address == 0,
          "a slot in Default state: not known yet");
    dev->SlotId = 5;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK && info.Address == 0,
          "a slot with no context: not known");
    dev->SlotId = 0;
    caseEnd();

    caseStart("info: the transaction translators");
    memset(&info, 0xAA, sizeof(info));
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.HubMtt == RDCU_FALSE && info.TtPort == 0,
          "a device with no TT and no hub: both 0, written");
    dev->TtSlot = 1;
    dev->TtPort = 2;
    dev->TtMulti = 1;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.TtPort == 2 && info.HubMtt == RDCU_FALSE,
          "behind a high-speed hub: the TT port, not a hub's HubMtt");
    dev->TtPort = 0;
    dev->Hub = &Core->Hubs[1];
    dev->HubMarked = 1;
    dev->HubMtt = 1;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.HubMtt == RDCU_TRUE && info.TtPort == 0,
          "a hub marked with its TTs apart: HubMtt");
    dev->HubMtt = 0;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.HubMtt == RDCU_FALSE,
          "a hub marked single-TT: not HubMtt");
    dev->HubMtt = 1;
    dev->HubMarked = 0;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.HubMtt == RDCU_FALSE,
          "a hub whose slot was not marked: not HubMtt");
    dev->HubMarked = 1;
    dev->Hub = NULL;
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.HubMtt == RDCU_FALSE,
          "no hub object: not HubMtt");
    dev->HubMarked = 0;
    dev->HubMtt = 0;
    dev->TtSlot = 0;
    dev->TtMulti = 0;
    caseEnd();

    caseStart("info: the absence notice");
    XhciAdaptDevAbsenting(dev);
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_E_GONE, "RDCU_E_GONE");
    XhciAdaptDevPresenting(dev);
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK,
          "a presentation again: RDCU_OK");
    CHECK(RdcuDevInfo(handle(dev), RDCU_NULL) == RDCU_E_PARAM,
          "no storage: RDCU_E_PARAM");
    CHECK(XhciAdaptDevInfo(RDCU_NULL, &info) == RDCU_E_PARAM,
          "no device: RDCU_E_PARAM");
    free(dev);
    caseEnd();
}

/* ---- The presentation's words --------------------------------------- */

static void testPresenting(void)
{
    PHCD_USB_DEVICE dev;
    RDCU_DEV_INFO info;
    RDCU_U32 g1;
    RDCU_U32 g2;
    ULONG i;
    int same;

    caseStart("presentation: the serial descriptor");
    dev = devNew();
    dev->SerialState = HCD_SERIAL_OK;
    strcpy(dev->SerialId, "AB1");
    XhciAdaptDevPresenting(dev);
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK, "RDCU_OK");
    CHECK(info.SerialLength == 8 && info.Serial != RDCU_NULL, "8 bytes");
    if (info.Serial != RDCU_NULL) {
        CHECK(info.Serial[0] == 8 && info.Serial[1] == 3 &&
                  info.Serial[2] == 'A' && info.Serial[3] == 0 &&
                  info.Serial[4] == 'B' && info.Serial[5] == 0 &&
                  info.Serial[6] == '1' && info.Serial[7] == 0,
              "bLength, the string type, UTF-16LE");
    }
    g1 = info.Generation;
    for (i = 0; i < XHCI_SERIAL_ID_CHARS; i++) {
        dev->SerialId[i] = (char)(0x21 + i % 90);
    }
    dev->SerialId[XHCI_SERIAL_ID_CHARS] = '\0';
    XhciAdaptDevPresenting(dev);
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.SerialLength == 254 && info.Serial != RDCU_NULL &&
              info.Serial[0] == 254,
          "the longest: 126 characters, 254 bytes");
    same = info.Serial != RDCU_NULL;
    for (i = 0; same && i < XHCI_SERIAL_ID_CHARS; i++) {
        same = info.Serial[2 + 2 * i] == (RDCU_U8)(0x21 + i % 90) &&
               info.Serial[3 + 2 * i] == 0;
    }
    CHECK(same, "every character");
    g2 = info.Generation;
    CHECK(g2 != g1 && g2 == g1 + 1, "a new generation");
    dev->SerialState = HCD_SERIAL_NONE;
    XhciAdaptDevPresenting(dev);
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.Serial == RDCU_NULL && info.SerialLength == 0,
          "no serial: none");
    dev->SerialState = HCD_SERIAL_REFUSED;
    XhciAdaptDevPresenting(dev);
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.Serial == RDCU_NULL && info.SerialLength == 0,
          "an unusable serial: none");
    dev->SerialState = HCD_SERIAL_OK;
    dev->SerialId[0] = '\0';
    XhciAdaptDevPresenting(dev);
    CHECK(RdcuDevInfo(handle(dev), &info) == RDCU_OK &&
              info.Serial == RDCU_NULL && info.SerialLength == 0,
          "an empty serial id: none");
    free(dev);
    caseEnd();

    caseStart("presentation: the generation passes over 0 (step 5)");
    dev = devNew();
    xhciAdaptDevGen = 0xFFFFFFFEUL;
    XhciAdaptDevPresenting(dev);
    CHECK(dev->Host->Generation == 0xFFFFFFFFUL, "the last before the wrap");
    XhciAdaptDevPresenting(dev);
    CHECK(dev->Host->Generation == 1, "0 passed over: 1");
    XhciAdaptDevPresenting(dev);
    CHECK(dev->Host->Generation == 2, "then on");
    free(dev);
    caseEnd();
}

/* ---- RdcuDevControl and RdcuDevControlData -------------------------- */

static void setupOf(RDCU_U8 *s, RDCU_U8 type, RDCU_U8 request,
                    RDCU_U32 value, RDCU_U32 index, RDCU_U32 length)
{
    s[0] = type;
    s[1] = request;
    s[2] = (RDCU_U8)value;
    s[3] = (RDCU_U8)(value >> 8);
    s[4] = (RDCU_U8)index;
    s[5] = (RDCU_U8)(index >> 8);
    s[6] = (RDCU_U8)length;
    s[7] = (RDCU_U8)(length >> 8);
}

static void testControl(void)
{
    static const struct {
        ULONG Core;
        RDCU_U32 Contract;
    } outcomes[] = {
        { HCD_CTL_DONE, RDCU_CTL_DONE },
        { HCD_CTL_STALLED, RDCU_CTL_STALLED },
        { HCD_CTL_FAILED, RDCU_CTL_FAILED },
        { HCD_CTL_NOT_SENT, RDCU_CTL_NOT_SENT },
        { HCD_CTL_ABANDONED, RDCU_CTL_ABANDONED }
    };
    PHCD_USB_DEVICE dev;
    RDCU_U8 setup[8];
    RDCU_U8 data[64];
    RDCU_U32 bytes;
    ULONG i;
    int same;

    caseStart("control: recover");
    dev = devNew();
    XhciAdaptDevPresenting(dev);
    setupOf(setup, 0x80, 6, 0x0100, 0x0409, 18);
    FakeGot = 18;
    bytes = 99;
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_DONE && bytes == 18,
          "done, 18 bytes");
    CHECK(FakeOutcomeCalls == 1 && FakeDoorCalls == 0, "the recover form");
    CHECK(FakeHc == Core && FakeDev == dev, "the controller and the device");
    CHECK(FakeType == 0x80 && FakeRequest == 6 && FakeValue == 0x0100 &&
              FakeIndex == 0x0409 && FakeLength == 18,
          "the SETUP's fields");
    memset(data, 0, sizeof(data));
    CHECK(RdcuDevControlData(handle(dev), data, sizeof(data)) == 18,
          "18 bytes copied");
    same = 1;
    for (i = 0; i < 18; i++) {
        same = same && data[i] == (RDCU_U8)(0x40 + i);
    }
    CHECK(same && data[18] == 0, "the scratch's bytes, no more");
    CHECK(RdcuDevControlData(handle(dev), data, 4) == 4, "at most max");
    CHECK(RdcuDevControlData(handle(dev), RDCU_NULL, 4) == 0,
          "no buffer: none");
    Core->ScratchVa = NULL;
    CHECK(RdcuDevControlData(handle(dev), data, 4) == 0, "no scratch: none");
    Core->ScratchVa = Scratch;
    caseEnd();

    caseStart("control: withdraw");
    FakeGot = 0;
    FakeOutcome = HCD_CTL_NOT_SENT;
    setupOf(setup, 0x80, 6, 0x0300, 0x0409, 255);
    CHECK(RdcuDevControl(handle(dev), setup, 255, RDCU_CTL_POLICY_WITHDRAW,
                         &bytes) == RDCU_CTL_NOT_SENT && bytes == 0,
          "withdrawn: not sent");
    CHECK(FakeDoorCalls == 1 && FakeOutcomeCalls == 0, "the door's form");
    CHECK(FakeValue == 0x0300 && FakeIndex == 0x0409 && FakeLength == 255,
          "its fields");
    CHECK(RdcuDevControlData(handle(dev), data, sizeof(data)) == 0,
          "nothing to copy after it");
    FakeOutcome = HCD_CTL_DONE;
    FakeGot = 9;
    CHECK(RdcuDevControl(handle(dev), setup, 255, RDCU_CTL_POLICY_WITHDRAW,
                         &bytes) == RDCU_CTL_DONE && bytes == 9 &&
              FakeDoorCalls == 2,
          "the door's form done");
    CHECK(RdcuDevControlData(handle(dev), data, sizeof(data)) == 9,
          "its 9 bytes");
    /* Any request under the policy (record 0071, section 3.8): a vendor
     * IN and a class OUT with no data stage, each in the door's form with
     * its own fields. */
    FakeGot = 4;
    setupOf(setup, 0xC0, 1, 0x1234, 0x0002, 4);
    CHECK(RdcuDevControl(handle(dev), setup, 4, RDCU_CTL_POLICY_WITHDRAW,
                         &bytes) == RDCU_CTL_DONE && bytes == 4 &&
              FakeDoorCalls == 3 && FakeOutcomeCalls == 0,
          "another request withdrawn: sent in the door's form");
    CHECK(FakeType == 0xC0 && FakeRequest == 1 && FakeValue == 0x1234 &&
              FakeIndex == 0x0002 && FakeLength == 4,
          "its own fields");
    CHECK(RdcuDevControlData(handle(dev), data, sizeof(data)) == 4,
          "its 4 bytes");
    FakeGot = 0;
    setupOf(setup, 0x21, 0x0A, 0, 1, 0);
    CHECK(RdcuDevControl(handle(dev), setup, 0, RDCU_CTL_POLICY_WITHDRAW,
                         &bytes) == RDCU_CTL_DONE &&
              FakeDoorCalls == 4 && FakeType == 0x21 &&
              FakeRequest == 0x0A && FakeIndex == 1,
          "a class OUT request in the door's form");
    FakeOutcome = HCD_CTL_NOT_SENT;
    setupOf(setup, 0x81, 6, 0x2200, 0, 64);
    CHECK(RdcuDevControl(handle(dev), setup, 64, RDCU_CTL_POLICY_WITHDRAW,
                         &bytes) == RDCU_CTL_NOT_SENT &&
              FakeDoorCalls == 5 && FakeOutcomeCalls == 0 &&
              FakeType == 0x81,
          "an interface's GET_DESCRIPTOR withdrawn past its deadline: not "
          "sent");
    caseEnd();

    caseStart("control: refusals send nothing");
    FakeGot = 8;
    setupOf(setup, 0x80, 6, 0x0100, 0, 18);
    CHECK(RdcuDevControl(handle(dev), setup, 17, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "wLength not the length");
    setupOf(setup, 0x00, 9, 1, 0, 2);
    CHECK(RdcuDevControl(handle(dev), setup, 2, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "an OUT data stage");
    setupOf(setup, 0x80, 6, 0x0200, 0, HCD_SCRATCH_CONTROL_BYTES + 1);
    CHECK(RdcuDevControl(handle(dev), setup, HCD_SCRATCH_CONTROL_BYTES + 1,
                         RDCU_CTL_POLICY_RECOVER, &bytes) ==
              RDCU_CTL_NOT_SENT,
          "past the scratch");
    setupOf(setup, 0x80, 6, 0x0100, 0, 18);
    CHECK(RdcuDevControl(handle(dev), setup, 18, 2, &bytes) ==
              RDCU_CTL_NOT_SENT,
          "an unknown policy");
    bytes = 5;
    CHECK(RdcuDevControl(handle(dev), RDCU_NULL, 0, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT && bytes == 0,
          "no SETUP");
    Core->CtlAdmitted = 0;
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "not admitted");
    Core->CtlAdmitted = 1;
    Core->ShutLatched = 1;
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "shut");
    Core->ShutLatched = 0;
    Obj.Started = 0;
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "stopped, admission still open");
    Obj.Started = 1;
    Obj.Gone = 1;
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "the controller gone");
    Obj.Gone = 0;
    /* The cancel word set, Gone not yet written (Started 1, Gone 0,
     * admission open, a scratch): each reason, each policy. */
    for (i = 0; i < 4; i++) {
        HostA.Cancel = (i < 2) ? RDCU_CANCEL_GONE : RDCU_CANCEL_STOPPING;
        bytes = 5;
        Obj.CtlBytes = 7;
        CHECK(RdcuDevControl(handle(dev), setup, 18,
                             (i % 2) ? RDCU_CTL_POLICY_WITHDRAW
                                     : RDCU_CTL_POLICY_RECOVER,
                             &bytes) == RDCU_CTL_NOT_SENT &&
                  bytes == 0 && Obj.CtlBytes == 0 &&
                  FakeOutcomeCalls == 0 && FakeDoorCalls == 0,
              "the cancel word set: not sent, the counts 0, nothing called");
    }
    HostA.Cancel = RDCU_CANCEL_NONE;
    Core->ScratchVa = NULL;
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "no scratch");
    Core->ScratchVa = Scratch;
    XhciAdaptDevAbsenting(dev);
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "the absence begun");
    XhciAdaptDevPresenting(dev);
    CHECK(FakeOutcomeCalls == 0 && FakeDoorCalls == 0, "nothing called");
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         RDCU_NULL) == RDCU_CTL_DONE && FakeOutcomeCalls == 1,
          "no count asked: sent");
    caseEnd();

    caseStart("control: each outcome");
    for (i = 0; i < sizeof(outcomes) / sizeof(outcomes[0]); i++) {
        FakeOutcome = outcomes[i].Core;
        FakeGot = 6;
        setupOf(setup, 0x80, 0, 0, 0, 8);
        CHECK(RdcuDevControl(handle(dev), setup, 8, RDCU_CTL_POLICY_RECOVER,
                             &bytes) == outcomes[i].Contract && bytes == 6,
              "mapped, the count passed");
        CHECK(RdcuDevControlData(handle(dev), data, sizeof(data)) ==
                  (outcomes[i].Core == HCD_CTL_DONE ? 6UL : 0UL),
              "data only after an IN the device took");
    }
    caseEnd();

    caseStart("control: an OUT, and a count past the data stage");
    FakeOutcome = HCD_CTL_DONE;
    FakeGot = 6;
    setupOf(setup, 0x80, 0, 0, 0, 8);
    CHECK(RdcuDevControl(handle(dev), setup, 8, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_DONE,
          "an IN done");
    FakeGot = 0;
    setupOf(setup, 0x00, 9, 1, 0, 0);
    CHECK(RdcuDevControl(handle(dev), setup, 0, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_DONE && bytes == 0,
          "SET_CONFIGURATION done");
    CHECK(RdcuDevControlData(handle(dev), data, sizeof(data)) == 0,
          "an OUT leaves nothing to copy");
    FakeGot = 40;
    setupOf(setup, 0x80, 6, 0x0100, 0, 18);
    CHECK(RdcuDevControl(handle(dev), setup, 18, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_DONE && bytes == 18,
          "the count clipped to the data stage");
    CHECK(RdcuDevControlData(handle(dev), data, sizeof(data)) == 18,
          "18 to copy");
    CHECK(RdcuDevControl(handle(dev), RDCU_NULL, 0, RDCU_CTL_POLICY_RECOVER,
                         &bytes) == RDCU_CTL_NOT_SENT,
          "no SETUP after it");
    CHECK(RdcuDevControlData(handle(dev), data, sizeof(data)) == 0,
          "that refusal leaves nothing to copy");
    free(dev);
    caseEnd();
}

/* ---- The submit's limits -------------------------------------------- */

static void testLimits(void)
{
    HCD_PIPE pipe;
    RDCU_XFER x;

    caseStart("limits");
    memset(&pipe, 0, sizeof(pipe));
    memset(&x, 0, sizeof(x));
    pipe.TransferType = XHCI_PIPE_XFER_CONTROL;
    x.Length = 0xFFFF;
    CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_OK, "a control of 65535");
    x.Length = 0x10000;
    CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_E_PARAM,
          "a control of 65536 refused");
    pipe.TransferType = XHCI_PIPE_XFER_BULK;
    CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_OK, "a bulk of 65536");
    x.Length = 2UL * 1024UL * 1024UL;
    CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_OK, "a bulk of 2 MiB");
    x.Length = 2UL * 1024UL * 1024UL + 1UL;
    CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_E_PARAM,
          "a bulk past 2 MiB refused");
    caseEnd();

    caseStart("limits: a page list");
    {
        static RDCU_DEVADDR pages[514];

        memset(&x, 0, sizeof(x));
        x.Pages = pages;
        x.PageCount = 512;
        x.Length = 2UL * 1024UL * 1024UL;
        CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_OK,
              "2 MiB from offset 0 on 512 pages");
        x.PageOffset = 1;
        x.PageCount = 513;
        CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_E_PARAM,
              "2 MiB from offset 1: past SgMax");
        x.Length = 2UL * 1024UL * 1024UL - 1UL;
        CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_OK,
              "2 MiB less 1 from offset 1: at SgMax");
        x.PageCount = 512;
        CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_OK,
              "it fits 512 pages");
        x.Length = 2UL * 4096UL;
        x.PageCount = 2;
        CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_E_PARAM,
              "two pages from offset 1 need three listed");
        x.PageCount = 3;
        CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_OK, "three listed");
        x.PageOffset = RDCU_PAGE_SIZE;
        CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_E_PARAM,
              "an offset outside the first page");
        x.Pages = RDCU_NULL;
        x.DevAddr = 0x100001UL;
        x.Length = 2UL * 1024UL * 1024UL;
        CHECK(XhciAdaptXferLimits(&pipe, &x) == RDCU_OK,
              "DevAddr: the length alone");
    }
    caseEnd();
}

/* Context: host test work, no lock held. */
static void testDrainTimeout(void)
{
    PHCD_USB_DEVICE dev;
    HCD_PIPE pipes[2];
    HCD_PIPE_HOST hosts[2];
    RDCU_PIPE *second;
    ULONG i;

    caseStart("drain timeout leaves the pipes and device live");
    dev = devNew();
    memset(pipes, 0, sizeof(pipes));
    memset(hosts, 0, sizeof(hosts));
    for (i = 0; i < 2; i++) {
        pipes[i].Device = dev;
        pipes[i].Host = &hosts[i];
        hosts[i].Pipe = &pipes[i];
        hosts[i].Opened = 1;
        dev->Pipes[2 + i] = &pipes[i];
    }
    pipes[1].Streams = (struct _HCD_STREAMS *)(PVOID)&hosts[1];
    second = (RDCU_PIPE *)(PVOID)&hosts[1];
    DrainTimeoutPipe = second;
    DrainCalls = 0;
    CHECK(XhciAdaptPipeClose(second) == RDCU_E_TIMEOUT &&
          hosts[1].Opened && pipes[1].Streams != NULL,
          "a failed close leaves the open pipe and streams owned");
    CHECK(DrainCalls == 1, "close attempted one drain");

    DrainCalls = 0;
    CHECK(XhciAdaptDevReset(handle(dev), RDCU_RESET_CYCLE) == RDCU_E_TIMEOUT &&
          hosts[0].Opened && hosts[1].Opened && !dev->Host->Absent &&
          !dev->Host->Reset, "a failed cycle leaves both pipes open");
    CHECK(DrainCalls == 2, "cycle stopped on the second pipe's timeout");
    DrainTimeoutPipe = NULL;
    free(dev);
    caseEnd();
}

int main(void)
{
    TestCore.Version = RDCU_CONTRACT_VERSION;
    TestCore.Class = RDCU_PCI_CLASS_XHCI;
    TestCore.DevControl = XhciAdaptDevControl;
    TestCore.DevControlData = XhciAdaptDevControlData;
    TestCore.DevInfo = XhciAdaptDevInfo;
    TestCore.DevPipe0 = XhciAdaptDevPipe0;
    Core = (PXHCI_CORE)calloc(1, sizeof(XHCI_CORE));
    if (Core == NULL) {
        printf("FAIL: no memory\n");
        return 1;
    }
    testPipe0();
    testInfo();
    testPresenting();
    testControl();
    testLimits();
    testDrainTimeout();
    free(Core);
    if (StrayCalls != 0) {
        printf("FAIL: %d stray calls of the configuration's stubs\n",
               StrayCalls);
        Fails++;
    }
    if (Fails != 0) {
        printf("test_xadapt_dev: %d failures\n", Fails);
        return 1;
    }
    printf("test_xadapt_dev: all passed\n");
    return 0;
}
