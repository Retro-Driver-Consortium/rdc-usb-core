/*
 * test_front.c - the front of several cores, src/common/rdcufront.c, on the
 * build host (design record 0056, step 5a; record 0057, section 8: "two
 * cores in one image, an identity with no core, a device handle reaching
 * its own core"). Five model cores, each a table of src/include/rdcucore.h
 * with members of its own that record the core's fixed number, the member
 * and every argument they were given and answer a value the case sets, so
 * that a call made through another core's table is seen: OHCI (1) and
 * EHCI (2) with every member but the firmware's record (0.25), xHCI (3) with the five members of the device
 * layer's pipes left RDCU_NULL as record 0057, section 6, has the xHCI
 * core's, and the one-transfer cancel (0.18) left out; a table of OHCI's
 * class built for another version (4), listed first, which the front must pass over; a second table of EHCI's class
 * (5), listed after EHCI's, which it must never reach. This test is the
 * image: it defines RdcuCoreList.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "rdcucore.h"

static int Failures;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { Failures++; printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); } } while (0)

/* ---- The model cores ------------------------------------------------ */

typedef struct ModelCtl {
    RDCU_CTL_HEAD   Head;
    int             Live;
} MODEL_CTL;

typedef struct ModelObj {
    RDCU_OBJ_HEAD   Head;
    int             Tag;
} MODEL_OBJ;

/* What the last member called recorded. */
static int LastCore;            /* the table's number: 1 to 5 */
static const char *LastMember;
static const void *LastHandle;
static RDCU_UPTR LastArg[4];
static int Calls;
static RDCU_STATUS Answer = RDCU_OK;
static RDCU_STATUS CreateAnswer = RDCU_OK;

static MODEL_CTL Ctls[8];
static int CtlsUsed;
static RDCU_PIPE *const ModelPipe0 = (RDCU_PIPE *)(void *)&Ctls[7];

static void Note(int core, const char *member, const void *handle,
                 RDCU_UPTR a0, RDCU_UPTR a1, RDCU_UPTR a2, RDCU_UPTR a3)
{
    LastCore = core;
    LastMember = member;
    LastHandle = handle;
    LastArg[0] = a0;
    LastArg[1] = a1;
    LastArg[2] = a2;
    LastArg[3] = a3;
    Calls++;
}

static RDCU_STATUS GiveCtl(int core, const RDCU_CORE *table, RDCU_HOST *host,
                           const RDCU_PCI_ID *id, RDCU_CTL **ctl)
{
    MODEL_CTL *c;

    Note(core, "CtlCreate", host, (RDCU_UPTR)id, (RDCU_UPTR)ctl, 0, 0);
    /* the EHCI core refuses the AMD-8111's (record 0056, G-a) */
    if (core == 2 && id->Vendor == 0x1022 && id->Device == 0x7463)
        return RDCU_E_NOT_SUPPLIED;
    if (CreateAnswer != RDCU_OK)
        return CreateAnswer;
    c = &Ctls[CtlsUsed++];
    c->Head.Core = table;
    c->Live = 1;
    *ctl = (RDCU_CTL *)(void *)&c->Head;
    return RDCU_OK;
}

/* One set of members for core N, each recording N, whatever the handle. */
#define MEMBERS(N, TABLE) \
static RDCU_STATUS Create##N(RDCU_HOST *h, const RDCU_PCI_ID *id, RDCU_CTL **c) { return GiveCtl(N, &TABLE, h, id, c); } \
static RDCU_STATUS Start##N(RDCU_CTL *c, const RDCU_START *s, RDCU_STARTED *d) { Note(N, "CtlStart", c, (RDCU_UPTR)s, (RDCU_UPTR)d, 0, 0); return Answer; } \
static RDCU_BOOL Interrupt##N(RDCU_CTL *c) { Note(N, "CtlInterrupt", c, 0, 0, 0, 0); return (RDCU_BOOL)Answer; } \
static RDCU_STATUS Delivery##N(RDCU_CTL *c, RDCU_U32 m) { Note(N, "CtlDelivery", c, m, 0, 0, 0); return Answer; } \
static void Deferred##N(RDCU_CTL *c) { Note(N, "CtlDeferred", c, 0, 0, 0, 0); } \
static RDCU_U32 Work##N(RDCU_CTL *c, RDCU_U32 *nb) { Note(N, "CtlWork", c, (RDCU_UPTR)nb, 0, 0, 0); return (RDCU_U32)Answer; } \
static RDCU_STATUS Suspend##N(RDCU_CTL *c) { Note(N, "CtlSuspend", c, 0, 0, 0, 0); return Answer; } \
static RDCU_STATUS Resume##N(RDCU_CTL *c) { Note(N, "CtlResume", c, 0, 0, 0, 0); return Answer; } \
static RDCU_BOOL Stop##N(RDCU_CTL *c, RDCU_BOOL g) { Note(N, "CtlStop", c, g, 0, 0, 0); return (RDCU_BOOL)Answer; } \
static RDCU_BOOL Halt##N(RDCU_CTL *c) { Note(N, "CtlHalt", c, 0, 0, 0, 0); return (RDCU_BOOL)Answer; } \
static void Close##N(RDCU_CTL *c) { Note(N, "CtlClose", c, 0, 0, 0, 0); } \
static void Release##N(RDCU_CTL *c) { Note(N, "CtlRelease", c, 0, 0, 0, 0); } \
static RDCU_STATUS Bios##N(RDCU_CTL *c, RDCU_U32 *o) { Note(N, "CtlBiosReturn", c, (RDCU_UPTR)o, 0, 0, 0); return Answer; } \
static void Destroy##N(RDCU_CTL *c) \
{ \
    MODEL_CTL *m = (MODEL_CTL *)(void *)c; \
    Note(N, "CtlDestroy", c, 0, 0, 0, 0); \
    m->Head.Core = RDCU_NULL; /* the core's free makes the head unreadable */ \
    m->Live = 0; \
} \
static RDCU_BOOL Shutdown##N(RDCU_CTL *c) { Note(N, "CtlShutdown", c, 0, 0, 0, 0); return (RDCU_BOOL)Answer; } \
static RDCU_STATUS Snapshot##N(RDCU_CTL *c, void *b, RDCU_SIZE mx, RDCU_SIZE *n) { Note(N, "CtlSnapshot", c, (RDCU_UPTR)b, mx, (RDCU_UPTR)n, 0); return Answer; } \
static RDCU_STATUS Submit##N(RDCU_PIPE *p, RDCU_XFER *x) { Note(N, "XferSubmit", p, (RDCU_UPTR)x, 0, 0, 0); return Answer; } \
static RDCU_U32 CancelReq##N(RDCU_PIPE *p) { Note(N, "XferCancelRequest", p, 0, 0, 0, 0); return (RDCU_U32)Answer; } \
static RDCU_STATUS Cancel##N(RDCU_PIPE *p) { Note(N, "XferCancel", p, 0, 0, 0, 0); return Answer; } \
static RDCU_U32 Control##N(RDCU_DEV *d, const RDCU_U8 *s, RDCU_U32 l, RDCU_U32 po, RDCU_U32 *b) { Note(N, "DevControl", d, (RDCU_UPTR)s, l, po, (RDCU_UPTR)b); return (RDCU_U32)Answer; } \
static RDCU_U32 ControlData##N(RDCU_DEV *d, void *b, RDCU_U32 mx) { Note(N, "DevControlData", d, (RDCU_UPTR)b, mx, 0, 0); return (RDCU_U32)Answer; } \
static RDCU_STATUS DevInfo##N(RDCU_DEV *d, RDCU_DEV_INFO *i) { Note(N, "DevInfo", d, (RDCU_UPTR)i, 0, 0, 0); return Answer; } \
static RDCU_PIPE *DevPipe0##N(RDCU_DEV *d) { Note(N, "DevPipe0", d, 0, 0, 0, 0); return ModelPipe0; }

/* The five members a core may leave RDCU_NULL (P2 to P5). */
#define PIPE_MEMBERS(N) \
static RDCU_STATUS PipeClose##N(RDCU_PIPE *p) { Note(N, "PipeClose", p, 0, 0, 0, 0); return Answer; } \
static RDCU_STATUS PipeReset##N(RDCU_PIPE *p) { Note(N, "PipeReset", p, 0, 0, 0, 0); return Answer; } \
static RDCU_STATUS PipeOpen##N(RDCU_DEV *d, const RDCU_U8 *e, RDCU_PIPE **p) { Note(N, "PipeOpen", d, (RDCU_UPTR)e, (RDCU_UPTR)p, 0, 0); return Answer; } \
static RDCU_STATUS SelectAlt##N(RDCU_DEV *d, RDCU_U32 i, RDCU_U32 a) { Note(N, "DevSelectAlt", d, i, a, 0, 0); return Answer; } \
static RDCU_STATUS DevReset##N(RDCU_DEV *d, RDCU_U32 k) { Note(N, "DevReset", d, k, 0, 0, 0); return Answer; }

/* The two members of the isochronous slice, which a core may leave
   RDCU_NULL until its own step (0.16; record 0063, question 1319). */
#define ISO_MEMBERS(N) static RDCU_STATUS CtlFrame##N(RDCU_CTL *c, RDCU_FRAME *f) { Note(N, "CtlFrame", c, (RDCU_UPTR)f, 0, 0, 0); return Answer; } static RDCU_STATUS IsoInfo##N(RDCU_PIPE *p, RDCU_ISO_INFO *i) { Note(N, "PipeIsoInfo", p, (RDCU_UPTR)i, 0, 0, 0); return Answer; }

/* The one-transfer cancel (0.18; record 0065, question 1357), which a
   table written before it leaves out, the front then answering RDCU_FALSE. */
#define ONE_MEMBER(N) static RDCU_BOOL CancelOne##N(RDCU_PIPE *p, RDCU_XFER *x) { Note(N, "XferCancelOne", p, (RDCU_UPTR)x, 0, 0, 0); return (RDCU_BOOL)Answer; } \
static RDCU_STATUS SelectConfig##N(RDCU_DEV *d, const RDCU_U8 *c, RDCU_U32 l, const RDCU_U8 *s, RDCU_U32 n) { Note(N, "DevSelectConfig", d, (RDCU_UPTR)c, l, (RDCU_UPTR)s, n); return Answer; }

static RDCU_STATUS DmaNeed(RDCU_CTL *ctl, RDCU_DMA_NEED *need)
{
    Note(1, "CtlDmaNeed", ctl, (RDCU_UPTR)need, 0, 0, 0);
    if (Answer == RDCU_OK) {
        need->Base = 17;
        need->Exact = RDCU_TRUE;
    }
    return Answer;
}

#define WHOLE(N, VER, CLS, NEED) \
    { VER, CLS, Create##N, Start##N, Interrupt##N, Delivery##N, Deferred##N, \
      Work##N, Suspend##N, Resume##N, Stop##N, Halt##N, Close##N, Release##N, \
      Bios##N, Destroy##N, Shutdown##N, Snapshot##N, Submit##N, CancelReq##N, \
      Cancel##N, PipeClose##N, PipeReset##N, Control##N, ControlData##N, \
      DevInfo##N, DevPipe0##N, PipeOpen##N, SelectAlt##N, DevReset##N, \
      0, RDCU_NULL, RDCU_NULL, CtlFrame##N, IsoInfo##N, CancelOne##N, \
      SelectConfig##N, RDCU_NULL, NEED }

extern const RDCU_CORE ModelOhci, ModelEhci, ModelXhci, ModelOld, ModelEhci2;

MEMBERS(1, ModelOhci)
PIPE_MEMBERS(1)
ISO_MEMBERS(1)
ONE_MEMBER(1)
MEMBERS(2, ModelEhci)
PIPE_MEMBERS(2)
ISO_MEMBERS(2)
ONE_MEMBER(2)
MEMBERS(3, ModelXhci)
MEMBERS(4, ModelOld)
PIPE_MEMBERS(4)
ISO_MEMBERS(4)
ONE_MEMBER(4)
MEMBERS(5, ModelEhci2)
PIPE_MEMBERS(5)
ISO_MEMBERS(5)
ONE_MEMBER(5)

const RDCU_CORE ModelOhci = WHOLE(1, RDCU_CONTRACT_VERSION, RDCU_PCI_CLASS_OHCI, DmaNeed);
const RDCU_CORE ModelEhci = WHOLE(2, RDCU_CONTRACT_VERSION, RDCU_PCI_CLASS_EHCI, RDCU_NULL);
const RDCU_CORE ModelOld = WHOLE(4, RDCU_CONTRACT_VERSION - 1, RDCU_PCI_CLASS_OHCI, RDCU_NULL);
const RDCU_CORE ModelEhci2 = WHOLE(5, RDCU_CONTRACT_VERSION, RDCU_PCI_CLASS_EHCI, RDCU_NULL);
/* xHCI: its own members, the five of P2 to P5 RDCU_NULL, and the log's
   part (0.15), the isochronous slice's two (0.16), the one-transfer
   cancel (0.18), the configuration's selection (0.23) and the firmware's
   record (0.25) none, as C89 gives a
   table written before them that leaves them out (written here, so that GCC's -Wextra has no
   initializer missing) */
const RDCU_CORE ModelXhci = {
    RDCU_CONTRACT_VERSION, RDCU_PCI_CLASS_XHCI, Create3, Start3, Interrupt3,
    Delivery3, Deferred3, Work3, Suspend3, Resume3, Stop3, Halt3, Close3,
    Release3, Bios3, Destroy3, Shutdown3, Snapshot3, Submit3, CancelReq3,
    Cancel3, RDCU_NULL, RDCU_NULL, Control3, ControlData3, DevInfo3, DevPipe03,
    RDCU_NULL, RDCU_NULL, RDCU_NULL, 0, RDCU_NULL, RDCU_NULL, RDCU_NULL, RDCU_NULL,
    RDCU_NULL, RDCU_NULL
};

/* The image's list: the stale table first, then the three, then a second
   table of EHCI's class (no UHCI core is linked). */
const RDCU_CORE *const RdcuCoreList[] = {
    &ModelOld, &ModelOhci, &ModelEhci, &ModelXhci, &ModelEhci2, RDCU_NULL
};

/* ---- Cases ---------------------------------------------------------- */

static RDCU_PCI_ID Id(RDCU_U32 vendor, RDCU_U32 device, RDCU_U32 cls)
{
    RDCU_PCI_ID id;

    id.Vendor = vendor;
    id.Device = device;
    id.Class = cls;
    id.Revision = 0;
    return id;
}

static int Called(int core, const char *member, const void *handle)
{
    return LastCore == core && LastMember != RDCU_NULL &&
           strcmp(LastMember, member) == 0 && LastHandle == handle;
}

static void Fresh(const char *name)
{
    Case = name;
    LastCore = 0;
    LastMember = RDCU_NULL;
    LastHandle = RDCU_NULL;
    Calls = 0;
    Answer = RDCU_OK;
    CreateAnswer = RDCU_OK;
}

static RDCU_CTL *Ohci, *Ehci, *Xhci;
static MODEL_OBJ OhciDev, EhciDev, XhciDev, OhciPipe, EhciPipe, XhciPipe;
static RDCU_HOST *const HostA = (RDCU_HOST *)(void *)&Ctls[6];
/* a handle the front must overwrite on its own failures */
static RDCU_CTL *const Sentinel = (RDCU_CTL *)(void *)&Ctls[5];

static void CaseCreate(void)
{
    RDCU_PCI_ID id;
    RDCU_CTL *ctl;

    Fresh("create");
    CHECK(RdcuCoreVersion() == RDCU_CONTRACT_VERSION, "the front's version");

    id = Id(0x1106, 0x3038, RDCU_PCI_CLASS_OHCI);
    ctl = RDCU_NULL;
    CHECK(RdcuCtlCreate(HostA, &id, &ctl) == RDCU_OK, "OHCI created");
    CHECK(Called(1, "CtlCreate", HostA) && LastArg[0] == (RDCU_UPTR)&id
          && LastArg[1] == (RDCU_UPTR)&ctl && Calls == 1,
          "the OHCI core's create, the stale table of OHCI's class passed over");
    CHECK(ctl != RDCU_NULL && RDCU_CTL_CORE(ctl) == &ModelOhci, "its head names its table");
    Ohci = ctl;

    Fresh("create");
    id = Id(0x8086, 0x24CD, RDCU_PCI_CLASS_EHCI);
    CHECK(RdcuCtlCreate(HostA, &id, &Ehci) == RDCU_OK && Called(2, "CtlCreate", HostA) && Calls == 1,
          "EHCI created by the first table of its class");
    CHECK(RDCU_CTL_CORE(Ehci) == &ModelEhci, "not the second table of EHCI's class");

    Fresh("create");
    id = Id(0x1033, 0x0194, RDCU_PCI_CLASS_XHCI);
    CHECK(RdcuCtlCreate(HostA, &id, &Xhci) == RDCU_OK && Called(3, "CtlCreate", HostA) && Calls == 1,
          "xHCI created");

    Fresh("an identity with no core");
    id = Id(0x8086, 0x7112, RDCU_PCI_CLASS_UHCI);
    ctl = Sentinel;
    CHECK(RdcuCtlCreate(HostA, &id, &ctl) == RDCU_E_NOT_SUPPLIED, "UHCI: no table listed");
    CHECK(Calls == 0 && ctl == RDCU_NULL, "no core called, the handle RDCU_NULL");
    id = Id(0x8086, 0x7112, 0x000C0340UL);
    ctl = Sentinel;
    CHECK(RdcuCtlCreate(HostA, &id, &ctl) == RDCU_E_NOT_SUPPLIED && Calls == 0 && ctl == RDCU_NULL,
          "a class no core serves");
    id = Id(0x8086, 0x7112, RDCU_PCI_CLASS_OHCI | 0x01000000UL);
    ctl = Sentinel;
    CHECK(RdcuCtlCreate(HostA, &id, &ctl) == RDCU_E_NOT_SUPPLIED && Calls == 0 && ctl == RDCU_NULL,
          "the whole word matched");

    Fresh("an identity its core refuses");
    id = Id(0x1022, 0x7463, RDCU_PCI_CLASS_EHCI);
    ctl = Sentinel;
    CHECK(RdcuCtlCreate(HostA, &id, &ctl) == RDCU_E_NOT_SUPPLIED, "the AMD-8111's EHCI");
    CHECK(Calls == 1 && LastCore == 2 && ctl == RDCU_NULL,
          "asked of the first EHCI table alone, the handle RDCU_NULL");

    Fresh("a create that fails");
    CreateAnswer = RDCU_E_NOMEM;
    id = Id(0x1106, 0x3038, RDCU_PCI_CLASS_OHCI);
    ctl = Sentinel;
    CHECK(RdcuCtlCreate(HostA, &id, &ctl) == RDCU_E_NOMEM && Calls == 1 && LastCore == 1,
          "the core's answer passed");
    CHECK(ctl == RDCU_NULL, "the handle RDCU_NULL before the core was asked");

    Fresh("bad arguments");
    ctl = Sentinel;
    CHECK(RdcuCtlCreate(HostA, RDCU_NULL, &ctl) == RDCU_E_PARAM && Calls == 0, "no identity");
    CHECK(ctl == RDCU_NULL, "the handle RDCU_NULL");
    CHECK(RdcuCtlCreate(HostA, &id, RDCU_NULL) == RDCU_E_PARAM && Calls == 0, "no place for the handle");
}

static void CaseController(RDCU_CTL *ctl, int core)
{
    RDCU_START start;
    RDCU_STARTED started;
    RDCU_U32 nb = 0, outcome = 0;
    RDCU_SIZE bytes = 0;
    char buf[4];

    Fresh(core == 1 ? "OHCI's controller entries" : core == 2 ? "EHCI's controller entries"
          : "xHCI's controller entries");
    Answer = (RDCU_STATUS)(-40 - core);
    CHECK(RdcuCtlStart(ctl, &start, &started) == Answer && Called(core, "CtlStart", ctl)
          && LastArg[0] == (RDCU_UPTR)&start && LastArg[1] == (RDCU_UPTR)&started, "start");
    CHECK(RdcuCtlInterrupt(ctl) == (RDCU_BOOL)Answer && Called(core, "CtlInterrupt", ctl), "interrupt");
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_MESSAGE) == Answer && Called(core, "CtlDelivery", ctl)
          && LastArg[0] == RDCU_IRQ_MESSAGE, "delivery");
    RdcuCtlDeferred(ctl);
    CHECK(Called(core, "CtlDeferred", ctl), "deferred");
    CHECK(RdcuCtlWork(ctl, &nb) == (RDCU_U32)Answer && Called(core, "CtlWork", ctl)
          && LastArg[0] == (RDCU_UPTR)&nb, "work");
    CHECK(RdcuCtlSuspend(ctl) == Answer && Called(core, "CtlSuspend", ctl), "suspend");
    CHECK(RdcuCtlResume(ctl) == Answer && Called(core, "CtlResume", ctl), "resume");
    CHECK(RdcuCtlStop(ctl, RDCU_TRUE) == (RDCU_BOOL)Answer && Called(core, "CtlStop", ctl)
          && LastArg[0] == RDCU_TRUE, "stop");
    CHECK(RdcuCtlHalt(ctl) == (RDCU_BOOL)Answer && Called(core, "CtlHalt", ctl), "halt");
    RdcuCtlClose(ctl);
    CHECK(Called(core, "CtlClose", ctl), "close");
    RdcuCtlRelease(ctl);
    CHECK(Called(core, "CtlRelease", ctl), "release");
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == Answer && Called(core, "CtlBiosReturn", ctl)
          && LastArg[0] == (RDCU_UPTR)&outcome, "hand-back");
    CHECK(RdcuCtlShutdown(ctl) == (RDCU_BOOL)Answer && Called(core, "CtlShutdown", ctl), "shutdown");
    CHECK(RdcuCtlSnapshot(ctl, buf, sizeof(buf), &bytes) == Answer && Called(core, "CtlSnapshot", ctl)
          && LastArg[0] == (RDCU_UPTR)buf && LastArg[1] == sizeof(buf) && LastArg[2] == (RDCU_UPTR)&bytes,
          "snapshot");
    CHECK(Calls == 14, "one call of the core for each entry");
}

/* The isochronous slice's entries (0.16; record 0063, section 4.5): each
   through its own core's member, or RDCU_E_NOT_SUPPLIED with no call where
   the table leaves it out. */
static void CaseIso(void)
{
    RDCU_FRAME frame;
    RDCU_ISO_INFO info;
    RDCU_CTL *ctls[3];
    MODEL_OBJ *pipes[3];
    int core;

    ctls[0] = Ohci; ctls[1] = Ehci; ctls[2] = Xhci;
    pipes[0] = &OhciPipe; pipes[1] = &EhciPipe; pipes[2] = &XhciPipe;
    for (core = 1; core <= 3; core++) {
        RDCU_PIPE *pipe = (RDCU_PIPE *)(void *)pipes[core - 1];

        Fresh(core == 1 ? "OHCI's isochronous entries" : core == 2 ? "EHCI's isochronous entries"
              : "xHCI's isochronous entries, left out");
        Answer = (RDCU_STATUS)(-60 - core);
        frame.Frame = 0x1234;
        info.Frame = 0x5678;
        if (core != 3) {
            CHECK(RdcuCtlFrame(ctls[core - 1], &frame) == Answer && Called(core, "CtlFrame", ctls[core - 1])
                  && LastArg[0] == (RDCU_UPTR)&frame, "the frame");
            CHECK(RdcuPipeIsoInfo(pipe, &info) == Answer && Called(core, "PipeIsoInfo", pipe)
                  && LastArg[0] == (RDCU_UPTR)&info, "the pipe's limits");
            CHECK(Calls == 2, "one call each");
        } else {
            CHECK(RdcuCtlFrame(ctls[2], &frame) == RDCU_E_NOT_SUPPLIED, "the frame not supplied");
            CHECK(RdcuPipeIsoInfo(pipe, &info) == RDCU_E_NOT_SUPPLIED, "the limits not supplied");
            CHECK(Calls == 0 && frame.Frame == 0x1234 && info.Frame == 0x5678,
                  "no core called, nothing written");
        }
    }
}

static void CaseDevicesAndPipes(void)
{
    static const RDCU_U8 setup[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    MODEL_OBJ *devs[3];
    MODEL_OBJ *pipes[3];
    RDCU_DEV_INFO info;
    RDCU_XFER xfer;
    RDCU_PIPE *opened = RDCU_NULL;
    RDCU_U32 got = 0;
    char buf[4];
    int core;

    OhciDev.Head.Ctl = Ohci;
    EhciDev.Head.Ctl = Ehci;
    XhciDev.Head.Ctl = Xhci;
    OhciPipe.Head.Ctl = Ohci;
    EhciPipe.Head.Ctl = Ehci;
    XhciPipe.Head.Ctl = Xhci;
    devs[0] = &OhciDev; devs[1] = &EhciDev; devs[2] = &XhciDev;
    pipes[0] = &OhciPipe; pipes[1] = &EhciPipe; pipes[2] = &XhciPipe;

    for (core = 1; core <= 3; core++) {
        RDCU_DEV *dev = (RDCU_DEV *)(void *)devs[core - 1];
        RDCU_PIPE *pipe = (RDCU_PIPE *)(void *)pipes[core - 1];

        Fresh(core == 1 ? "a device and a pipe of OHCI" : core == 2 ? "a device and a pipe of EHCI"
              : "a device and a pipe of xHCI, five members RDCU_NULL");
        Answer = (RDCU_STATUS)(-50 - core);
        CHECK(RdcuXferSubmit(pipe, &xfer) == Answer && Called(core, "XferSubmit", pipe)
              && LastArg[0] == (RDCU_UPTR)&xfer, "submit");
        CHECK(RdcuXferCancelRequest(pipe) == (RDCU_U32)Answer && Called(core, "XferCancelRequest", pipe),
              "cancel, the request form");
        CHECK(RdcuXferCancel(pipe) == Answer && Called(core, "XferCancel", pipe), "cancel, the work form");
        CHECK(RdcuDevControl(dev, setup, 18, RDCU_CTL_POLICY_WITHDRAW, &got) == (RDCU_U32)Answer
              && Called(core, "DevControl", dev) && LastArg[0] == (RDCU_UPTR)setup && LastArg[1] == 18
              && LastArg[2] == RDCU_CTL_POLICY_WITHDRAW && LastArg[3] == (RDCU_UPTR)&got, "control");
        CHECK(RdcuDevControlData(dev, buf, 3) == (RDCU_U32)Answer && Called(core, "DevControlData", dev)
              && LastArg[0] == (RDCU_UPTR)buf && LastArg[1] == 3, "control's data");
        CHECK(RdcuDevInfo(dev, &info) == Answer && Called(core, "DevInfo", dev)
              && LastArg[0] == (RDCU_UPTR)&info, "information");
        CHECK(RdcuDevPipe0(dev) == ModelPipe0 && Called(core, "DevPipe0", dev), "the default pipe");
        CHECK(Calls == 7, "one call of the core for each entry");

        Calls = 0;
        LastCore = 0;
        if (core != 3) {
            CHECK(RdcuPipeOpen(dev, setup, &opened) == Answer && Called(core, "PipeOpen", dev)
                  && LastArg[0] == (RDCU_UPTR)setup && LastArg[1] == (RDCU_UPTR)&opened, "open");
            CHECK(RdcuPipeClose(pipe) == Answer && Called(core, "PipeClose", pipe), "close");
            CHECK(RdcuDevSelectAlt(dev, 2, 1) == Answer && Called(core, "DevSelectAlt", dev)
                  && LastArg[0] == 2 && LastArg[1] == 1, "select");
            CHECK(RdcuPipeReset(pipe) == Answer && Called(core, "PipeReset", pipe), "pipe reset");
            CHECK(RdcuDevReset(dev, RDCU_RESET_CYCLE) == Answer && Called(core, "DevReset", dev)
                  && LastArg[0] == RDCU_RESET_CYCLE, "device reset");
            CHECK(RdcuXferCancelOne(pipe, &xfer) == (RDCU_BOOL)Answer && Called(core, "XferCancelOne", pipe)
                  && LastArg[0] == (RDCU_UPTR)&xfer, "cancel, one transfer (0.18)");
            CHECK(RdcuDevSelectConfig(dev, setup, 9, setup + 1, 2) == Answer && Called(core, "DevSelectConfig", dev)
                  && LastArg[0] == (RDCU_UPTR)setup && LastArg[1] == 9 && LastArg[2] == (RDCU_UPTR)(setup + 1)
                  && LastArg[3] == 2, "select a configuration (0.23)");
            CHECK(Calls == 7, "one call each");
        } else {
            CHECK(RdcuPipeOpen(dev, setup, &opened) == RDCU_E_NOT_SUPPLIED, "open not supplied");
            CHECK(RdcuPipeClose(pipe) == RDCU_E_NOT_SUPPLIED, "close not supplied");
            CHECK(RdcuDevSelectAlt(dev, 2, 1) == RDCU_E_NOT_SUPPLIED, "select not supplied");
            CHECK(RdcuPipeReset(pipe) == RDCU_E_NOT_SUPPLIED, "pipe reset not supplied");
            CHECK(RdcuDevReset(dev, RDCU_RESET_PORT) == RDCU_E_NOT_SUPPLIED, "device reset not supplied");
            CHECK(RdcuXferCancelOne(pipe, &xfer) == RDCU_FALSE, "the one-transfer cancel left out: nothing marked");
            CHECK(RdcuDevSelectConfig(dev, setup, 9, RDCU_NULL, 0) == RDCU_E_NOT_SUPPLIED,
                  "the configuration's selection left out: not supplied");
            CHECK(Calls == 0 && opened == RDCU_NULL, "no core called, nothing given");
        }
    }
}

static void CaseDestroy(void)
{
    Fresh("destroy");
    RdcuCtlDestroy(Ehci);
    CHECK(Called(2, "CtlDestroy", Ehci) && Calls == 1, "the core's destroy");
    CHECK(((MODEL_CTL *)(void *)Ehci)->Live == 0, "the core freed its state");
    Fresh("destroy");
    RdcuCtlDestroy(Ohci);
    CHECK(Called(1, "CtlDestroy", Ohci) && Calls == 1, "the other controller's own core");
    Fresh("destroy");
    RdcuCtlDestroy(Xhci);
    CHECK(Called(3, "CtlDestroy", Xhci) && Calls == 1, "xHCI's");
}

static void CaseDmaNeed(void)
{
    RDCU_DMA_NEED need;

    Fresh("record 0116: DMA need");
    memset(&need, 0, sizeof(need));
    CHECK(RdcuCoreVersion() == 50, "contract minor is 50");
    CHECK(RdcuCtlDmaNeed(Ohci, &need) == RDCU_OK && need.Base == 17 &&
          need.Exact && Called(1, "CtlDmaNeed", Ohci) &&
          LastArg[0] == (RDCU_UPTR)&need, "front passes DMA query to owning core");
    Answer = RDCU_E_GONE;
    CHECK(RdcuCtlDmaNeed(Ohci, &need) == RDCU_E_GONE && need.Base == 17,
          "front passes through removal");
    CHECK(RdcuCtlDmaNeed(Ohci, RDCU_NULL) == RDCU_E_PARAM &&
          RdcuCtlDmaNeed(RDCU_NULL, &need) == RDCU_E_PARAM && Calls == 2,
          "null arguments never reach the hook");
    CHECK(RdcuCtlDmaNeed(Xhci, &need) == RDCU_OK && !need.Exact &&
          need.Base > 1023 && need.Align == 0x10000UL &&
          need.Boundary == 0x80000000UL && Calls == 2,
          "missing hook uses conservative xHCI need including scratchpads");
    CHECK(RdcuCtlDmaNeed(Ehci, &need) == RDCU_OK && !need.Exact &&
          need.Base > 0 && need.Base < 1023 && need.PerDevice >= 32 &&
          need.Align == 0x10000UL && need.Boundary == 0x10000UL && Calls == 2,
          "missing hook uses the legacy controller bound");
}

int main(void)
{
    CaseCreate();
    CaseController(Ohci, 1);
    CaseController(Ehci, 2);
    CaseController(Xhci, 3);
    CaseDevicesAndPipes();
    CaseIso();
    CaseDmaNeed();
    Fresh("record 0073: a table without CtlBiosRecord");
    CHECK(RdcuCtlBiosRecord(Xhci, RDCU_NULL) == RDCU_E_NOT_SUPPLIED,
          "the firmware record entry left out: not supplied");
    CaseDestroy();
    if (Failures != 0) {
        printf("test_front: %d of %d checks failed\n", Failures, Checks);
        return 1;
    }
    printf("test_front: all %d checks passed\n", Checks);
    return 0;
}
