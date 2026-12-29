/*
 * test_xhci_adapt.c - host test of the xHCI core's adapter to the host
 * contract, step 1 (design record 0061, sections 3 to 5, 7 and 8), on the
 * fake host (fakehost.c), through the front (src/common/rdcufront.c), with
 * the core's own state (src/xhci/xhci_core.c):
 *
 * - the create: the handle's head reads &RdcuCoreXhci, the core's Host is
 *   the host's RDCU_HOST and the register finds the object from it; a
 *   refusal of the memory service, for the object or for the core's state,
 *   answered RDCU_E_NOMEM with nothing kept, the handle RDCU_NULL and the
 *   register's entry free; a second create for the same host refused, the
 *   first kept; every entry taken, RDCU_E_NOMEM;
 * - the register: a reservation that loses to another creator who
 *   published the entry between the read and the exchange leaves that
 *   entry's live word as the other wrote it and takes the next entry; a
 *   lookup passing over an entry being withdrawn;
 * - the heads: a device record laid out as the core lays it out
 *   (hcdDeviceNew), its host part's head set by HcdIoPipeInitEp0 naming
 *   the controller's handle, its default pipe's host part's head too, the
 *   pipe's records free and each with its own host part; a pipe laid out
 *   by HcdPipeHostBytes and HcdPipeHostInit, isochronous and not, its
 *   packet lists inside its allocation;
 * - way 1: the memory on the contract's (RdcuSvcMemAlloc, given back by
 *   XhciMemFree), the tolerance clock from the core's own word, the fine
 *   count and a stamp of zero taken as one, the wait, the five
 *   presentation upcalls with the absence's ticket and the inverse
 *   polarity of HcdDevicePdoExists; the dormant keep leaving the presence
 *   word, so that a device the host kept and one it did not are both told
 *   absent after it, the first answered 0 (contract 0.21);
 * - the members not built answering as refused, through the front;
 * - the destroy: the object and the core's state given back, the entry
 *   free and taken again by the next create;
 * - no service called where the fake host forbids it (a memory service
 *   with the controller lock held among them).
 *
 * Step 2 (record 0061, section 6; section 8's step 2 cases), with the
 * core's pipe engine (xhci_xferio.c), its stop's hold (xhci_ctl.c), the
 * pure units they call and record 0038's helper linked, on a fake ring
 * (the engine's queue kept here, each TD's list recorded) and a fake
 * configuration's abort made of the engine's own pause, mark, drain,
 * wait and resume; the rest of the core's calls are xadapt_rest.c's
 * counting stubs, none of which may be called:
 * - a bulk transfer with Pages, one longer than a chunk (its second chunk
 *   planned and made by the completion pass), one with DevAddr unaligned,
 *   a control transfer and one of no bytes, each made into its list,
 *   published and completed through the deferred entry with Status,
 *   Actual and Context the transfer's, the callback given a copy;
 * - a transfer that waits for a record, started by the release; the
 *   refused submits, none running a callback;
 * - the cancel: the work form ending every marked transfer before it
 *   returns; the set fixed at the cutoff, a transfer submitted during the
 *   hardware part gated and started after it; a marked callback that
 *   submits again; a callback still running while the work form waits,
 *   its node still listed; waiting transfers ended by the adapter; the
 *   request form, its hardware part run by the work entry; two
 *   overlapping cancels, the second's set holding one the first's does
 *   not; the hardware part failing; the work form ended by the cancel
 *   word; a hold made while the hardware part's wait runs, the wait then
 *   ending; a pipe's teardown waiting out a callback, and a pipe's last
 *   drain taking its gated transfers and dropping an owed hardware part;
 * - every callback in deferred context: the core's work paths ask a
 *   deferred run, and only the stop's own work context (StopWork) runs the
 *   gate itself; the fake host's waits run the deferred entry, as a host
 *   with no thread does;
 * - the completion gate: a run while another holds it owed, not run; a
 *   pass asked from inside a callback owed and run once; a request that
 *   arrives as the holder lets the gate go (the fake host's unlock hook)
 *   run; the kept notices inside the gate; the kept end waiting for the
 *   gate and running what was owed meanwhile;
 * - an unproven halt's hold: a Pages transfer held and told kept, a
 *   DevAddr one retired once, its TD off the queue, its callback run; the
 *   transfers no record carries, waiting or gated, ended gone and an owed
 *   hardware part dropped (HcdCfgFailDevice);
 * - a callback that frees its transfer, one that submits the same
 *   storage again; the register: a lookup while another controller is
 *   destroyed and its entry reused.
 *
 * Step 3, its second part (record 0061, "Step 3 as built: its second
 * part"), on xadapt_life.c's register model and fakes: the suspend's order
 * (the poller revoked, the quirk, the core's suspend), its words and the
 * work entry told unpowered; a restoring resume, a reinitializing one with
 * the keep left to the work entry, a failed one into the core's recovery,
 * a terminal not resumed, and the refusals; the shutdown's latch and its
 * quirks' verdicts; the halt's one write, its bound, its keep told once and
 * all ones; the delivery's moves both ways inside the interrupt's
 * exclusion, the interrupt entry answering none after a move to polling;
 * the hand-back's reset before its one offer, the Command register put
 * back, the outcomes, a reset that does not complete and is tried again,
 * and each refusal; the snapshot; and the second part's host names.
 *
 * Record 0065 (the xHCI part, contract 0.18): the one-transfer cancel on a
 * record, a waiting and a gated transfer and a held record; the
 * isochronous packets' exact USBD statuses at the ending step and the
 * adapter's own end; the handles' records. The features off, split into
 * src/xhci/xhci_adapt_off.c, are included beside the adapter (by
 * XHCI_ADAPT_OFF_SRC for an altered copy).
 *
 * Record 0075: root ports marked after a successful contract-only start,
 * without a settle request, one wake, and the lock released; failed starts
 * leave the root hub not started and ask no wake (the bitmap stays clear
 * because the lifecycle model's HcdEnumInit is a stub), a restart marks
 * again, and a host of the part leaves enumeration to its own root hub.
 *
 * The file under test is included by XHCI_ADAPT_SRC when it is defined,
 * so that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rdcuhost.h"
#define XHCI_FLAVOUR_QEMU
#include "rdcuxhc.h"
#undef XHCI_FLAVOUR_QEMU
#include "xhci_msg4ctl.h"

#include "fakehost.h"
#include "rdcupsw.h"
#include "xadapt_life.h"
#ifdef XHCI_ADAPT_SRC
#include XHCI_ADAPT_SRC
#else
#ifndef XHCI_ADAPT_C_PATH
#define XHCI_ADAPT_C_PATH "../../src/xhci/xhci_adapt.c"
#endif
#include XHCI_ADAPT_C_PATH
#endif
/* The features off, split out of the adapter (record 0065, question 1356),
 * included the same way by XHCI_ADAPT_OFF_SRC. */
/* Record 0068: mode 4's bar and loss as a host with mode 4 answers them,
 * the off unit's answers taken under other names, so that the deferred
 * entry's re-arm can be read barred and the resume's terminal lost. */
#define HcdCtlStartSettings XoffCtlStartSettings
#define HcdCtlMsg4Barred xadaptOffMsg4Barred
#define HcdCtlMsg4Lost xadaptOffMsg4Lost
#define HcdSuspDelay xadaptOffSuspDelay
#define XHCI_FLAVOUR_QEMU
#ifdef XHCI_ADAPT_OFF_SRC
#include XHCI_ADAPT_OFF_SRC
#else
#include "../../src/xhci/xhci_adapt_off.c"
#endif
#undef XHCI_FLAVOUR_QEMU
#undef HcdCtlStartSettings
#undef HcdCtlMsg4Barred
#undef HcdCtlMsg4Lost
#undef HcdSuspDelay

static ULONG SuspDelays;
static ULONG SuspDelayMs;

void HcdSuspDelay(RDCU_HOST *host, RDCU_U32 ms)
{
    if (host->Cancel == RDCU_CANCEL_NONE) {
        xadaptOffSuspDelay(host, ms);
        return;
    }
    SuspDelays++;
    SuspDelayMs += ms;
    RdcuSvcStall(ms * 1000);
}

static ULONG TestHostPart;
static ULONG SettingsRootBefore;
static ULONG SettingsRemovalBefore;
static ULONG SettingsPollClosed;
static ULONG SettingsPollPreserved;
extern ULONG LifeRootAtInit;
extern ULONG LifeBmeAtInit;
extern ULONG LifeResumeBmeAtEntry;
extern ULONG LifeResumeBmeReadback;
extern const char *XaBmeNote;
extern unsigned long XaBmeValue;
extern unsigned long XaBmeNotes;
static void retrySetupCheck(PXHCI_CORE core);

VOID HcdCtlStartSettings(struct _HCD_CONTROLLER *hc, const RDCU_START *start)
{
    PXHCI_ADAPT_CTL obj = XhciAdaptFind((RDCU_HOST *)(PVOID)hc);

    SettingsRootBefore = obj->RootPortsAtStart;
    SettingsRemovalBefore = obj->RemovalNotSignalled;
    SettingsPollClosed = obj->Core->Poll.State == XHCI_POLL_S_CLOSED;
    SettingsPollPreserved = obj->Core->Poll.WatchPairs;
    XoffCtlStartSettings(hc, start);
    retrySetupCheck(obj->Core);
    /* This models a host whose settings do not write the word. */
    if (TestHostPart) {
        obj->RootPortsAtStart = 0;
        obj->RemovalNotSignalled = SettingsRemovalBefore;
    }
}

/* xadapt_rest.c's two kept notes (design record 0072, section 8) */
extern unsigned long XaStrandedNotes;
extern unsigned long XaStrandedValue;
extern unsigned long XaCommonPaNotes;
extern unsigned long XaCommonPaValue;

/* A little-endian word of a snapshot image (design record 0072) */
static ULONG SnapW(const UCHAR *b, ULONG off)
{
    return (ULONG)b[off] | ((ULONG)b[off + 1] << 8) | ((ULONG)b[off + 2] << 16) | ((ULONG)b[off + 3] << 24);
}

static ULONG TestMsg4Barred;
static ULONG TestMsg4Lost;

ULONG HcdCtlMsg4Barred(struct _HCD_CONTROLLER *hc)
{
    return TestMsg4Barred ? 1UL : xadaptOffMsg4Barred(hc);
}

ULONG HcdCtlMsg4Lost(struct _HCD_CONTROLLER *hc)
{
    return TestMsg4Lost ? 1UL : xadaptOffMsg4Lost(hc);
}

const RDCU_CORE *const RdcuCoreList[] = { &RdcuCoreXhci, RDCU_NULL };

static int Fails;
static unsigned long Checks;
extern unsigned long XaUndecodedNotes;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* Work, start serialized, no lock held; absent settings use core policy. */
static void retrySetupCheck(PXHCI_CORE core)
{
    CHECK(core->Hc.Retry.Value == 5 &&
          core->Hc.Retry.State == XHCI_RETRY_WATCHING,
          "absent retry setting initializes the core policy");
}

static RDCU_HOST HostA;
static RDCU_HOST HostB;
static RDCU_PCI_ID IdX;

/* xadapt_rest.c's count of the stubs called. */
extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;

static void step2Reset(void);

extern int DevrestCycleAlones;    /* xadapt_devrest.c */

static void caseStart(const char *name)
{
    Case = name;
#ifdef XA_TRACE
    printf("case %s\n", name);
    fflush(stdout);
#endif
    TestHostPart = 0;
    SettingsRootBefore = SettingsRemovalBefore = 0;
    RestStrayCalls = 0;
    XaUndecodedNotes = 0;
    step2Reset();
    LifeReset();
    FhReset();
    FhHostInit(&HostA);
    FhHostInit(&HostB);
    FhSetContext(FH_CTX_WORK);
    memset(&IdX, 0, sizeof(IdX));
    IdX.Class = RDCU_PCI_CLASS_XHCI;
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
    if (RestStrayCalls != 0) {
        printf("FAIL %s: %lu stray calls, the last %s\n", Case,
               RestStrayCalls, RestStrayLast);
        Fails++;
    }
    if (LifeContextBad != 0) {
        printf("FAIL %s: %lu calls of the core's sequence outside their "
               "context\n", Case, LifeContextBad);
        Fails++;
    }
}

static RDCU_CTL *create(RDCU_HOST *host)
{
    RDCU_CTL *ctl;

    ctl = (RDCU_CTL *)1;
    CHECK(RdcuCtlCreate(host, &IdX, &ctl) == RDCU_OK, "create answers OK");
    return ctl;
}

/* A device record as hcdDeviceNew lays it out (xhci_enumctl.c). */
static PHCD_USB_DEVICE devNew(RDCU_HOST *host)
{
    PHCD_USB_DEVICE dev;
    ULONG bytes;

    bytes = (ULONG)sizeof(HCD_USB_DEVICE) + HcdDeviceHostBytes();
    dev = (PHCD_USB_DEVICE)RdcuSvcMemAlloc(bytes);
    if (dev == NULL) {
        return NULL;
    }
    dev->Host = (struct _HCD_DEVICE_HOST *)(dev + 1);
    dev->Controller = (struct _HCD_CONTROLLER *)(PVOID)host;
    HcdIoPipeInitEp0(dev);
    return dev;
}

/* ---- The create and the destroy ------------------------------------- */

static void testCreate(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    int live;

    caseStart("create");
    ctl = create(&HostA);
    CHECK(ctl != RDCU_NULL, "a handle given");
    CHECK(RDCU_CTL_CORE(ctl) == &RdcuCoreXhci, "the head names the xHCI table");
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    CHECK(obj->Host == &HostA, "the object keeps the host");
    CHECK(obj->Core != NULL && obj->Core->Host == (PVOID)&HostA,
          "the core's Host is the host's handle");
    CHECK(XhciAdaptFind(&HostA) == obj, "the register finds the object");
    CHECK(XhciAdaptFind(&HostB) == NULL, "no object for another host");
    CHECK(obj->Id.Class == RDCU_PCI_CLASS_XHCI, "the identity kept");
    CHECK(FhMemLive == 2, "the object and the core's state allocated");
    RdcuCtlDestroy(ctl);
    CHECK(FhMemLive == 0, "the destroy gives both back");
    CHECK(XhciAdaptFind(&HostA) == NULL, "the entry withdrawn");
    CHECK(xhciAdaptReg[0].Claim == 0 && xhciAdaptReg[0].Live == 0,
          "the entry free");
    caseEnd();

    caseStart("create: no memory for the object");
    FhMemFailAt = 1;
    ctl = (RDCU_CTL *)1;
    CHECK(RdcuCtlCreate(&HostA, &IdX, &ctl) == RDCU_E_NOMEM, "RDCU_E_NOMEM");
    CHECK(ctl == RDCU_NULL, "the handle RDCU_NULL");
    CHECK(FhMemLive == 0, "nothing kept");
    CHECK(XhciAdaptFind(&HostA) == NULL, "no entry");
    caseEnd();

    caseStart("create: no memory for the core's state");
    FhMemFailAt = 2;
    ctl = (RDCU_CTL *)1;
    CHECK(RdcuCtlCreate(&HostA, &IdX, &ctl) == RDCU_E_NOMEM, "RDCU_E_NOMEM");
    CHECK(ctl == RDCU_NULL, "the handle RDCU_NULL");
    CHECK(FhMemLive == 0, "nothing kept");
    CHECK(xhciAdaptReg[0].Claim == 0 && xhciAdaptReg[0].Live == 0,
          "the entry given back");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    CHECK(obj != NULL && obj->Entry == 0,
          "a later create succeeds and takes the entry given back");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("create: a second for the same host");
    ctl = create(&HostA);
    {
        RDCU_CTL *second = (RDCU_CTL *)1;
        live = FhMemLive;
        CHECK(RdcuCtlCreate(&HostA, &IdX, &second) == RDCU_E_PARAM,
              "the second refused");
        CHECK(second == RDCU_NULL, "its handle RDCU_NULL");
        CHECK(FhMemLive == live, "nothing of the second kept");
        CHECK(XhciAdaptFind(&HostA) == (PXHCI_ADAPT_CTL)(PVOID)ctl,
              "the first still found");
        CHECK(xhciAdaptReg[1].Claim == 0 && xhciAdaptReg[1].Live == 0,
              "the second's entry free");
    }
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("create: every entry taken");
    {
        static RDCU_HOST hosts[XHCI_ADAPT_MAX + 1];
        RDCU_CTL *ctls[XHCI_ADAPT_MAX];
        RDCU_CTL *more;
        ULONG i;

        for (i = 0; i <= XHCI_ADAPT_MAX; i++) {
            FhHostInit(&hosts[i]);
        }
        for (i = 0; i < XHCI_ADAPT_MAX; i++) {
            ctls[i] = create(&hosts[i]);
        }
        live = FhMemLive;
        more = (RDCU_CTL *)1;
        CHECK(RdcuCtlCreate(&hosts[XHCI_ADAPT_MAX], &IdX, &more) == RDCU_E_NOMEM,
              "no entry: RDCU_E_NOMEM");
        CHECK(more == RDCU_NULL && FhMemLive == live, "nothing kept");
        for (i = 0; i < XHCI_ADAPT_MAX; i++) {
            CHECK(XhciAdaptFind(&hosts[i]) == (PXHCI_ADAPT_CTL)(PVOID)ctls[i],
                  "each found");
        }
        for (i = 0; i < XHCI_ADAPT_MAX; i++) {
            RdcuCtlDestroy(ctls[i]);
        }
        CHECK(FhMemLive == 0, "all given back");
    }
    caseEnd();
}

/* ---- The register's races ------------------------------------------- */

static int HookFired;

/* Another creator claims and publishes entry 0 for HostB between this
 * creator's read of its claim word and its exchange. */
static void raceHook(volatile RDCU_U32 *p, RDCU_U32 value, void *context)
{
    (void)context;
    if (!HookFired && p == &xhciAdaptReg[0].Claim && value == 1) {
        HookFired = 1;
        xhciAdaptReg[0].Claim = 1;
        xhciAdaptReg[0].Host = &HostB;
        xhciAdaptReg[0].Obj = (PXHCI_ADAPT_CTL)(PVOID)&HostB;
        xhciAdaptReg[0].Live = 1;
    }
}

static void testRace(void)
{
    RDCU_CTL *ctl;

    caseStart("register: a reservation lost after another published");
    HookFired = 0;
    FhXchgHook = raceHook;
    ctl = create(&HostA);
    FhXchgHook = (FH_XCHG_HOOK)0;
    CHECK(HookFired, "the race was made");
    CHECK(((PXHCI_ADAPT_CTL)(PVOID)ctl)->Entry == 1, "the next entry taken");
    CHECK(xhciAdaptReg[0].Live == 1 && xhciAdaptReg[0].Host == &HostB,
          "the other's entry left live as it wrote it");
    CHECK(XhciAdaptFind(&HostB) == (PXHCI_ADAPT_CTL)(PVOID)&HostB,
          "the other still found");
    CHECK(XhciAdaptFind(&HostA) == (PXHCI_ADAPT_CTL)(PVOID)ctl,
          "this one found");
    RdcuCtlDestroy(ctl);
    xhciAdaptReg[0].Live = 0;
    xhciAdaptReg[0].Host = NULL;
    xhciAdaptReg[0].Obj = NULL;
    xhciAdaptReg[0].Claim = 0;
    caseEnd();

    caseStart("register: a lookup past an entry withdrawn");
    ctl = create(&HostA);
    {
        RDCU_CTL *b = create(&HostB);
        /* B's entry half withdrawn: not live, its host not yet cleared. */
        xhciAdaptReg[((PXHCI_ADAPT_CTL)(PVOID)b)->Entry].Live = 0;
        CHECK(XhciAdaptFind(&HostB) == NULL, "a withdrawn entry not matched");
        CHECK(XhciAdaptFind(&HostA) == (PXHCI_ADAPT_CTL)(PVOID)ctl,
              "the live one still found");
        xhciAdaptReg[((PXHCI_ADAPT_CTL)(PVOID)b)->Entry].Live = 1;
        RdcuCtlDestroy(b);
    }
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* ---- The heads and the host parts ----------------------------------- */

static void testHeads(void)
{
    RDCU_CTL *ctl;
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    PHCD_PIPE_HOST ph;
    ULONG i;
    ULONG bytes;
    PUCHAR end;

    caseStart("heads: a device and its default pipe");
    ctl = create(&HostA);
    dev = devNew(&HostA);
    CHECK(dev != NULL, "the device laid out");
    CHECK(RDCU_DEV_CTL((RDCU_DEV *)(PVOID)dev->Host) == ctl,
          "the device's handle names its controller");
    CHECK(dev->Host->Dev == dev, "the host part names its record");
    pipe = &dev->Ep0Pipe;
    ph = pipe->Host;
    CHECK(ph != NULL && RDCU_PIPE_CTL((RDCU_PIPE *)(PVOID)ph) == ctl,
          "the default pipe's handle names its controller");
    CHECK(ph->Pipe == pipe, "the pipe's host part names its pipe");
    CHECK(pipe->Device == dev && pipe->XferCount == HCD_PIPE_XFERS,
          "the pipe's device and records");
    CHECK(pipe->Dci == 1 && pipe->TransferType == XHCI_PIPE_XFER_CONTROL,
          "the default pipe's endpoint");
    CHECK(pipe->Ring == &dev->Ep0 && pipe->Queue == &dev->Ep0Queue,
          "the device's own ring and queue");
    CHECK(pipe->Signature == XHCI_ADAPT_PIPE_SIGNATURE, "the signature");
    CHECK(pipe->ReserveSlab == 0xFFFFFFFFUL, "no slab reserved");
    end = (PUCHAR)dev + sizeof(HCD_USB_DEVICE) + HcdDeviceHostBytes();
    CHECK((PUCHAR)(ph + 1) == end, "the default pipe's part ends the allocation");
    for (i = 0; i < HCD_PIPE_XFERS; i++) {
        CHECK(pipe->Xfers[i].State == HCD_XFER_FREE, "each record free");
        CHECK(pipe->Xfers[i].Pipe == pipe, "each record's pipe");
        CHECK(pipe->Xfers[i].Host == &XHCI_ADAPT_EP0_HOSTS(dev)[i],
              "each record's own host part");
        CHECK(pipe->Xfers[i].Client == NULL, "no transfer");
    }
    XhciMemFree(dev);
    RdcuCtlDestroy(ctl);
    CHECK(FhMemLive == 0, "all given back");
    caseEnd();

    caseStart("heads: an isochronous pipe");
    bytes = XhciPipeRecordBytes(HCD_ISO_PIPE_XFERS) +
            HcdPipeHostBytes(HCD_ISO_PIPE_XFERS, 1);
    ctl = create(&HostA);
    dev = devNew(&HostA);
    pipe = (PHCD_PIPE)RdcuSvcMemAlloc(bytes);
    CHECK(pipe != NULL, "allocated");
    HcdPipeHostInit(pipe, dev, HCD_ISO_PIPE_XFERS, 1);
    ph = pipe->Host;
    CHECK(RDCU_PIPE_CTL((RDCU_PIPE *)(PVOID)ph) == ctl, "the pipe's head");
    CHECK(pipe->XferCount == HCD_ISO_PIPE_XFERS, "its records");
    end = (PUCHAR)pipe + bytes;
    for (i = 0; i < HCD_ISO_PIPE_XFERS; i++) {
        PHCD_XFER_HOST xh = pipe->Xfers[i].Host;
        CHECK((PUCHAR)xh->IsoPackets >= (PUCHAR)(ph + 1), "packets after the parts");
        CHECK((PUCHAR)(xh->IsoUsbd + XHCI_XFER_MAX_ISO_PAGE_PACKETS) <= end,
              "the lists inside the allocation");
        CHECK((PUCHAR)xh->IsoUsbd ==
                  (PUCHAR)(xh->IsoPackets + XHCI_XFER_MAX_ISO_PAGE_PACKETS),
              "the statuses after the packets");
        if (i > 0) {
            CHECK((PUCHAR)xh->IsoPackets ==
                      (PUCHAR)pipe->Xfers[i - 1].Host->IsoPackets +
                          XHCI_ADAPT_ISO_LIST_BYTES,
                  "one pair a record");
        }
    }
    CHECK((PUCHAR)(pipe->Xfers[HCD_ISO_PIPE_XFERS - 1].Host->IsoUsbd +
                   XHCI_XFER_MAX_ISO_PAGE_PACKETS) == end,
          "the last list ends the allocation");
    XhciMemFree(pipe);
    XhciMemFree(dev);
    RdcuCtlDestroy(ctl);
    CHECK(FhMemLive == 0, "all given back");
    caseEnd();

    caseStart("heads: a stream's pipe");
    ctl = create(&HostA);
    dev = devNew(&HostA);
    bytes = XhciPipeRecordBytes(HCD_STREAM_XFERS) +
            HcdPipeHostBytes(HCD_STREAM_XFERS, 0);
    pipe = (PHCD_PIPE)RdcuSvcMemAlloc(bytes);
    HcdPipeHostInit(pipe, dev, HCD_STREAM_XFERS, 0);
    CHECK(RDCU_PIPE_CTL((RDCU_PIPE *)(PVOID)pipe->Host) == ctl, "the head");
    CHECK((PUCHAR)(pipe->Host + 1) == (PUCHAR)pipe + bytes,
          "the part ends the allocation");
    CHECK(pipe->Xfers[1].Host->IsoPackets == NULL, "no lists");
    XhciMemFree(pipe);
    XhciMemFree(dev);
    RdcuCtlDestroy(ctl);
    CHECK(FhMemLive == 0, "all given back");
    caseEnd();
}

/* ---- Way 1 ------------------------------------------------------------ */

/* A host that keeps one device dormant and not another, as
   rdc-usb-windows's keep chooses by its PDOs' state: told absent after the
   keep, it answers 0 for the device it kept, which it withdraws nothing
   of, and the ticket of a withdrawal for any other. */
#define OTHER_TICKET 11UL
static RDCU_DEV *KeptHandle;
static int KeptTold;
static int OtherTold;

static void keepHook(RDCU_HOST *host, RDCU_DEV *dev, int step)
{
    if (step != FH_DEV_ABSENT) {
        return;
    }
    if (dev == KeptHandle) {
        KeptTold++;
        host->AbsentTicket = 0;
    } else {
        OtherTold++;
        host->AbsentTicket = OTHER_TICKET;
    }
}

static void testWay1(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PHCD_USB_DEVICE dev;
    PHCD_USB_DEVICE other;
    XHCI_XSTAT_STAMP s;
    ULONG lo;
    ULONG hi;
    PVOID p;

    caseStart("way 1: the core's free, the clocks, the wait");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    /* The pool and the wake are the core's own calls of the contract's
       services since record 0050's pair 6 (record 0061, section 12):
       its XhciMemFree gives back what RdcuSvcMemAlloc gave, NULL
       being nothing. */
    p = RdcuSvcMemAlloc(40);
    CHECK(p != NULL && FhMemLive == 3, "the contract's memory");
    XhciMemFree(p);
    XhciMemFree(NULL);
    CHECK(FhMemLive == 2, "given back; NULL is nothing");
    obj->Core->Hc.Tol.Clock = 1234;
    CHECK(HcdTolNow((struct _HCD_CONTROLLER *)(PVOID)&HostA) == 1234,
          "the tolerance clock is the core's own");
    CHECK(HcdTolNow((struct _HCD_CONTROLLER *)(PVOID)&HostB) == 0,
          "no controller, 0");
    FhFineRate = 0;
    FhFineAdd = 0;
    memset(&s, 0, sizeof(s));
    HcdTscStamp(&s);
    CHECK(s.Lo == 1 && s.Hi == 0, "a count of zero taken as one");
    FhFineRate = 1000;
    FhFineAdd = 77;
    FhFineCpu = 3;
    HcdTscStamp(&s);
    HcdTscRead(&lo, &hi);
    CHECK(s.Lo == lo && s.Hi == hi && s.Cpu == 3, "the stamp is the fine count");
    CHECK(lo == 77, "the fine count passed");
    FhSetClock(500);
    HcdSvcWaitMs(&obj->Core->Hc, 20);
    CHECK(RdcuSvcClockMs() >= 520, "the wait took its time");
    CHECK(HostA.Sleeps == 1, "uncancelled controller wait uses host sleep");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("way 1: the presentation upcalls");
    ctl = create(&HostA);
    dev = devNew(&HostA);
    /* Step 5: a device never presented is not told absent. */
    HostA.AbsentTicket = 9;
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
              HostA.Absents == 0 && dev->Host->Absent == 1,
          "step 5: never presented, nothing withdrawn, nothing to wait for");
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, RDCU_NULL) == 0 &&
              HostA.Absents == 0,
          "step 5: no device, nothing");
    HostA.PresentAnswer = RDCU_E_NOMEM;
    CHECK(HcdDevicePdoCreate((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) < 0,
          "a refusal negative");
    CHECK(HostA.Presents == 1 && dev->Presented == 0 && dev->PdoGroup == 0,
          "step 5: a refused presentation leaves the presence word and group");
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
              HostA.Absents == 0,
          "step 5: refused, so not told absent");
    /* A success other than RDCU_OK (not negative): a success to the core's
       callers, nothing presented. */
    HostA.PresentAnswer = 1;
    CHECK(HcdDevicePdoCreate((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 1 &&
              HostA.Presents == 2 && dev->Presented == 0 && dev->PdoGroup == 0,
          "step 5: another success, not negative, leaves the word and group");
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
              HostA.Absents == 0,
          "step 5: nothing presented, so not told absent");
    HostA.PresentAnswer = RDCU_OK;
    /* Record 0123: a device a streams open marked inside the upcall is
       cycled once it is published; an unmarked one is not. */
    DevrestCycleAlones = 0;
    dev->AbortVerdict = XHCI_TRB_TYPE_CONFIGURE_EP;
    CHECK(HcdDevicePdoCreate((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
              DevrestCycleAlones == 1, "record 0123: a marked device is cycled");
    dev->AbortVerdict = 0;
    HostA.AbsentTicket = 3;
    (void)HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev);
    HostA.Presents = 2;
    HostA.Absents = 0;
    dev->Host->Absent = 1;
    CHECK(HcdDevicePdoCreate((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0,
          "a presentation's success not negative");
    CHECK(HostA.Presents == 3, "presented");
    CHECK(dev->Host->Absent == 0 && dev->Host->Generation != 0,
          "step 4: no longer absent, a generation given");
    CHECK(dev->Presented == 1 && dev->PdoGroup == dev->Host->Generation,
          "step 5: presented, its group the presentation's generation");
    {
        ULONG gen = dev->Host->Generation;

        HostA.AbsentTicket = 5;
        CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 5 &&
                  HostA.Absents == 1 && dev->Presented == 0 &&
                  dev->PdoGroup == gen,
              "step 5: withdrawn once, the word cleared, the group kept");
        CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
                  HostA.Absents == 1,
              "step 5: a second report tells the host nothing");
        CHECK(HcdDevicePdoCreate((struct _HCD_CONTROLLER *)(PVOID)&HostA,
                                 dev) == 0 &&
                  dev->Host->Generation == gen + 1 &&
                  dev->PdoGroup == gen + 1 && dev->Presented == 1,
              "step 4: each presentation a new generation; step 5: a new group");
    }
    HostA.AbsentTicket = 7;
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 7,
          "the absence's ticket");
    CHECK(HostA.Absents == 2, "withdrawn");
    /* Design record 0071, section 3.5: a device the adapter told absent
       inside a reset or a cycle is told nothing more, its kept ticket
       answered once. */
    dev->Presented = 1;
    dev->Host->AbsentTold = 1;
    dev->Host->AbsentTicket = 9;
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 9 &&
              HostA.Absents == 2 && dev->Presented == 0,
          "record 0071: the kept ticket, nothing told");
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
              HostA.Absents == 2, "record 0071: once");
    dev->Host->AbsentTold = 0;
    {
        RDCU_DEV_INFO info;

        CHECK(dev->Host->Absent == 1 &&
                  RdcuDevInfo((RDCU_DEV *)(PVOID)dev->Host, &info) ==
                      RDCU_E_GONE,
              "step 4: the absence begun, the information gone");
    }
    CHECK(HcdDevicePdoExists((struct _HCD_CONTROLLER *)(PVOID)&HostA, 0) == 0,
          "no ticket: nothing to wait for");
    HostA.AbsentDoneAnswer = RDCU_TRUE;
    CHECK(HcdDevicePdoExists((struct _HCD_CONTROLLER *)(PVOID)&HostA, 7) == 0,
          "done: no longer exists");
    HostA.AbsentDoneAnswer = RDCU_FALSE;
    CHECK(HcdDevicePdoExists((struct _HCD_CONTROLLER *)(PVOID)&HostA, 7) == 1,
          "not done: still exists");
    /* The fake answers a refunction with PresentAnswer. */
    HostA.PresentAnswer = RDCU_E_NOMEM;
    CHECK(HcdDevicePdoRepresentFunctions((struct _HCD_CONTROLLER *)(PVOID)&HostA,
                                         dev) == 0 && HostA.Refunctions == 1,
          "a refused refunction answers 0");
    HostA.PresentAnswer = RDCU_OK;
    CHECK(HcdDevicePdoRepresentFunctions((struct _HCD_CONTROLLER *)(PVOID)&HostA,
                                         dev) == 1 && HostA.Refunctions == 2,
          "refunctioned");
    /* The dormant keep (contract 0.21; record 0065, question 1414): the
       host keeps the device in the slot table's last entry and not the
       one in its first entry, as rdc-usb-windows's keep chooses by its
       PDOs' state. The keep leaves every word, and the stop's drop, which
       tells each device of the slot table gone (hcdDropAll, through
       HcdDevicePdoGone), tells both absent: the kept one answered 0 and
       withdrawn by nothing, the other withdrawn with the ticket its port
       waits on; the drop's reports are made here by direct calls, as
       hcdDropAll makes them. */
    HostA.PresentAnswer = RDCU_OK;
    CHECK(HcdDevicePdoCreate((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
              dev->Presented == 1, "presented again");
    other = devNew(&HostA);
    CHECK(other != NULL &&
              HcdDevicePdoCreate((struct _HCD_CONTROLLER *)(PVOID)&HostA,
                                 other) == 0 &&
              other->Presented == 1 && other->PdoGroup != 0,
          "a second device presented");
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    obj->Core->SlotDevice[XHCI_MAX_SLOTS] = dev;
    obj->Core->SlotDevice[1] = other;
    KeptHandle = (RDCU_DEV *)(PVOID)dev->Host;
    KeptTold = 0;
    OtherTold = 0;
    HostA.DevHook = keepHook;
    HcdDevicePdoDormantAll((struct _HCD_CONTROLLER *)(PVOID)&HostA);
    CHECK(HostA.DormantAlls == 1, "the host told to keep");
    CHECK(HostA.Absents == 2, "the keep itself tells no device absent");
    CHECK(dev->Presented == 1 && other->Presented == 1,
          "0.21: the keep leaves every device's word, kept or not");
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, other) ==
                  OTHER_TICKET &&
              OtherTold == 1 && other->Presented == 0,
          "0.21: a device the host did not keep told absent at the drop, the "
          "caller given the withdrawal's ticket");
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
              KeptTold == 1 && dev->Presented == 0,
          "0.21: a device the host kept told absent too, answered 0, "
          "nothing to wait for");
    CHECK(HostA.Absents == 4, "each told once");
    CHECK(HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA, dev) == 0 &&
              HcdDevicePdoGone((struct _HCD_CONTROLLER *)(PVOID)&HostA,
                               other) == 0 &&
              HostA.Absents == 4 && KeptTold == 1 && OtherTold == 1,
          "a second report after the drop tells the host nothing");
    HostA.DevHook = NULL;
    obj->Core->SlotDevice[XHCI_MAX_SLOTS] = NULL;
    obj->Core->SlotDevice[1] = NULL;
    HcdDevicePdoDormantAll((struct _HCD_CONTROLLER *)(PVOID)&HostB);
    CHECK(HostB.DormantAlls == 1, "no controller: the host told, nothing more");
    XhciMemFree(other);
    XhciMemFree(dev);
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void testZeroWithdrawalTicket(void)
{
    RDCU_CTL *ctl;
    PHCD_USB_DEVICE dev;
    struct _HCD_CONTROLLER *hc;

    caseStart("0114: synchronous withdrawal");
    ctl = create(&HostA);
    dev = devNew(&HostA);
    hc = (struct _HCD_CONTROLLER *)(PVOID)&HostA;
    HostA.AbsentTicket = 0;
    CHECK(HcdDevicePdoCreate(hc, dev) == 0 && dev->Presented &&
          HcdDevicePdoGone(hc, dev) == 0 && HostA.Absents == 1,
          "a presented device withdraws without a ticket");
    CHECK(HcdDevicePdoExists(hc, 0) == 0 && HostA.AbsentDoneQueries == 0,
          "zero never queries completion");
    XhciMemFree(dev);
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* ---- The members not built ------------------------------------------ */

static void testRefused(void)
{
    RDCU_CTL *ctl;
    PHCD_USB_DEVICE dev;
    RDCU_DEV *d;
    RDCU_PIPE *pipe;
    RDCU_XFER x;
    RDCU_U32 bytes;
    RDCU_U8 setup[8];
    RDCU_U32 nb;
    RDCU_SIZE sz;

    caseStart("members not yet built (the lifecycle: step 3's cases)");
    ctl = create(&HostA);
    dev = devNew(&HostA);
    d = (RDCU_DEV *)(PVOID)dev->Host;
    memset(&x, 0, sizeof(x));
    memset(setup, 0, sizeof(setup));
    /* Step 3's second part: the power entries, the halt, the delivery,
       the hand-back and the shutdown are built (testPower); before a start
       each answers as a controller with no lifetime. */
    CHECK(RdcuCtlDelivery(ctl, 0) == RDCU_E_BUSY, "delivery: not started");
    CHECK(RdcuCtlSuspend(ctl) == RDCU_E_BUSY, "suspend: not started");
    CHECK(RdcuCtlResume(ctl) == RDCU_E_BUSY, "resume: not suspended");
    CHECK(RdcuCtlHalt(ctl) == RDCU_TRUE, "halt: no lifetime runs");
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK &&
              nb == RDCU_BIOS_NOT_ACQUIRED, "bios return: nothing owed");
    CHECK(RdcuCtlShutdown(ctl) == RDCU_FALSE, "shutdown: no quirk");
    sz = 5;
    CHECK(RdcuCtlSnapshot(ctl, RDCU_NULL, 0, &sz) == RDCU_E_PARAM &&
              sz == 0, "snapshot: no room for its header (record 0072)");
    pipe = RdcuDevPipe0(d);
    CHECK(pipe == (RDCU_PIPE *)(PVOID)dev->Ep0Pipe.Host,
          "the default pipe (step 4)");
    bytes = 9;
    CHECK(RdcuDevControl(d, setup, 0, 0, &bytes) == RDCU_CTL_NOT_SENT &&
              bytes == 0, "control not sent");
    CHECK(RdcuDevControlData(d, RDCU_NULL, 0) == 0, "control data");
    CHECK(RdcuDevInfo(d, RDCU_NULL) == RDCU_E_PARAM,
          "info with no storage (step 4)");
    /* Design record 0071: the five members and the selection given, each
       the adapter's (xhci_adapt_dev.c, test_xadapt_pipes.c), each
       answering here as on a controller not started: the default pipe
       refused, nothing sent. */
    CHECK(RdcuCoreXhci.PipeClose == XhciAdaptPipeClose &&
              RdcuCoreXhci.PipeReset == XhciAdaptPipeReset &&
              RdcuCoreXhci.PipeOpen == XhciAdaptPipeOpen &&
              RdcuCoreXhci.DevSelectAlt == XhciAdaptDevSelectAlt &&
              RdcuCoreXhci.DevReset == XhciAdaptDevReset &&
              RdcuCoreXhci.DevSelectConfig == XhciAdaptDevSelectConfig,
          "the device layer's members given (record 0071)");
    CHECK(RdcuPipeClose(pipe) == RDCU_E_PARAM, "pipe close: the default pipe");
    CHECK(RdcuPipeReset(pipe) == RDCU_E_PARAM, "pipe reset: the default pipe");
    CHECK(RdcuPipeOpen(d, setup, &pipe) == RDCU_E_GONE && pipe == RDCU_NULL,
          "pipe open: not started");
    CHECK(RdcuDevSelectAlt(d, 0, 0) == RDCU_E_GONE, "select alt: not started");
    CHECK(RdcuDevReset(d, RDCU_RESET_PORT) == RDCU_E_GONE, "reset: not started");
    CHECK(RdcuDevSelectConfig(d, RDCU_NULL, 0, RDCU_NULL, 0) == RDCU_E_GONE,
          "select config: not started");
    XhciMemFree(dev);
    RdcuCtlDestroy(ctl);
    CHECK(FhMemLive == 0, "all given back");
    caseEnd();
}

/* ==== Step 2 ========================================================== */

/* ---- The controller lock, the doorbell and the fake ring ------------- */

/* The core's own controller lock (xhci_cmd.c), which this suite does not
 * link: the contract's lock, its token kept in the core's state. The
 * removed latch and the adapter's Gone (design record 0070, section 5.1)
 * are watched across each hold, as one word (Gone 1, the latch 2):
 * LatchSetInHold counts the holds both rose in together, LatchAtAcquire is
 * the word when the hold began, and LatchOutside counts a rise found at an
 * acquire, made with no hold, or a hold in which one rose without the
 * other. */
static ULONG ControllerLockCalls;
static ULONG LatchAtAcquire;
static ULONG LatchSetInHold;
static ULONG LatchOutside;
static ULONG LatchSeen;

static ULONG latchWord(PXHCI_CORE core)
{
    PXHCI_ADAPT_CTL obj = XhciAdaptFind(core->Host);

    return ((obj != NULL && obj->Gone) ? 1UL : 0UL) |
           (core->Hc.RemovedLatch ? 2UL : 0UL);
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    PXHCI_CORE core = XhciCoreFromExt(ext);

    ControllerLockCalls++;
    core->CtlLockToken = RdcuSvcCtlLock((RDCU_HOST *)core->Host);
    *oldIrql = 0;
    if ((latchWord(core) & ~LatchSeen) != 0) {
        LatchOutside++;
    }
    LatchSeen = latchWord(core);
    LatchAtAcquire = LatchSeen;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    PXHCI_CORE core = XhciCoreFromExt(ext);

    (VOID)oldIrql;
    if ((latchWord(core) & ~LatchAtAcquire) == 3UL) {
        LatchSetInHold++;
    } else if ((latchWord(core) & ~LatchAtAcquire) != 0) {
        LatchOutside++;
    }
    LatchSeen = latchWord(core);
    RdcuSvcCtlUnlock((RDCU_HOST *)core->Host, core->CtlLockToken);
}

/* The watch cleared, for a case that checks it. */
static void latchWatchReset(void)
{
    LatchAtAcquire = 0;
    LatchSetInHold = 0;
    LatchOutside = 0;
    LatchSeen = 0;
}

static int CallOrder;
static ULONG Doorbells;
static ULONG Published;
static ULONG EngineAnswer;
static ULONG LastLength;
static ULONG LastControl;
static ULONG LastSgCount;
static USBPORT_SCATTER_GATHER_ELEMENT LastSg[HCD_SG_ELEMENTS];
static XHCI_SETUP_PACKET LastSetup;

VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (VOID)ext;
    (VOID)slot;
    (VOID)value;
    Doorbells++;
}

/* A TD on the fake ring: the engine's queue holds it, in order, as the
 * real one does, and its list is recorded. */
static ULONG fakePublish(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER t,
                         PVOID params, const USBPORT_SCATTER_GATHER_LIST *sg,
                         ULONG length)
{
    ULONG i;

    if (EngineAnswer != XHCI_XFER_OK) {
        return EngineAnswer;
    }
    t->TransferParameters = params;
    t->Next = NULL;
    t->BytesTransferred = 0;
    t->UsbdStatus = XHCI_USBD_STATUS_SUCCESS;
    if (queue->Tail == NULL) {
        queue->Head = t;
    } else {
        queue->Tail->Next = t;
    }
    queue->Tail = t;
    queue->Count++;
    Published++;
    LastLength = length;
    LastSgCount = sg->SgElementCount;
    for (i = 0; i < sg->SgElementCount && i < HCD_SG_ELEMENTS; i++) {
        LastSg[i] = sg->SgElement[i];
    }
    return XHCI_XFER_OK;
}

ULONG XhciXferSubmitNormal(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                           const XHCI_NORMAL_REQUEST *request,
                           ULONG transferFlagsIn, PXHCI_TRANSFER transfer,
                           PVOID transferParameters, XHCI_TRB *scratch,
                           ULONG scratchCount)
{
    (VOID)ring;
    (VOID)transferFlagsIn;
    (VOID)scratch;
    (VOID)scratchCount;
    LastControl = 0;
    return fakePublish(queue, transfer, transferParameters, request->SgList,
                       request->TransferLength);
}

ULONG XhciXferSubmitControlEx(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                              const XHCI_CONTROL_REQUEST *request,
                              PXHCI_TRANSFER transfer,
                              PVOID transferParameters, XHCI_TRB *scratch,
                              ULONG scratchCount, ULONG linkNoOp,
                              PULONG padded)
{
    (VOID)ring;
    (VOID)scratch;
    (VOID)scratchCount;
    (VOID)linkNoOp;
    *padded = 0;
    LastControl = 1;
    LastSetup = request->Setup;
    return fakePublish(queue, transfer, transferParameters, request->SgList,
                       request->TransferLength);
}

PXHCI_TRANSFER XhciXferQueueDrain(PXHCI_TRANSFER_QUEUE queue,
                                  LONG usbdStatus, ULONG *count)
{
    PXHCI_TRANSFER head;

    (VOID)usbdStatus;
    head = queue->Head;
    *count = queue->Count;
    queue->Head = NULL;
    queue->Tail = NULL;
    queue->Count = 0;
    return head;
}

ULONG XhciXferQueueRemove(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER transfer)
{
    PXHCI_TRANSFER t;
    PXHCI_TRANSFER prev;

    prev = NULL;
    for (t = queue->Head; t != NULL; prev = t, t = t->Next) {
        if (t == transfer) {
            if (prev == NULL) {
                queue->Head = t->Next;
            } else {
                prev->Next = t->Next;
            }
            if (queue->Tail == t) {
                queue->Tail = prev;
            }
            queue->Count--;
            return 1;
        }
    }
    return 0;
}

/* ---- The fake configuration's abort ---------------------------------- */

#define ABORT_WHOLE     0   /* pause, mark, drain, wait, resume: success */
#define ABORT_FAIL      1   /* pause, mark: an endpoint that did not stop */
#define ABORT_NO_DRAIN  2   /* pause, mark, wait (the ring not drained), resume */
#define ABORT_MARK_ONLY 3   /* pause, mark, resume: the TDs left on the ring */

/* Context: work, controller lock held. This adapter suite submits no
 * configuration tokens. */
/* Context: serialized work, no lock. This fake submits no configuration work. */
VOID XhciCfgQueueFlushDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev, RDCU_U32 reason)
{
    (VOID)hc;
    (VOID)dev;
    (VOID)reason;
}

RDCU_BOOL XhciCfgQueueIdleLocked(PHCD_USB_DEVICE dev)
{
    (void)dev;
    return RDCU_TRUE;
}

static int AbortMode;
static int Aborts;
static void (*AbortHook)(void);

LONG hcdCfgAbort(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe, LONG usbd)
{
    (VOID)dev;
    Aborts++;
    HcdIoPipePause(hc, pipe);
    (VOID)HcdIoPipeCancelAll(hc, pipe, usbd);
    if (AbortHook != NULL) {
        AbortHook();
    }
    if (AbortMode == ABORT_FAIL) {
        return HCD_USBD_INTERNAL_HC_ERROR;
    }
    if (AbortMode == ABORT_WHOLE) {
        HcdIoDrainPipe(hc, pipe, usbd);
    }
    if (AbortMode != ABORT_MARK_ONLY) {
        HcdIoPipeWaitCancelled(hc, pipe);
    }
    HcdIoPipeResume(hc, pipe);
    return XHCI_USBD_STATUS_SUCCESS;
}

/* ---- The suite's controller, device and pipe ------------------------- */

static RDCU_CTL *Ctl;
static PXHCI_ADAPT_CTL Obj;
static PXHCI_CORE Core;
static PHCD_USB_DEVICE Dev;
static PHCD_PIPE Bulk;
static RDCU_PIPE *BulkH;
static RDCU_PIPE *Ep0H;

static int WaitTicks;
static int WaitWhat;
static int WorkCallbackOk;
static void waitHook(RDCU_HOST *host, void *context);

static void step2Reset(void)
{
    Doorbells = 0;
    Published = 0;
    EngineAnswer = XHCI_XFER_OK;
    LastLength = 0;
    LastControl = 0;
    LastSgCount = 0;
    AbortMode = ABORT_WHOLE;
    Aborts = 0;
    AbortHook = NULL;
    CallOrder = 0;
}

/* A controller admitted, as its start would leave it (step 3 builds the
 * start), with a device and a bulk OUT pipe of HCD_PIPE_XFERS records laid
 * out as the core lays them out. */
static void rig(void)
{
    ULONG bytes;

    Ctl = create(&HostA);
    Obj = (PXHCI_ADAPT_CTL)(PVOID)Ctl;
    Core = Obj->Core;
    Core->CtlAdmitted = 1;
    Dev = devNew(&HostA);
    Dev->SlotId = 1;
    Dev->Mps0 = 64;
    bytes = XhciPipeRecordBytes(HCD_PIPE_XFERS) +
            HcdPipeHostBytes(HCD_PIPE_XFERS, 0);
    Bulk = (PHCD_PIPE)RdcuSvcMemAlloc(bytes);
    HcdPipeHostInit(Bulk, Dev, HCD_PIPE_XFERS, 0);
    Bulk->Dci = 4;
    Bulk->EndpointAddress = 0x02;
    Bulk->TransferType = XHCI_PIPE_XFER_BULK;
    Bulk->MaxPacketSize = 512;
    Bulk->Ring = &Bulk->OwnRing;
    Bulk->Queue = &Bulk->OwnQueue;
    Dev->Pipes[Bulk->Dci] = Bulk;
    BulkH = (RDCU_PIPE *)(PVOID)Bulk->Host;
    Ep0H = (RDCU_PIPE *)(PVOID)Dev->Ep0Pipe.Host;
    HostA.WaitHook = waitHook;
    WaitTicks = 0;
    WaitWhat = 0;
    WorkCallbackOk = 0;
}

static ULONG listed(PHCD_PIPE pipe);

/* A held transfer's node stays listed for the rest of the run, as the
 * transfer does, unless a cancel's wait takes it off: `kept` of them are
 * expected on the bulk pipe, and given back here, as the run's end would
 * leave them, before the rest is checked. */
static void unrigKept(ULONG kept)
{
    PLIST_ENTRY e;

    CHECK(listed(Bulk) == kept, "the held transfers' nodes still listed");
    while (!IsListEmpty(&Bulk->Host->Outstanding)) {
        e = RemoveHeadList(&Bulk->Host->Outstanding);
        if (CONTAINING_RECORD(e, XHCI_ADAPT_NODE, Link) != &Bulk->Host->Spare) {
            RdcuSvcMemFree(CONTAINING_RECORD(e, XHCI_ADAPT_NODE, Link));
        }
    }
    XhciMemFree(Bulk);
    XhciMemFree(Dev);
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "all given back: no node left");
}

static void unrig(void)
{
    XhciMemFree(Bulk);
    XhciMemFree(Dev);
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "all given back: no node left");
}

/* ---- The owner's transfers ------------------------------------------- */

#define ACT_NONE        0
#define ACT_RESUBMIT    1   /* submit the same storage again, once */
#define ACT_FREE        2   /* the storage freed (scribbled) by the owner */
#define ACT_DEFER       3   /* ask a completion run from inside the callback */
#define ACT_LISTED      4   /* the node still on its pipe's list */
#define ACT_PIPEBUSY    5   /* the pipe still reported busy to a teardown */
#define ACT_CANCEL_ONE  6   /* record 0065: the one-transfer cancel of its own
                               storage, before and after giving it again */

typedef struct _OWN {
    RDCU_XFER       X;
    int             Calls;
    RDCU_STATUS     Status;
    RDCU_SIZE       Actual;
    RDCU_UPTR       Usbd;
    int             Copy;           /* the callback was given a copy */
    int             Action;
    int             Order;          /* the callback's place, from 1 */
} OWN;

static PHCD_XFER recOf(PHCD_PIPE pipe, struct _OWN *o);
static RDCU_BOOL OneBefore;
static RDCU_BOOL OneAfter;
static ULONG OneListed;
static ULONG listed(PHCD_PIPE pipe);
static int InCallback;
static int Nested;
static RDCU_DEVADDR Pages[48];

static void ownDone(RDCU_XFER *t)
{
    OWN *o = (OWN *)t->Context;

    if (InCallback) {
        Nested++;
    }
    InCallback = 1;
    CHECK(FhContext() == FH_CTX_DEFERRED || WorkCallbackOk,
          "the callback runs in deferred context");
    o->Calls++;
    o->Status = t->Status;
    o->Actual = t->Actual;
    o->Usbd = t->Core[1];
    o->Copy = (t != &o->X);
    o->Order = ++CallOrder;
    if (o->Action == ACT_RESUBMIT) {
        o->Action = ACT_NONE;
        CHECK(RdcuXferSubmit(o->X.Pipe, &o->X) == RDCU_OK,
              "the callback's submit of the same storage accepted");
    } else if (o->Action == ACT_FREE) {
        memset(&o->X, 0xDD, sizeof(o->X));
    } else if (o->Action == ACT_DEFER) {
        HcdIoDeferred((struct _HCD_CONTROLLER *)(PVOID)&HostA);
    } else if (o->Action == ACT_PIPEBUSY) {
        XHCI_LOCK_WORD w;
        ULONG busy;

        XhciControllerLockAcquire(&Core->Hc, &w);
        busy = HcdPipeWaiting(Bulk);
        XhciControllerLockRelease(&Core->Hc, w);
        CHECK(busy && recOf(Bulk, o) == NULL,
              "its record freed, the pipe still busy to a teardown");
    } else if (o->Action == ACT_CANCEL_ONE) {
        o->Action = ACT_NONE;
        OneBefore = RdcuXferCancelOne(o->X.Pipe, &o->X);
        CHECK(RdcuXferSubmit(o->X.Pipe, &o->X) == RDCU_OK,
              "the callback's submit of the same storage accepted");
        OneAfter = RdcuXferCancelOne(o->X.Pipe, &o->X);
        OneListed = listed(Bulk);
    } else if (o->Action == ACT_LISTED) {
        CHECK(!IsListEmpty(&Bulk->Host->Outstanding),
              "the node still listed while its callback runs");
    }
    InCallback = 0;
}

static void ownInit(OWN *o, RDCU_PIPE *pipe, RDCU_SIZE length)
{
    ULONG i;

    memset(o, 0, sizeof(*o));
    o->X.Pipe = pipe;
    o->X.Complete = ownDone;
    o->X.Context = o;
    o->X.Length = length;
    o->X.Direction = RDCU_DIR_OUT;
    if (length != 0) {
        for (i = 0; i < 48; i++) {
            Pages[i] = (RDCU_DEVADDR)(0x100000UL + i * RDCU_PAGE_SIZE);
        }
        o->X.Pages = Pages;
        o->X.PageCount = 48;
        o->X.PageOffset = 0;
    }
}

static RDCU_STATUS submit(OWN *o)
{
    return RdcuXferSubmit(o->X.Pipe, &o->X);
}

/* The oldest TD of the pipe retired by the engine with `bytes` and
 * `status`, as an event would retire it, then the deferred entry run. */
static void ringDone(PHCD_PIPE pipe, ULONG bytes, LONG status)
{
    PXHCI_TRANSFER t;
    XHCI_LOCK_WORD w;
    int ctx;

    t = pipe->Queue->Head;
    CHECK(t != NULL, "a TD on the ring to retire");
    if (t == NULL) {
        return;
    }
    (VOID)XhciXferQueueRemove(pipe->Queue, t);
    t->BytesTransferred = bytes;
    t->UsbdStatus = status;
    ctx = FhContext();
    FhSetContext(FH_CTX_DEFERRED);
    XhciControllerLockAcquire(&Core->Hc, &w);
    HcdIoRetired(Core, t);
    XhciControllerLockRelease(&Core->Hc, w);
    RdcuCtlDeferred(Ctl);
    FhSetContext(ctx);
}

static void deferred(void)
{
    int ctx = FhContext();

    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(ctx);
}

/* The record that carries o's transfer, or NULL. */
static PHCD_XFER recOf(PHCD_PIPE pipe, OWN *o)
{
    ULONG i;

    for (i = 0; i < pipe->XferCount; i++) {
        if (pipe->Xfers[i].State != HCD_XFER_FREE &&
            pipe->Xfers[i].Client == &o->X) {
            return &pipe->Xfers[i];
        }
    }
    return NULL;
}

static ULONG listed(PHCD_PIPE pipe)
{
    PLIST_ENTRY e;
    ULONG n = 0;

    for (e = pipe->Host->Outstanding.Flink; e != &pipe->Host->Outstanding;
         e = e->Flink) {
        n++;
    }
    return n;
}

/* ---- Transfers --------------------------------------------------------- */

static void testTransfers(void)
{
    OWN a;
    OWN b;
    OWN c;
    int mem;

    caseStart("step 2: a bulk transfer with Pages");
    rig();
    mem = FhMemLive;
    ownInit(&a, BulkH, 0x2000);
    a.X.PageOffset = 0x100;
    CHECK(submit(&a) == RDCU_OK, "accepted");
    CHECK(FhMemLive == mem, "the pipe's own node: nothing allocated");
    CHECK(Published == 1 && Doorbells == 1, "published and rung");
    CHECK(LastLength == 0x2000 && LastSgCount == 3, "one chunk, three pages");
    CHECK(LastSg[0].SgPhysicalAddressLo == 0x100100UL &&
              LastSg[0].SgTransferLength == 0xF00 &&
              LastSg[1].SgPhysicalAddressLo == 0x101000UL &&
              LastSg[1].SgTransferLength == 0x1000 &&
              LastSg[2].SgPhysicalAddressLo == 0x102000UL &&
              LastSg[2].SgTransferLength == 0x100,
          "the list from the pages, from PageOffset");
    CHECK(a.X.Core[XHCI_ADAPT_NODE_WORD] != 0 && listed(Bulk) == 1,
          "the node named and listed");
    ringDone(Bulk, 0x2000, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && a.Status == RDCU_OK && a.Actual == 0x2000,
          "completed once, its status and bytes");
    CHECK(a.Copy, "the callback given the pass's copy");
    CHECK(listed(Bulk) == 0 && FhMemLive == mem, "the node gone after it");
    unrig();
    caseEnd();

    caseStart("step 2: a transfer longer than a chunk");
    rig();
    ownInit(&a, BulkH, 40UL * RDCU_PAGE_SIZE);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    CHECK(Published == 1 && LastLength == HCD_SG_ELEMENTS * RDCU_PAGE_SIZE &&
              LastSgCount == HCD_SG_ELEMENTS,
          "the first chunk the record's list's room");
    ringDone(Bulk, LastLength, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 0, "no callback between the chunks");
    CHECK(Published == 2 && LastLength == 8UL * RDCU_PAGE_SIZE &&
              LastSgCount == 8 &&
              LastSg[0].SgPhysicalAddressLo ==
                  0x100000UL + HCD_SG_ELEMENTS * RDCU_PAGE_SIZE,
          "the pass made the second chunk from the pages after the first");
    ringDone(Bulk, LastLength, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && a.Status == RDCU_OK &&
              a.Actual == 40UL * RDCU_PAGE_SIZE,
          "one callback with the whole length");
    /* The first byte's page offset bounds the chunk: 32 pages from 0x100
       hold 0x100 bytes less, cut to a whole packet. */
    ownInit(&b, BulkH, HCD_SG_ELEMENTS * RDCU_PAGE_SIZE);
    b.X.PageOffset = 0x100;
    CHECK(submit(&b) == RDCU_OK, "accepted");
    CHECK(LastLength == HCD_SG_ELEMENTS * RDCU_PAGE_SIZE - 512 &&
              LastSgCount == HCD_SG_ELEMENTS,
          "Pages: the chunk planned from PageOffset");
    ringDone(Bulk, LastLength, XHCI_USBD_STATUS_SUCCESS);
    CHECK(LastLength == 512 && LastSgCount == 2, "and the rest, across a page");
    ringDone(Bulk, LastLength, XHCI_USBD_STATUS_SUCCESS);
    CHECK(b.Calls == 1 && b.Status == RDCU_OK, "completed");
    ownInit(&c, BulkH, HCD_SG_ELEMENTS * RDCU_PAGE_SIZE);
    c.X.Pages = RDCU_NULL;
    c.X.DevAddr = 0x200234UL;
    CHECK(submit(&c) == RDCU_OK, "accepted");
    CHECK(LastLength == HCD_SG_ELEMENTS * RDCU_PAGE_SIZE - 1024 &&
              LastSgCount == HCD_SG_ELEMENTS,
          "DevAddr: the chunk planned from the address's page offset");
    ringDone(Bulk, LastLength, XHCI_USBD_STATUS_SUCCESS);
    ringDone(Bulk, LastLength, XHCI_USBD_STATUS_SUCCESS);
    CHECK(c.Calls == 1 && c.Status == RDCU_OK, "completed");
    unrig();
    caseEnd();

    caseStart("step 2: DevAddr unaligned");
    rig();
    ownInit(&a, BulkH, 0x1800);
    a.X.Pages = RDCU_NULL;
    a.X.PageCount = 0;
    a.X.DevAddr = 0x200234UL;
    CHECK(submit(&a) == RDCU_OK, "accepted");
    CHECK(Published == 1 && LastSgCount == 2 &&
              LastSg[0].SgPhysicalAddressLo == 0x200234UL &&
              LastSg[0].SgTransferLength == 0xDCC &&
              LastSg[1].SgPhysicalAddressLo == 0x201000UL &&
              LastSg[1].SgTransferLength == 0xA34,
          "the run cut at the page bound");
    ringDone(Bulk, 0x1000, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && a.Status == RDCU_E_SHORT && a.Actual == 0x1000,
          "a short transfer not allowed answered short");
    unrig();
    caseEnd();

    caseStart("step 2: a control transfer, and one of no bytes");
    rig();
    ownInit(&a, Ep0H, 18);
    a.X.Pages = RDCU_NULL;
    a.X.DevAddr = 0x300000UL;
    a.X.Direction = RDCU_DIR_IN;
    a.X.Setup[0] = 0x80;
    a.X.Setup[1] = 6;
    a.X.Setup[3] = 1;
    a.X.Setup[6] = 18;
    CHECK(submit(&a) == RDCU_OK, "accepted");
    CHECK(Published == 1 && LastControl && LastLength == 18 &&
              LastSetup.bRequest == 6 && LastSetup.wValue == 0x100 &&
              LastSetup.wLength == 18 && LastSgCount == 1,
          "a control TD with its SETUP and its one element");
    ringDone(&Dev->Ep0Pipe, 18, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && a.Status == RDCU_OK && a.Actual == 18, "completed");
    ownInit(&b, Ep0H, 0);
    b.X.Setup[1] = 9;
    CHECK(submit(&b) == RDCU_OK, "no bytes: neither address needed");
    CHECK(Published == 2 && LastLength == 0, "published");
    ringDone(&Dev->Ep0Pipe, 0, XHCI_USBD_STATUS_SUCCESS);
    CHECK(b.Calls == 1 && b.Status == RDCU_OK, "completed");
    unrig();
    caseEnd();

    caseStart("step 2: a transfer waits for a record");
    rig();
    {
        OWN many[HCD_PIPE_XFERS];
        ULONG i;

        for (i = 0; i < HCD_PIPE_XFERS; i++) {
            ownInit(&many[i], BulkH, 512);
            CHECK(submit(&many[i]) == RDCU_OK, "accepted");
        }
        ownInit(&c, BulkH, 512);
        ownInit(&b, BulkH, 512);
        CHECK(submit(&c) == RDCU_OK && submit(&b) == RDCU_OK,
              "the next two accepted");
        CHECK(Published == HCD_PIPE_XFERS && !IsListEmpty(&Bulk->Host->Waiting),
              "every record out: they wait");
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        CHECK(many[0].Calls == 1, "the first completed");
        CHECK(Published == HCD_PIPE_XFERS + 1 && recOf(Bulk, &c) != NULL &&
                  recOf(Bulk, &b) == NULL,
              "its record handed to the first that waits and started");
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        CHECK(recOf(Bulk, &b) != NULL && IsListEmpty(&Bulk->Host->Waiting),
              "the next record to the second");
        for (i = 2; i < HCD_PIPE_XFERS; i++) {
            ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        }
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        CHECK(c.Calls == 1 && c.Order == (int)HCD_PIPE_XFERS + 1 &&
                  b.Calls == 1 && b.Order == (int)HCD_PIPE_XFERS + 2,
              "completed in their order");
    }
    unrig();
    caseEnd();

    caseStart("step 2: a closed pipe's record handed to no waiting transfer");
    rig();
    {
        OWN many[HCD_PIPE_XFERS];
        ULONG i;

        for (i = 0; i < HCD_PIPE_XFERS; i++) {
            ownInit(&many[i], BulkH, 512);
            CHECK(submit(&many[i]) == RDCU_OK, "accepted");
        }
        ownInit(&c, BulkH, 512);
        CHECK(submit(&c) == RDCU_OK, "the next waits");
        Bulk->Closed = 1;
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        CHECK(many[0].Calls == 1 && recOf(Bulk, &c) == NULL &&
                  !IsListEmpty(&Bulk->Host->Waiting),
              "the record freed, the waiting one left to the drain");
        FhSetContext(FH_CTX_WORK);
        HcdIoDrainPipe(Core, Bulk, HCD_USBD_CANCELED);
        CHECK(c.Calls == 0 && HostA.Kicks != 0,
              "the drain asks a deferred run, never a callback in work context");
        deferred();
        CHECK(c.Calls == 1 && c.Status == RDCU_E_CANCELLED && c.Actual == 0,
              "the drain's refusal ends it through the adapter");
        for (i = 1; i < HCD_PIPE_XFERS; i++) {
            CHECK(many[i].Calls == 1 && many[i].Status == RDCU_E_CANCELLED,
                  "the drained ones ended");
        }
        Bulk->Closed = 0;
    }
    unrig();
    caseEnd();

    caseStart("step 2: refused submits run no callback");
    rig();
    mem = FhMemLive;
    ownInit(&a, BulkH, 512);
    a.X.Complete = (RDCU_XFER_DONE)0;
    CHECK(submit(&a) == RDCU_E_PARAM, "no callback: refused");
    ownInit(&a, BulkH, 512);
    a.X.Pages = RDCU_NULL;
    CHECK(submit(&a) == RDCU_E_PARAM, "bytes and neither address: refused");
    ownInit(&a, BulkH, 2UL * 1024UL * 1024UL + 1UL);
    CHECK(submit(&a) == RDCU_E_PARAM, "step 4: past the largest transfer");
    ownInit(&a, Ep0H, 0x10000);
    CHECK(submit(&a) == RDCU_E_PARAM,
          "step 4: a control data stage past 65535");
    ownInit(&a, BulkH, 512);
    FhMemFailAt = 1;
    Bulk->Host->SpareBusy = 1;
    CHECK(submit(&a) == RDCU_E_NOMEM, "no node: refused");
    Bulk->Host->SpareBusy = 0;
    Core->CtlAdmitted = 0;
    CHECK(submit(&a) == RDCU_E_REFUSED, "admission closed: refused");
    Core->CtlAdmitted = 1;
    Dev->Gone = 1;
    CHECK(submit(&a) == RDCU_E_GONE, "the device gone: refused");
    Dev->Gone = 0;
    Bulk->Closed = 1;
    CHECK(submit(&a) == RDCU_E_GONE, "the pipe closed: refused");
    Bulk->Closed = 0;
    /* Record 0123: the pipe itself takes nothing while its streams are
       open or being opened. */
    ((PHCD_PIPE_HOST)(PVOID)BulkH)->Fenced = 1;
    CHECK(submit(&a) == RDCU_E_REFUSED,
          "record 0123: a pipe with streams, or between: refused");
    ((PHCD_PIPE_HOST)(PVOID)BulkH)->Fenced = 0;
    /* streams kept through a port reset, the pipe given anew in Restore */
    Bulk->Streams = (struct _HCD_STREAMS *)&a;
    CHECK(submit(&a) == RDCU_E_REFUSED, "record 0123: streams attached: refused");
    Bulk->Streams = NULL;
    /* Design record 0071, section 3.5: the absence a reset or a cycle
       told, and a port reset's gate, each read in the admission's hold. */
    Dev->Host->Absent = 1;
    CHECK(submit(&a) == RDCU_E_GONE, "record 0071: the absence told: refused");
    Dev->Host->Absent = 0;
    Dev->Host->Gate = XHCI_ADAPT_GATE_BEGIN;
    CHECK(submit(&a) == RDCU_E_REFUSED, "record 0071: a reset's Begin: refused");
    CHECK(RdcuXferCancel(BulkH) == RDCU_OK, "record 0071: the host's cancel passes Begin");
    Dev->Host->Gate = XHCI_ADAPT_GATE_RESTORE;
    CHECK(submit(&a) == RDCU_E_REFUSED, "record 0071: a reset's Restore: refused");
    CHECK(RdcuXferCancel(BulkH) == RDCU_E_BUSY &&
              RdcuXferCancelRequest(BulkH) == 0 &&
              RdcuXferCancelOne(BulkH, &a.X) == RDCU_FALSE,
          "record 0071: the cancels refused past Begin");
    Dev->Host->Gate = XHCI_ADAPT_GATE_OPEN;
    deferred();
    CHECK(a.Calls == 0 && Published == 0 && FhMemLive == mem,
          "no callback, nothing published, nothing kept");
    unrig();
    caseEnd();

    caseStart("step 2: a callback that frees its transfer, one that submits it again");
    rig();
    {
        OWN *f = (OWN *)malloc(sizeof(OWN));

        ownInit(f, BulkH, 512);
        f->Action = ACT_FREE;
        CHECK(submit(f) == RDCU_OK, "accepted");
        ownInit(&b, BulkH, 512);
        b.Action = ACT_RESUBMIT;
        CHECK(submit(&b) == RDCU_OK, "accepted");
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        CHECK(f->Calls == 1, "the first completed; its owner scribbled it");
        free(f);
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        CHECK(b.Calls == 1 && Published == 3 && listed(Bulk) == 1,
              "the second completed and its storage accepted again");
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        CHECK(b.Calls == 2 && listed(Bulk) == 0, "and completed again");
    }
    unrig();
    caseEnd();
}

/* ---- Record 0065: the xHCI part's one-transfer cancel, the isochronous
 * packets' exact statuses and the handles' records ---------------------- */

static const RDCU_CORE OtherCore = { 0 };

/* The enumeration's service as the fake has it, looking at what the
 * configuration's cancel service reads first: the controller's CancelWork. */
static ULONG LifeEnumCancelWork;

static VOID lifeEnumLook(PXHCI_CORE hc)
{
    LifeEnumCancelWork = hc->CancelWork;
}

static void testPart(void)
{
    OWN a;
    OWN b;
    OWN c;
    OWN d;
    OWN many[HCD_PIPE_XFERS];
    ULONG i;
    int wakes;
    int kicks;
    PHCD_XFER x;
    XHCI_LOCK_WORD w;

    caseStart("record 0065: one transfer a record carries");
    rig();
    ownInit(&a, BulkH, 512);
    ownInit(&b, BulkH, 512);
    ownInit(&c, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK && submit(&b) == RDCU_OK, "accepted");
    wakes = HostA.Wakes;
    kicks = HostA.Kicks;
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(RdcuXferCancelOne(BulkH, &b.X) == RDCU_TRUE, "marked");
    FhSetContext(FH_CTX_WORK);
    CHECK(recOf(Bulk, &b) != NULL && recOf(Bulk, &b)->CancelRequested &&
              recOf(Bulk, &a) != NULL && !recOf(Bulk, &a)->CancelRequested,
          "its record marked by the core's mark, the other not");
    CHECK(Bulk->CancelPending && Core->CancelWork,
          "the pipe's CancelPending and the controller's CancelWork set");
    CHECK(HostA.Wakes == wakes + 1 && HostA.Kicks == kicks,
          "the work entry woken, no deferred run asked");
    CHECK(Aborts == 0 && Bulk->Host->Gate == 0 && Bulk->Host->HwCount == 0,
          "no abort, no gate, no hardware part of the pipe's owed");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && a.Status == RDCU_OK, "the other runs to its end");
    /* the selective path's end of the marked TD, stopped short */
    ringDone(Bulk, 0, XHCI_USBD_STATUS_SUCCESS);
    CHECK(b.Calls == 1 && b.Status == RDCU_E_CANCELLED,
          "the marked one ends cancelled, once");
    CHECK(RdcuXferCancelOne(BulkH, &b.X) == RDCU_FALSE &&
              RdcuXferCancelOne(BulkH, &c.X) == RDCU_FALSE,
          "its callback done, or never submitted: not marked");
    unrig();
    caseEnd();

    caseStart("record 0065: the work entry runs the selective path's service");
    rig();
    ownInit(&a, BulkH, 512);
    ownInit(&b, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK && submit(&b) == RDCU_OK, "accepted");
    CHECK(RdcuXferCancelOne(BulkH, &a.X) == RDCU_TRUE, "marked");
    LifeEnumServices = 0;
    LifeEnumCancelWork = 0;
    LifeEnumHook = lifeEnumLook;
    Obj->Started = 1;
    CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE, "the work entry's pass");
    Obj->Started = 0;
    LifeEnumHook = 0;
    CHECK(LifeEnumServices == 1 && LifeEnumCancelWork == 1 && Aborts == 0,
          "the enumeration's service, which runs the configuration's cancel "
          "service, reached with CancelWork set; no abort");
    ringDone(Bulk, 0, XHCI_USBD_STATUS_SUCCESS);
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED && b.Calls == 1 &&
              b.Status == RDCU_OK,
          "the marked one cancelled, the other done");
    unrig();
    caseEnd();

    caseStart("record 0065: from inside its own callback");
    rig();
    ownInit(&a, BulkH, 512);
    a.Action = ACT_CANCEL_ONE;
    CHECK(submit(&a) == RDCU_OK, "accepted");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && OneBefore == RDCU_FALSE,
          "inside its callback, before it gives the storage again: its end "
          "begun, not marked");
    CHECK(OneAfter == RDCU_TRUE && OneListed == 2,
          "after: the new submission marked, the old node still listed");
    CHECK(recOf(Bulk, &a) != NULL && recOf(Bulk, &a)->CancelRequested,
          "the new submission's record marked");
    ringDone(Bulk, 0, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 2 && a.Status == RDCU_E_CANCELLED && listed(Bulk) == 0,
          "the new submission cancelled once");
    unrig();
    caseEnd();

    caseStart("record 0065: one transfer waiting, one gated");
    rig();
    for (i = 0; i < HCD_PIPE_XFERS; i++) {
        ownInit(&many[i], BulkH, 512);
        CHECK(submit(&many[i]) == RDCU_OK, "accepted");
    }
    ownInit(&c, BulkH, 512);
    ownInit(&d, BulkH, 512);
    CHECK(submit(&c) == RDCU_OK && submit(&d) == RDCU_OK, "two wait");
    kicks = HostA.Kicks;
    wakes = HostA.Wakes;
    CHECK(RdcuXferCancelOne(BulkH, &c.X) == RDCU_TRUE, "the first waiting marked");
    CHECK(HostA.Kicks == kicks + 1 && HostA.Wakes == wakes && c.Calls == 0,
          "a deferred run asked for its callback, none inside the call");
    CHECK(RdcuXferCancelOne(BulkH, &c.X) == RDCU_FALSE,
          "again before its callback: already ended, not marked");
    deferred();
    CHECK(c.Calls == 1 && c.Status == RDCU_E_CANCELLED &&
              c.Usbd == (RDCU_UPTR)(ULONG)HCD_USBD_CANCELED && c.Actual == 0,
          "ended alone by the adapter");
    CHECK(d.Calls == 0 && many[0].Calls == 0 && Published == HCD_PIPE_XFERS,
          "the others untouched");
    for (i = 0; i < HCD_PIPE_XFERS; i++) {
        CHECK(!recOf(Bulk, &many[i])->CancelRequested, "no record marked");
    }
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(many[0].Calls == 1 && recOf(Bulk, &d) != NULL,
          "the next waiting one takes the record");
    CHECK(RdcuXferCancelRequest(BulkH) == HCD_PIPE_XFERS,
          "the request form closes the gate");
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK && !IsListEmpty(&Bulk->Host->Gated), "gated");
    CHECK(RdcuXferCancelOne(BulkH, &a.X) == RDCU_TRUE &&
              IsListEmpty(&Bulk->Host->Gated),
          "the gated one marked, off the gate's list");
    deferred();
    CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED, "ended alone");
    CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE && Aborts == 1,
          "the request form's hardware part");
    deferred();
    for (i = 1; i < HCD_PIPE_XFERS; i++) {
        CHECK(many[i].Calls == 1 && many[i].Status == RDCU_E_CANCELLED,
              "the request form's set cancelled");
    }
    CHECK(d.Calls == 1 && a.Calls == 1 && c.Calls == 1, "each ended once");
    unrig();
    caseEnd();

    caseStart("record 0065: a held record's transfer not marked");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    x = recOf(Bulk, &a);
    CHECK(x != NULL && XhciCtlHoldLocked(Core, x) == 1, "held");
    XhciControllerLockRelease(&Core->Hc, w);
    wakes = HostA.Wakes;
    CHECK(RdcuXferCancelOne(BulkH, &a.X) == RDCU_FALSE && !x->CancelRequested &&
              HostA.Wakes == wakes,
          "told kept instead: not marked, nothing asked");
    deferred();
    unrigKept(1);
    caseEnd();

    caseStart("record 0065: the isochronous packets' exact statuses");
    {
        PHCD_PIPE iso;
        ULONG bytes;
        RDCU_ISO_PACKET pk[3];
        RDCU_U32 words[3];
        RDCU_XHCI_XFER wx;
        PXHCI_ADAPT_NODE node;
        static const ULONG usbd[3] = { 0xC0000004UL, 0xC000000BUL, 0UL };

        rig();
        bytes = XhciPipeRecordBytes(HCD_ISO_PIPE_XFERS) +
                HcdPipeHostBytes(HCD_ISO_PIPE_XFERS, 1);
        iso = (PHCD_PIPE)RdcuSvcMemAlloc(bytes);
        HcdPipeHostInit(iso, Dev, HCD_ISO_PIPE_XFERS, 1);
        iso->TransferType = XHCI_PIPE_XFER_ISOCH;
        memset(&wx, 0, sizeof(wx));
        node = (PXHCI_ADAPT_NODE)RdcuSvcMemAlloc(sizeof(XHCI_ADAPT_NODE));
        memset(node, 0, sizeof(*node));
        memset(pk, 0, sizeof(pk));
        wx.Xfer.Packets = pk;
        wx.Xfer.PacketCount = 3;
        wx.Xfer.Flags = RDCU_XFER_XHCI_USBD;
        wx.Usbd = words;
        node->Xfer = &wx.Xfer;
        node->Ph = iso->Host;
        node->State = XHCI_ADAPT_N_RECORD;
        wx.Xfer.Core[XHCI_ADAPT_NODE_WORD] = (RDCU_UPTR)(PVOID)node;
        x = &iso->Xfers[0];
        x->Client = &wx.Xfer;
        for (i = 0; i < 3; i++) {
            x->Host->IsoUsbd[i] = usbd[i];
            pk[i].Status = RDCU_E_IO;
            words[i] = 0xEEEEEEEEUL;
        }
        HcdIoXferEnding((struct _HCD_CONTROLLER *)(PVOID)&HostA, x, Dev,
                        XHCI_USBD_STATUS_SUCCESS);
        CHECK(words[0] == 0xC0000004UL && words[1] == 0xC000000BUL &&
                  words[2] == 0,
              "each packet's USBD status copied, two errors the contract "
              "maps alike kept apart");
        CHECK(node->State == XHCI_ADAPT_N_ENDING &&
                  wx.Xfer.Complete == xhciAdaptDone && node->Done == NULL,
              "the ending step: the node ending, the owner's callback kept "
              "and the adapter's in its place (record 0067)");
        wx.Xfer.Complete = NULL;
        for (i = 0; i < 3; i++) {
            words[i] = 0xEEEEEEEEUL;
        }
        wx.Xfer.Flags = 0;
        HcdIoXferEnding((struct _HCD_CONTROLLER *)(PVOID)&HostA, x, Dev,
                        XHCI_USBD_STATUS_SUCCESS);
        CHECK(words[0] == 0xEEEEEEEEUL && words[2] == 0xEEEEEEEEUL,
              "without the flag: the words not written");
        wx.Xfer.Complete = NULL;
        wx.Xfer.Flags = RDCU_XFER_XHCI_USBD;
        x = &Bulk->Xfers[0];
        x->Client = &wx.Xfer;
        node->Ph = Bulk->Host;
        HcdIoXferEnding((struct _HCD_CONTROLLER *)(PVOID)&HostA, x, Dev,
                        XHCI_USBD_STATUS_SUCCESS);
        CHECK(words[1] == 0xEEEEEEEEUL,
              "on a pipe not isochronous: the words not written");
        wx.Xfer.Complete = NULL;
        x->Client = NULL;
        iso->Xfers[0].Client = NULL;

        /* a transfer the adapter ends itself (one that waited, its node
           on the controller's list of the adapter's own ends) */
        node->State = XHCI_ADAPT_N_ENDED;
        node->Ph = iso->Host;
        node->Status = RDCU_E_CANCELLED;
        node->Usbd = HCD_USBD_CANCELED;
        wx.Xfer.Complete = ownDone;
        ownInit(&a, BulkH, 0);
        wx.Xfer.Context = &a;
        InsertTailList(&iso->Host->Outstanding, &node->Link);
        InsertTailList(&Obj->Ended, &node->Queue);
        WorkCallbackOk = 1;
        xhciAdaptEndOwn(Obj);
        WorkCallbackOk = 0;
        CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED,
              "the adapter's own end called back");
        CHECK(words[0] == (RDCU_U32)HCD_USBD_CANCELED &&
                  words[2] == (RDCU_U32)HCD_USBD_CANCELED &&
                  pk[1].Status == RDCU_E_CANCELLED,
              "each word the adapter's end's USBD status, the packets too");
        CHECK(IsListEmpty(&iso->Host->Outstanding),
              "the node left its list, freed by the end");
        /* the same on the bulk pipe: the flag read on an isochronous pipe
           alone */
        node = (PXHCI_ADAPT_NODE)RdcuSvcMemAlloc(sizeof(XHCI_ADAPT_NODE));
        memset(node, 0, sizeof(*node));
        node->Xfer = &wx.Xfer;
        node->Ph = Bulk->Host;
        node->State = XHCI_ADAPT_N_ENDED;
        node->Status = RDCU_E_CANCELLED;
        node->Usbd = HCD_USBD_CANCELED;
        for (i = 0; i < 3; i++) {
            words[i] = 0xEEEEEEEEUL;
        }
        InsertTailList(&Bulk->Host->Outstanding, &node->Link);
        InsertTailList(&Obj->Ended, &node->Queue);
        WorkCallbackOk = 1;
        xhciAdaptEndOwn(Obj);
        WorkCallbackOk = 0;
        CHECK(a.Calls == 2 && words[0] == 0xEEEEEEEEUL &&
                  words[2] == 0xEEEEEEEEUL,
              "on a pipe not isochronous: called back, the words not "
              "written");
        XhciMemFree(iso);
        unrig();
    }
    caseEnd();

    caseStart("record 0065: the handles' records");
    rig();
    CHECK(RdcuXhciCore(Ctl) == Core, "the controller's state");
    CHECK(RdcuXhciDev((RDCU_DEV *)(PVOID)Dev->Host) == Dev &&
              RdcuXhciDevHandle(Dev) == (RDCU_DEV *)(PVOID)Dev->Host,
          "a device's record and its handle");
    CHECK(RdcuXhciPipe(BulkH) == Bulk && RdcuXhciPipeHandle(Bulk) == BulkH,
          "a pipe's record and its handle");
    CHECK(RdcuXhciPipe(Ep0H) == &Dev->Ep0Pipe &&
              RdcuXhciPipeHandle(&Dev->Ep0Pipe) == Ep0H,
          "the default pipe's");
    CHECK(RdcuXhciCore(RDCU_NULL) == RDCU_NULL &&
              RdcuXhciDev(RDCU_NULL) == RDCU_NULL &&
              RdcuXhciPipe(RDCU_NULL) == RDCU_NULL &&
              RdcuXhciDevHandle(NULL) == RDCU_NULL &&
              RdcuXhciPipeHandle(NULL) == RDCU_NULL,
          "no handle, no record");
    {
        RDCU_CTL_HEAD other;
        RDCU_OBJ_HEAD oh;

        other.Core = &OtherCore;
        oh.Ctl = (RDCU_CTL *)(PVOID)&other;
        CHECK(RdcuXhciCore((RDCU_CTL *)(PVOID)&other) == RDCU_NULL &&
                  RdcuXhciDev((RDCU_DEV *)(PVOID)&oh) == RDCU_NULL &&
                  RdcuXhciPipe((RDCU_PIPE *)(PVOID)&oh) == RDCU_NULL,
              "another core's handles: none");
    }
    unrig();
    caseEnd();
}

/* ---- The cancel -------------------------------------------------------- */

static OWN Late;
static int LateSubmitted;

static void abortSubmits(void)
{
    ownInit(&Late, BulkH, 512);
    CHECK(submit(&Late) == RDCU_OK, "a submit during the hardware part accepted");
    LateSubmitted = Published;
}

static int ReqFromHook;

static void abortRequests(void)
{
    abortSubmits();
    ReqFromHook = (int)RdcuXferCancelRequest(BulkH);
}

#define WAIT_CANCEL     2   /* the cancel word set */
#define WAIT_HOLD       3   /* an unproven halt's hold of the records */
#define WAIT_RUN_GATE   4   /* the gate's holder runs its pass */
#define WAIT_LEAVE_GATE 5   /* the gate's holder lets it go, nothing to run */
#define WAIT_PASS_OUT   6   /* record 0067: the pass in leaves */
#define WAIT_TELL_DONE  7   /* record 0067: the notice running ends */
#define WAIT_LIMIT      8   /* nothing ends the set: the cancel word given
                               after WAIT_LIMIT_MS modelled ms, so a wait
                               with no other end still returns */

/* 1000 of the work form's 10 ms slices: far past any wait that has an
 * end of its own, and the bound that keeps the suite from hanging. */
#define WAIT_FROZEN_DRAIN 99
#define WAIT_LIMIT_MS   10000

static int TellBefore;      /* notices made before the wait let go */

static void waitHook(RDCU_HOST *host, void *context)
{
    XHCI_LOCK_WORD w;
    ULONG i;

    (void)context;
    WaitTicks++;
    if (WaitWhat == WAIT_CANCEL && WaitTicks == 3) {
        host->Cancel = RDCU_CANCEL_STOPPING;
    } else if ((WaitWhat == WAIT_LIMIT && WaitTicks >= WAIT_LIMIT_MS) ||
               (WaitWhat == WAIT_FROZEN_DRAIN && WaitTicks >= 25000)) {
        host->Cancel = RDCU_CANCEL_STOPPING;
    } else if (WaitWhat == WAIT_HOLD && WaitTicks == 2) {
        XhciControllerLockAcquire(&Core->Hc, &w);
        for (i = 0; i < Bulk->XferCount; i++) {
            if (Bulk->Xfers[i].State != HCD_XFER_FREE) {
                (VOID)XhciCtlHoldLocked(Core, &Bulk->Xfers[i]);
            }
        }
        XhciControllerLockRelease(&Core->Hc, w);
    } else if (WaitWhat == WAIT_HOLD && WaitTicks == 60) {
        /* The wait did not end on the hold: let it end, and say so. */
        CHECK(0, "the hardware part's wait ended after the hold");
        for (i = 0; i < Bulk->XferCount; i++) {
            Bulk->Xfers[i].CancelRequested = 0;
        }
    } else if (WaitWhat == WAIT_RUN_GATE && WaitTicks == 2) {
        xhciAdaptGateHeld(Obj);
    } else if (WaitWhat == WAIT_LEAVE_GATE && WaitTicks == 2) {
        Obj->GateRunning = 0;
    } else if ((WaitWhat == WAIT_PASS_OUT || WaitWhat == WAIT_TELL_DONE) &&
               WaitTicks == 2) {
        TellBefore = (int)HostA.KeptCount + (int)HostA.KeptDoneCount;
        XhciControllerLockAcquire(&Core->Hc, &w);
        if (WaitWhat == WAIT_PASS_OUT) {
            Obj->Passes = 0;
        } else {
            Obj->TellBusy = 0;
        }
        XhciControllerLockRelease(&Core->Hc, w);
    }
    /* A host with no thread of its own runs the deferred entry inside a
       wait (record 0006, choice 3): the completions come from here. */
    RdcuCtlDeferred(Ctl);
}

/* Context: fake service callback during the unlocked drain wait probe. */
static void cancelOnLastProbe(RDCU_U32 us, void *context)
{
    ULONG *probes = context;

    if (us == 50 && ++*probes == 320) {
        HostA.Cancel = RDCU_CANCEL_STOPPING;
    }
}

/* Context: host test work, no lock held. */
static void testDrainBounds(void)
{
    OWN own;
    PHCD_PIPE_HOST ph;
    ULONG cutoff;
    ULONG marked;
    ULONG probes;
    ULONG mode;
    XHCI_LOCK_WORD word;
    RDCU_STATUS status;

    for (mode = 0; mode < 3; mode++) {
        caseStart(mode == 0 ? "drain with a frozen sample" :
                  mode == 1 ? "drain with a moving sample beyond 5000 ms" :
                              "drain cap and cancellation on the same look");
        rig();
        ownInit(&own, BulkH, 512);
        CHECK(submit(&own) == RDCU_OK, "accepted");
        ph = Bulk->Host;
        xhciAdaptLock(Obj, &word);
        cutoff = xhciAdaptMarkLocked(Obj, ph, &marked);
        xhciAdaptUnlock(Obj, word);
        CHECK(marked == 1, "one outstanding request");
        FhClockStep = mode == 1 ? 16UL : 1000000UL;
        WaitTicks = 0;
        WaitWhat = WAIT_FROZEN_DRAIN;
        HostA.WaitHook = waitHook;
        probes = 0;
        if (mode == 2) {
            FhStallHook = cancelOnLastProbe;
            FhStallHookContext = &probes;
        }
        status = xhciAdaptWaitSet(Obj, ph, cutoff);
        CHECK(status == (mode == 0 ? RDCU_E_TIMEOUT : RDCU_E_CANCELLED),
              "only a frozen sample without cancellation times out");
        CHECK(WaitTicks == (mode == 1 ? 25000 : 23820) &&
              own.Calls == 0 && listed(Bulk) == 1,
              "the drain leaves transfer ownership intact");
        if (mode == 2) {
            CHECK(probes == 320, "cancellation arrived on the final probe");
        }
        HostA.WaitHook = NULL;
        FhStallHook = NULL;
        FhStallHookContext = NULL;
        HostA.Cancel = RDCU_CANCEL_NONE;
        FhClockStep = 1;
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
        unrig();
        caseEnd();
    }
}

static void testCancel(void)
{
    OWN a;
    OWN b;
    OWN c;
    OWN many[HCD_PIPE_XFERS + 2];
    ULONG i;
    RDCU_U32 n;

    caseStart("step 2: the work form ends every marked transfer first");
    rig();
    ownInit(&a, BulkH, 512);
    ownInit(&b, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK && submit(&b) == RDCU_OK, "accepted");
    AbortHook = abortSubmits;
    CHECK(RdcuXferCancel(BulkH) == RDCU_OK, "the work form answers OK");
    CHECK(Aborts == 1, "one hardware part, the configuration's abort");
    CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED && b.Calls == 1 &&
              b.Status == RDCU_E_CANCELLED,
          "the TDs the ring never completed ended by the hardware part");
    CHECK(LateSubmitted == 2, "the late submit gated: nothing published then");
    CHECK(Published == 3 && Late.Calls == 0 && recOf(Bulk, &Late) != NULL,
          "started after the hardware part, not cancelled, not waited for");
    CHECK(Obj->Core->Hc.Tol.Unreadable == 0 && Bulk->Host->Gate == 0,
          "the gate open");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(Late.Calls == 1 && Late.Status == RDCU_OK, "it completes as usual");
    unrig();
    caseEnd();

    caseStart("step 2: a marked callback submits again");
    rig();
    ownInit(&a, BulkH, 512);
    a.Action = ACT_RESUBMIT;
    CHECK(submit(&a) == RDCU_OK, "accepted");
    CHECK(RdcuXferCancel(BulkH) == RDCU_OK, "the cancel ends");
    CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED,
          "cancelled; its callback submitted it again");
    CHECK(Published == 2 && listed(Bulk) == 1,
          "the new submission gated, then started, not in the set");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 2 && a.Status == RDCU_OK, "and completed");
    unrig();
    caseEnd();

    caseStart("step 2: a callback still running while the work form waits");
    rig();
    ownInit(&a, BulkH, 512);
    a.Action = ACT_LISTED;
    CHECK(submit(&a) == RDCU_OK, "accepted");
    /* Another context holds the completion gate: the cancel's passes are
       owed to it, and it runs them while the work form waits. */
    Obj->GateRunning = 1;
    HostA.WaitHook = waitHook;
    WaitTicks = 0;
    WaitWhat = WAIT_RUN_GATE;
    CHECK(RdcuXferCancel(BulkH) == RDCU_OK, "the cancel ends");
    CHECK(WaitTicks >= 2, "it waited for the holder's pass");
    CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED,
          "the callback ran before the cancel returned");
    CHECK(Obj->GateRunning == 0, "the holder let the gate go");
    HostA.WaitHook = (FH_WAIT_HOOK)0;
    unrig();
    caseEnd();

    caseStart("step 2: waiting transfers ended by the adapter");
    rig();
    for (i = 0; i < HCD_PIPE_XFERS + 2; i++) {
        ownInit(&many[i], BulkH, 512);
        CHECK(submit(&many[i]) == RDCU_OK, "accepted");
    }
    CHECK(Published == HCD_PIPE_XFERS, "two wait");
    n = RdcuXferCancelRequest(BulkH);
    CHECK(n == HCD_PIPE_XFERS + 2, "the request form marks all six");
    CHECK(HostA.Kicks == 1, "a deferred run asked for the adapter's own ends");
    for (i = 0; i < HCD_PIPE_XFERS; i++) {
        CHECK(recOf(Bulk, &many[i]) != NULL &&
                  recOf(Bulk, &many[i])->CancelRequested,
              "each record marked through the core's mark");
    }
    deferred();
    CHECK(many[HCD_PIPE_XFERS].Calls == 1 &&
              many[HCD_PIPE_XFERS + 1].Calls == 1 && many[0].Calls == 0,
          "the waiting ones ended by the next run, before the hardware part");
    CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE && Aborts == 1,
          "the hardware part");
    for (i = 0; i < HCD_PIPE_XFERS + 2; i++) {
        CHECK(many[i].Calls == 1 && many[i].Status == RDCU_E_CANCELLED,
              "each ended once, cancelled");
    }
    CHECK(many[HCD_PIPE_XFERS].Actual == 0 &&
              many[HCD_PIPE_XFERS].Usbd == (RDCU_UPTR)(ULONG)HCD_USBD_CANCELED,
          "a waiting one's end written by the adapter");
    CHECK(Published == HCD_PIPE_XFERS, "no waiting one reached the ring");
    unrig();
    caseEnd();

    caseStart("step 2: the request form, its hardware part by the work entry");
    rig();
    ownInit(&a, BulkH, 512);
    ownInit(&b, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK && submit(&b) == RDCU_OK, "accepted");
    n = RdcuXferCancelRequest(BulkH);
    CHECK(n == 2, "two marked");
    CHECK(HostA.Wakes == 1 && Aborts == 0 && a.Calls == 0,
          "the work entry woken, nothing ended yet");
    ownInit(&c, BulkH, 512);
    CHECK(submit(&c) == RDCU_OK && Published == 2,
          "a later submit accepted and gated");
    CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE && Aborts == 1,
          "the work entry ran the hardware part");
    deferred();
    CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED && b.Calls == 1 &&
              c.Calls == 0 && Published == 3,
          "the set cancelled, the later one started");
    CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE && Aborts == 1,
          "nothing owed again");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(c.Calls == 1 && c.Status == RDCU_OK, "it completes");
    unrig();
    caseEnd();

    caseStart("step 2: two overlapping cancels");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    ReqFromHook = -1;
    AbortHook = abortRequests;
    CHECK(RdcuXferCancel(BulkH) == RDCU_OK, "the first, the work form, ends");
    CHECK(ReqFromHook == 2,
          "the second, asked during the first's hardware part, marked the "
          "first's transfer and the one gated since");
    CHECK(Late.Calls == 1 && Late.Status == RDCU_E_CANCELLED &&
              Late.Actual == 0,
          "the gated one is the second's: ended by the adapter");
    CHECK(Bulk->Host->Gate == 1 && Bulk->Host->HwCount == 1,
          "the gate stays closed for the second's hardware part");
    AbortHook = NULL;
    ownInit(&c, BulkH, 512);
    CHECK(submit(&c) == RDCU_OK && recOf(Bulk, &c) == NULL,
          "a submit now is gated");
    CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE && Aborts == 2,
          "the second's hardware part");
    CHECK(Bulk->Host->Gate == 0 && recOf(Bulk, &c) != NULL && c.Calls == 0,
          "the gate open: the gated one started");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && c.Calls == 1 && c.Status == RDCU_OK,
          "each once");
    unrig();
    caseEnd();

    caseStart("step 2: the hardware part failing");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    AbortMode = ABORT_FAIL;
    AbortHook = abortSubmits;
    HostA.WaitHook = waitHook;
    WaitTicks = 0;
    WaitWhat = WAIT_LIMIT;
    CHECK(RdcuXferCancel(BulkH) == RDCU_E_IO,
          "the cancel reports the hardware failure");
    CHECK(WaitTicks == 0, "the cancel never waited for the drain");
    HostA.Cancel = RDCU_CANCEL_NONE;
    WaitWhat = 0;
    CHECK(Bulk->Paused != 0, "the pipe left paused, as the abort leaves it");
    CHECK(a.Calls == 0, "the marked transfer still the core's");
    HcdIoDrainPipe(Core, Bulk, HCD_USBD_DEVICE_GONE);
    deferred();
    CHECK(a.Calls == 1 && a.Status == RDCU_E_GONE,
          "the marked transfer ended by the reset's drain");
    CHECK(Late.Calls == 1 && Published == 1,
          "the gated one held behind the pause, then drained");
    HostA.WaitHook = (FH_WAIT_HOOK)0;
    unrig();
    caseEnd();

    caseStart("step 2: the work form ended by the cancel word");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    AbortMode = ABORT_MARK_ONLY;
    HostA.WaitHook = waitHook;
    WaitTicks = 0;
    WaitWhat = WAIT_CANCEL;
    CHECK(RdcuXferCancel(BulkH) == RDCU_E_CANCELLED,
          "RDCU_E_CANCELLED: the wait ended by the cancel word");
    CHECK(a.Calls == 0, "the marked transfer not yet ended");
    HostA.Cancel = RDCU_CANCEL_NONE;
    HostA.WaitHook = (FH_WAIT_HOOK)0;
    ringDone(Bulk, 0, HCD_USBD_CANCELED);
    CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED, "ended later, once");
    unrig();
    caseEnd();

    caseStart("step 2: a pipe's teardown waits out a callback");
    rig();
    ownInit(&a, BulkH, 512);
    a.Action = ACT_PIPEBUSY;
    CHECK(submit(&a) == RDCU_OK, "accepted");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1, "completed");
    {
        XHCI_LOCK_WORD w;

        XhciControllerLockAcquire(&Core->Hc, &w);
        CHECK(HcdPipeWaiting(Bulk) == 0, "idle once the callback returned");
        XhciControllerLockRelease(&Core->Hc, w);
    }
    unrig();
    caseEnd();

    caseStart("step 2: a pipe with only a hardware part owed is busy");
    rig();
    {
        XHCI_LOCK_WORD w;

        CHECK(RdcuXferCancelRequest(BulkH) == 0, "nothing to mark");
        XhciControllerLockAcquire(&Core->Hc, &w);
        CHECK(HcdPipeWaiting(Bulk) == 1, "busy while its hardware part is owed");
        XhciControllerLockRelease(&Core->Hc, w);
        CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE && Aborts == 1,
              "the part run");
        XhciControllerLockAcquire(&Core->Hc, &w);
        CHECK(HcdPipeWaiting(Bulk) == 0, "then idle");
        XhciControllerLockRelease(&Core->Hc, w);
    }
    unrig();
    caseEnd();

    /* record 0123: a callback's cancel during a streams close owes the work
       entry nothing on a pipe closed or a device gone: the close is the work
       entry, and waits for that part inside its own drain */
    caseStart("record 0123: a request cancel on a closed pipe owes no part");
    {
        ULONG gone;

        for (gone = 0; gone < 2; gone++) {
            rig();
            ownInit(&a, BulkH, 512);
            CHECK(submit(&a) == RDCU_OK, "accepted");
            if (gone) {
                Dev->Gone = 1;
            } else {
                Bulk->Closed = 1;
            }
            CHECK(RdcuXferCancelRequest(BulkH) == 1, "marked");
            CHECK(!Bulk->Host->OwedLinked && Bulk->Host->Gate == 0 &&
                      Bulk->Host->HwCount == 0 && IsListEmpty(&Obj->HwOwed),
                  "no part owed, no gate kept");
            HcdIoDrainPipe(Core, Bulk, HCD_USBD_CANCELED);
            deferred();
            CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED, "drained once");
            Dev->Gone = 0;
            unrig();
        }
    }
    caseEnd();

    caseStart("step 2: a pipe's last drain with a request-form cancel owed");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    CHECK(RdcuXferCancelRequest(BulkH) == 1, "marked; the hardware part owed");
    ownInit(&c, BulkH, 512);
    CHECK(submit(&c) == RDCU_OK && recOf(Bulk, &c) == NULL, "a later one gated");
    {
        XHCI_LOCK_WORD w;

        XhciControllerLockAcquire(&Core->Hc, &w);
        CHECK(HcdPipeWaiting(Bulk) == 1, "busy while the part is owed");
        XhciControllerLockRelease(&Core->Hc, w);
        Bulk->Closed = 1;
        HcdIoDrainPipe(Core, Bulk, HCD_USBD_CANCELED);
        deferred();
        CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED && c.Calls == 1 &&
                  c.Status == RDCU_E_CANCELLED,
              "the drained one and the gated one ended");
        CHECK(!Bulk->Host->OwedLinked && Bulk->Host->Gate == 0 &&
                  IsListEmpty(&Obj->HwOwed),
              "the owed hardware part dropped with its gate count");
        XhciControllerLockAcquire(&Core->Hc, &w);
        CHECK(HcdPipeWaiting(Bulk) == 0, "nothing left for the pipe's free");
        XhciControllerLockRelease(&Core->Hc, w);
        CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE && Aborts == 0,
              "the work entry touches the pipe no more");
        Bulk->Closed = 0;
    }
    unrig();
    caseEnd();

    caseStart("step 2: a hold while the hardware part's wait runs");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    AbortMode = ABORT_NO_DRAIN;
    HostA.WaitHook = waitHook;
    WaitTicks = 0;
    WaitWhat = WAIT_HOLD;
    CHECK(RdcuXferCancel(BulkH) == RDCU_OK, "the cancel ends");
    CHECK(WaitTicks < 60, "the abort's wait ended on the hold");
    CHECK(a.Calls == 0 && listed(Bulk) == 0, "held: its node left the list");
    deferred();
    CHECK(HostA.KeptCount == 1 && HostA.KeptXfer[0] == &a.X && a.Calls == 0,
          "told kept, the owner's transfer, never completed");
    HostA.WaitHook = (FH_WAIT_HOOK)0;
    unrig();
    caseEnd();

    /* A failed Stop Endpoint inside ABORT_PIPE (xhci_cfgctl.c's
       cfgStopBounded: an endpoint left Running). The abort leaves the pipe
       paused and asks the device cycle or the controller's recovery whose
       drain ends what it marked; both run later on the controller's own
       thread, the one the work form runs on (cfgDispatch). xHCI98 answered
       the abort at once with the internal error (hcd_cfg.c 5186-5193,
       7738, 7758). Here nothing ends the marked transfer: the wait is
       bounded by the cancel word after WAIT_LIMIT_MS, and the check is
       that the work form returned the failure before that, not waiting on
       the recovery. */
    caseStart("s1_abort_failed_stop_bounded: a failed Stop does not wait "
              "on recovery");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    AbortMode = ABORT_FAIL;
    HostA.WaitHook = waitHook;
    WaitTicks = 0;
    WaitWhat = WAIT_LIMIT;
    {
        RDCU_STATUS st;

        st = RdcuXferCancel(BulkH);
        CHECK(Aborts == 1, "one hardware part, which failed");
        CHECK(st == RDCU_E_IO, "the hardware failure reaches the caller");
        CHECK(WaitTicks == 0 && a.Calls == 0 && listed(Bulk) == 1,
              "the transfer stays outstanding without a wait");
    }
    HostA.Cancel = RDCU_CANCEL_NONE;
    WaitWhat = 0;
    CHECK(Bulk->Paused != 0, "the pipe left paused, as the abort leaves it");
    /* The recovery's drain, as the controller thread would run it. */
    HcdIoDrainPipe(Core, Bulk, HCD_USBD_DEVICE_GONE);
    deferred();
    CHECK(a.Calls == 1 && listed(Bulk) == 0,
          "the marked transfer ended once, by the recovery's drain");
    HostA.WaitHook = (FH_WAIT_HOOK)0;
    unrig();
    caseEnd();

    caseStart("s1_abort_failed_stop_empty_set: a failed Stop with nothing "
              "marked is not reported as success");
    rig();
    AbortMode = ABORT_FAIL;
    HostA.WaitHook = waitHook;
    WaitTicks = 0;
    WaitWhat = WAIT_LIMIT;
    {
        RDCU_STATUS st;

        st = RdcuXferCancel(BulkH);
        CHECK(Aborts == 1, "one hardware part, which failed");
        CHECK(st == RDCU_E_IO, "the empty abort reports the failure");
    }
    HostA.Cancel = RDCU_CANCEL_NONE;
    WaitWhat = 0;
    HostA.WaitHook = (FH_WAIT_HOOK)0;
    unrig();
    caseEnd();

    caseStart("s1_abort_failed_stop_twice: retry while still paused");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    AbortMode = ABORT_FAIL;
    HostA.WaitHook = waitHook;
    WaitWhat = WAIT_LIMIT;
    WaitTicks = 0;
    CHECK(RdcuXferCancel(BulkH) == RDCU_E_IO, "first abort fails");
    CHECK(Aborts == 1 && Bulk->Paused == 1 && a.Calls == 0,
          "one pause held and the transfer still pending");

    HostA.Cancel = RDCU_CANCEL_NONE;
    WaitTicks = 0;
    CHECK(RdcuXferCancel(BulkH) == RDCU_E_IO, "the second Stop also fails");
    CHECK(Aborts == 2 && Bulk->Paused == 2, "the second abort takes a pause");
    CHECK(WaitTicks == 0 && a.Calls == 0 && listed(Bulk) == 1,
          "the second abort leaves the transfer outstanding without a wait");

    HostA.Cancel = RDCU_CANCEL_NONE;
    WaitWhat = 0;
    HostA.WaitHook = (FH_WAIT_HOOK)0;
    HcdIoDrainPipe(Core, Bulk, HCD_USBD_DEVICE_GONE);
    deferred();
    CHECK(a.Calls == 1 && a.Status == RDCU_E_GONE && listed(Bulk) == 0,
          "the recovery drain ends the transfer once");
    unrig();
    caseEnd();
}

/* ---- The completion gate ---------------------------------------------- */

static OWN Arrive;

/* Another context's request, made once the gate's holder has let the
 * lock go after its last look: a TD retired and a run asked. */
static void arrivalHook(RDCU_HOST *host, void *context)
{
    XHCI_LOCK_WORD w;
    PXHCI_TRANSFER t;
    int ctx;

    (void)host;
    (void)context;
    t = Bulk->Queue->Tail;
    if (t == NULL) {
        return;
    }
    (VOID)XhciXferQueueRemove(Bulk->Queue, t);
    t->BytesTransferred = 512;
    ctx = FhContext();
    FhSetContext(FH_CTX_DEFERRED);
    XhciControllerLockAcquire(&Core->Hc, &w);
    HcdIoRetired(Core, t);
    XhciControllerLockRelease(&Core->Hc, w);
    RdcuCtlDeferred(Ctl);
    FhSetContext(ctx);
}

static int KeptInGate;

static void keptHook(RDCU_HOST *host, RDCU_XFER *xfer, void *context)
{
    (void)host;
    (void)xfer;
    (void)context;
    KeptInGate += Obj->GateRunning ? 1 : 0;
    if (context == (void *)1) {
        /* The arrival placed after the holder's last look. */
        FhCtlUnlockHook = arrivalHook;
    } else if (context == (void *)2) {
        /* A TD retired and a run asked while the kept end holds the
           gate: owed. */
        arrivalHook(host, RDCU_NULL);
    }
}

static void testGate(void)
{
    OWN a;
    OWN b;
    OWN p;
    XHCI_LOCK_WORD w;

    caseStart("step 2: a run while another holds the gate is owed");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    Obj->GateRunning = 1;
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 0 && Obj->GateOwed == 1,
          "the deferred run owed to the run that holds the gate");
    FhSetContext(FH_CTX_DEFERRED);
    xhciAdaptGateHeld(Obj);
    FhSetContext(FH_CTX_WORK);
    CHECK(a.Calls == 1 && Obj->GateRunning == 0 && Obj->GateOwed == 0,
          "run by the holder, once");
    unrig();
    caseEnd();

    caseStart("step 2: the core's work paths ask a run; the stop's work runs it");
    rig();
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    {
        PXHCI_TRANSFER t = Bulk->Queue->Head;

        (VOID)XhciXferQueueRemove(Bulk->Queue, t);
        t->BytesTransferred = 512;
        XhciControllerLockAcquire(&Core->Hc, &w);
        HcdIoRetired(Core, t);
        XhciControllerLockRelease(&Core->Hc, w);
    }
    HostA.Kicks = 0;
    HcdIoDeferred((struct _HCD_CONTROLLER *)(PVOID)&HostA);
    CHECK(a.Calls == 0 && HostA.Kicks == 1,
          "from work: a deferred run asked, no callback here");
    Obj->StopWork = 1;
    WorkCallbackOk = 1;
    HcdIoDeferred((struct _HCD_CONTROLLER *)(PVOID)&HostA);
    CHECK(a.Calls == 1 && HostA.Kicks == 1,
          "the stop's own work context runs the gate itself");
    unrig();
    caseEnd();

    caseStart("step 2: a pass asked from inside a callback");
    rig();
    ownInit(&a, BulkH, 512);
    ownInit(&b, BulkH, 512);
    a.Action = ACT_DEFER;
    b.Action = ACT_DEFER;
    CHECK(submit(&a) == RDCU_OK && submit(&b) == RDCU_OK, "accepted");
    Nested = 0;
    {
        PXHCI_TRANSFER t1 = Bulk->Queue->Head;
        PXHCI_TRANSFER t2 = t1->Next;

        Bulk->Queue->Head = NULL;
        Bulk->Queue->Tail = NULL;
        Bulk->Queue->Count = 0;
        XhciControllerLockAcquire(&Core->Hc, &w);
        HcdIoRetired(Core, t1);
        XhciControllerLockRelease(&Core->Hc, w);
        deferred();
        CHECK(a.Calls == 1 && Nested == 0, "a's callback ran, nothing nested");
        XhciControllerLockAcquire(&Core->Hc, &w);
        HcdIoRetired(Core, t2);
        XhciControllerLockRelease(&Core->Hc, w);
    }
    deferred();
    CHECK(b.Calls == 1 && Nested == 0 && Obj->GateRunning == 0,
          "b's too; each callback's own request owed, not nested");
    unrig();
    caseEnd();

    caseStart("step 2: a request as the holder lets the gate go");
    rig();
    ownInit(&p, BulkH, 512);
    ownInit(&Arrive, BulkH, 512);
    CHECK(submit(&p) == RDCU_OK && submit(&Arrive) == RDCU_OK, "accepted");
    /* p held, as an unproven halt holds it; its notice is the last thing
       the holder does before its last look. */
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &p)) == 1, "p held");
    XhciControllerLockRelease(&Core->Hc, w);
    HostA.KeptHook = keptHook;
    HostA.KeptHookContext = (void *)1;
    KeptInGate = 0;
    deferred();
    CHECK(HostA.KeptCount == 1 && KeptInGate == 1,
          "the notice told inside the gate");
    CHECK(Arrive.Calls == 1 && Arrive.Status == RDCU_OK,
          "the request that came as the gate was let go was run");
    CHECK(Obj->GateRunning == 0 && Obj->GateOwed == 0, "the gate free");
    HostA.KeptHook = (FH_KEPT_HOOK)0;
    unrigKept(1);
    caseEnd();

    caseStart("step 2: the kept end alone at the gate");
    rig();
    /* The kept end is the stop's (RdcuCtlRelease): what it runs, it runs
       in that work context. */
    WorkCallbackOk = 1;
    ownInit(&p, BulkH, 512);
    ownInit(&a, BulkH, 512);
    CHECK(submit(&p) == RDCU_OK && submit(&a) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &p)) == 1, "p held");
    XhciControllerLockRelease(&Core->Hc, w);
    /* Another context holds the gate and lets it go at the end's second
       sleep; the end's notice of p asks a run (a's TD retired), which is
       owed and run as the end leaves the gate. */
    Obj->GateRunning = 1;
    HostA.WaitHook = waitHook;
    WaitTicks = 0;
    WaitWhat = WAIT_LEAVE_GATE;
    HostA.KeptHook = keptHook;
    HostA.KeptHookContext = (void *)2;
    KeptInGate = 0;
    {
        RDCU_U32 was = RdcuSvcClockMs();

        HcdCtlKeptEnd((struct _HCD_CONTROLLER *)(PVOID)&HostA);
        CHECK(RdcuSvcClockMs() - was >= 2, "the end waited for the gate");
    }
    CHECK(HostA.KeptDoneCount == 1 && HostA.KeptCount == 1 && KeptInGate == 1,
          "the end told inside the gate and done once");
    CHECK(a.Calls == 1 && Obj->GateRunning == 0 && Obj->GateOwed == 0,
          "what was owed meanwhile run as the end left the gate");
    HostA.WaitHook = (FH_WAIT_HOOK)0;
    HostA.KeptHook = (FH_KEPT_HOOK)0;
    unrigKept(1);
    caseEnd();
}

/* ---- Design record 0067: the pass in the asking context --------------- */

/* The oldest TD of the pipe retired with `bytes`, success, its record on
 * the done list; no pass run. */
static void retireTd(PHCD_PIPE pipe, ULONG bytes, int last);

static void retire(PHCD_PIPE pipe, ULONG bytes)
{
    retireTd(pipe, bytes, 0);
}

/* The newest TD instead, behind a held one. */
static void retireLast(PHCD_PIPE pipe, ULONG bytes)
{
    retireTd(pipe, bytes, 1);
}

static void retireTd(PHCD_PIPE pipe, ULONG bytes, int last)
{
    PXHCI_TRANSFER t;
    XHCI_LOCK_WORD w;

    t = last ? pipe->Queue->Tail : pipe->Queue->Head;
    CHECK(t != NULL, "a TD on the ring to retire");
    if (t == NULL) {
        return;
    }
    (VOID)XhciXferQueueRemove(pipe->Queue, t);
    t->BytesTransferred = bytes;
    t->UsbdStatus = XHCI_USBD_STATUS_SUCCESS;
    XhciControllerLockAcquire(&Core->Hc, &w);
    HcdIoRetired(Core, t);
    XhciControllerLockRelease(&Core->Hc, w);
}

static void asked(void)
{
    HcdIoDeferred((struct _HCD_CONTROLLER *)(PVOID)&HostA);
}

/* At the submit's unlock, before its record is started: the controller
 * latched shut, so the start ends the record through the done list and
 * asks a pass inside the submit's own chain (XhciXferStart). */
static void shutHook(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    Core->ShutLatched = 1;
}

/* At a kept notice: a pass asked by another context meanwhile. */
static int TellAsked;

static void tellAskHook(RDCU_HOST *host, RDCU_XFER *xfer, void *context)
{
    (void)host;
    (void)xfer;
    (void)context;
    TellAsked = (Obj->TellBusy != 0) ? 1 : 0;
    retireLast(Bulk, 512);
    WorkCallbackOk = 1;
    asked();
    WorkCallbackOk = 0;
}

/* The close published by another processor right after a pass's last hold
 * (Passes back to zero with a notice owed), as xhciAdaptCtlClose would
 * publish it once that hold lets the lock go: the kicks counted then. Any
 * earlier unlock arms the hook again. */
static int KicksAtClose;

static void closeHook(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    if (Obj->Passes == 0 && Obj->TellOwed) {
        Obj->Closed = 1;
        KicksAtClose = HostA.Kicks;
        return;
    }
    FhCtlUnlockHook = closeHook;
}

/* The event drain asks for a slot completion pass even with no event. */
static void lifeDrainSubmit(PXHCI_EXTENSION ext)
{
    (void)ext;
    if (Bulk->Queue->Head != NULL) {
        retire(Bulk, 512);
    }
    asked();
}

static void testDeferredDuringSubmit(void)
{
    OWN transfer;
    ULONG runs;
    int kicks;

    caseStart("an interrupted submit does not keep empty drains queued");
    rig();
    Obj->AtOnce = 1;
    ownInit(&transfer, BulkH, 512);
    CHECK(submit(&transfer) == RDCU_OK, "accepted");
    HostA.Kicks = 0;
    LifeDrainHook = lifeDrainSubmit;
    /* Keep the submitter suspended while the single processor runs DPCs.
     * The first run comes from the interrupt. Only a new kick permits
     * a subsequent run. */
    xhciAdaptSubmitting(Obj, 1);
    for (runs = 0; runs < 8; runs++) {
        kicks = HostA.Kicks;
        deferred();
        if (HostA.Kicks == kicks) {
            break;
        }
    }
    CHECK(transfer.Calls == 1 && transfer.Status == RDCU_OK,
          "the first deferred entry completed the transfer once");
    CHECK(runs == 1 && HostA.Kicks == 1 && Obj->Submitting == 1,
          "the next empty drain stopped queueing while the submit was paused");
    xhciAdaptSubmitting(Obj, -1);
    LifeDrainHook = 0;
    unrig();
    caseEnd();
}

static void serializedGateDone(RDCU_XFER *xfer)
{
    CHECK(Obj->GateRunning, "the deferred entry still holds the gate");
    ownDone(xfer);
}

static void serializedKeptHook(RDCU_HOST *host, RDCU_XFER *xfer, void *context)
{
    OWN *transfer = (OWN *)context;
    int ctx = FhContext();

    (void)host;
    (void)xfer;
    CHECK(Obj->GateRunning && !Obj->GateOwed,
          "the deferred entry owns the gate during the notice");
    /* Model another context publishing a completion and asking for a
     * pass after the owner's completion scan, while it tells the notice. */
    FhSetContext(FH_CTX_WORK);
    retireLast(Bulk, 512);
    asked();
    FhSetContext(ctx);
    CHECK(Obj->GateRunning && Obj->GateOwed && transfer->Calls == 0 &&
              HostA.Kicks == 0,
          "the late request leaves the completion with the gate owner");
}

/* The deferred entry is still in its drain, before it takes the gate.
 * Model a work entry publishing a completion while that drain is paused. */
static void serializedWorkDrain(PXHCI_EXTENSION ext)
{
    int ctx = FhContext();

    (void)ext;
    CHECK(ctx == FH_CTX_DEFERRED && !Obj->AtOnce && !Obj->GateRunning &&
              !Obj->Submitting,
          "the serialized drain is before its gate with no submit active");
    FhSetContext(FH_CTX_WORK);
    retire(Bulk, 512);
    CHECK(!IsListEmpty(&Core->DoneList), "work queued a completion");
    asked();
    FhSetContext(ctx);
    CHECK(HostA.Kicks == 0, "work during the serialized drain needs no kick");
}

static void testSerializedWorkDrain(void)
{
    OWN during;
    OWN after;

    caseStart("work asks during and after a serialized deferred drain");
    rig();
    ownInit(&during, BulkH, 512);
    during.X.Complete = serializedGateDone;
    CHECK(submit(&during) == RDCU_OK, "accepted during-drain transfer");
    HostA.Kicks = 0;
    LifeDrainHook = serializedWorkDrain;
    deferred();
    LifeDrainHook = 0;
    CHECK(during.Calls == 1 && during.Status == RDCU_OK && during.Actual == 512 &&
              IsListEmpty(&Core->DoneList) && !Obj->GateRunning && !Obj->GateOwed,
          "the marked entry services the work exactly once and clears the gate");

    ownInit(&after, BulkH, 512);
    after.X.Complete = serializedGateDone;
    CHECK(submit(&after) == RDCU_OK, "accepted after-drain transfer");
    HostA.Kicks = 0;
    CHECK(FhContext() == FH_CTX_WORK, "the drain returned to work context");
    retire(Bulk, 512);
    asked();
    CHECK(HostA.Kicks == 1 && after.Calls == 0,
          "work after the drain asks the host for a new deferred entry");
    deferred();
    CHECK(during.Calls == 1 && after.Calls == 1 && after.Status == RDCU_OK &&
              after.Actual == 512 && IsListEmpty(&Core->DoneList),
          "the new entry completes only the after-drain transfer");
    unrig();
    caseEnd();
}

static void testSerializedDeferred(void)
{
    OWN transfer;
    OWN kept;
    XHCI_LOCK_WORD w;

    caseStart("the serialized drain services its own completion batch");
    rig();
    CHECK(!Obj->AtOnce, "host uses the serialized gate");
    ownInit(&transfer, BulkH, 512);
    CHECK(submit(&transfer) == RDCU_OK, "accepted");
    HostA.Kicks = 0;
    LifeDrainHook = lifeDrainSubmit;
    deferred();
    CHECK(transfer.Calls == 1 && transfer.Status == RDCU_OK,
          "the real drain completes the transfer once");
    CHECK(HostA.Kicks == 0, "the completion batch needs no extra kick");
    HostA.Kicks = 0;
    deferred();
    CHECK(transfer.Calls == 1 && HostA.Kicks == 0,
          "an empty serialized drain does not kick");
    LifeDrainHook = 0;
    ownInit(&transfer, BulkH, 512);
    CHECK(submit(&transfer) == RDCU_OK, "accepted");
    retire(Bulk, 512);
    asked();
    CHECK(HostA.Kicks == 1 && transfer.Calls == 0,
          "work outside the drain still asks the host for a deferred entry");
    deferred();
    CHECK(transfer.Calls == 1 && transfer.Status == RDCU_OK,
          "the requested entry completes the transfer once");
    unrig();
    caseEnd();

    caseStart("a serialized request defers to the real gate owner");
    rig();
    ownInit(&kept, BulkH, 512);
    ownInit(&transfer, BulkH, 512);
    transfer.X.Complete = serializedGateDone;
    CHECK(submit(&kept) == RDCU_OK && submit(&transfer) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &kept)) == 1, "transfer held");
    XhciControllerLockRelease(&Core->Hc, w);
    HostA.KeptHook = serializedKeptHook;
    HostA.KeptHookContext = &transfer;
    HostA.Kicks = 0;
    deferred();
    HostA.KeptHook = (FH_KEPT_HOOK)0;
    CHECK(HostA.KeptCount == 1 && transfer.Calls == 1 && transfer.Status == RDCU_OK &&
              !Obj->GateOwed && !Obj->GateRunning && HostA.Kicks == 0,
          "the deferred entry services the debt within its gate hold");
    deferred();
    CHECK(transfer.Calls == 1, "a later entry does not duplicate the completion");
    unrigKept(1);
    caseEnd();
}

/* The lifecycle fake models the staging handoff to the adapter. */
static int StageRetryOnce;

static void stageCopyOut(PXHCI_CORE hc)
{
    PLIST_ENTRY entry;
    PHCD_XFER x;
    XHCI_LOCK_WORD w;

    if (StageRetryOnce) {
        /* Model a full staging budget. The staging-copy suite drives
         * the production budget requeue and its kick. */
        CHECK(Obj->InDeferredDrain, "the modeled retry kicks while the drain is marked");
        StageRetryOnce = 0;
        hc->StagePending = 1;
        RdcuSvcKick(&HostA);
        return;
    }
    entry = RemoveHeadList(&hc->StageCopyQueue);
    x = CONTAINING_RECORD(entry, HCD_XFER, Link);
    x->StageCopied = 1;
    x->State = HCD_XFER_DONE;
    XhciControllerLockAcquire(&hc->Hc, &w);
    InsertTailList(&hc->DoneList, entry);
    XhciControllerLockRelease(&hc->Hc, w);
    asked();
}

static void testSerializedStageCopy(int retry)
{
    OWN transfer;
    PHCD_XFER x;

    caseStart(retry ? "serialized adapter preserves a modeled staging retry kick" :
                      "serialized staging services its own copy-out");
    rig();
    InitializeListHead(&Core->StageCopyQueue);
    Dev->Pipes[Bulk->Dci] = NULL;
    Bulk->Dci = 5;
    Bulk->EndpointAddress = 0x82;
    Dev->Pipes[Bulk->Dci] = Bulk;
    ownInit(&transfer, BulkH, 512);
    transfer.X.Direction = RDCU_DIR_IN;
    transfer.X.Complete = serializedGateDone;
    CHECK(submit(&transfer) == RDCU_OK, "accepted IN transfer");
    x = recOf(Bulk, &transfer);
    CHECK(x != NULL, "the IN transfer has a record");
    if (x != NULL) {
        /* Model an IN retired earlier whose copy-out is still pending. */
        retire(Bulk, 512);
        RemoveEntryList(&x->Link);
        x->StageState = HCD_STAGE_S_COPY_PENDING;
        InsertTailList(&Core->StageCopyQueue, &x->Link);
        Core->StagePending = 1;
        StageRetryOnce = retry;
        LifeStageHook = stageCopyOut;
        HostA.Kicks = 0;
        deferred();
        CHECK(!Obj->InDeferredDrain, "the first staging entry clears the drain mark");
        if (retry) {
            CHECK(HostA.Kicks == 1 && Core->StagePending &&
                      !IsListEmpty(&Core->StageCopyQueue) && transfer.Calls == 0,
                  "the adapter preserves one modeled staging retry kick");
            deferred();
            CHECK(!Obj->InDeferredDrain, "the staging retry clears the drain mark");
        } else {
            CHECK(HostA.Kicks == 0, "the staging completion needs no extra kick");
        }
        CHECK(transfer.Calls == 1 && transfer.Status == RDCU_OK &&
                  transfer.Actual == 512 && IsListEmpty(&Core->StageCopyQueue) &&
                  IsListEmpty(&Core->DoneList) && !Core->StagePending,
              "the deferred gate delivers the copy-out once");
    }
    unrig();
    caseEnd();
}

static OWN *StageCancelled;

static void stageCancel(PXHCI_CORE hc)
{
    int ctx = FhContext();

    (void)hc;
    CHECK(ctx == FH_CTX_DEFERRED && !Obj->GateRunning,
          "staging runs in deferred context before the gate");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuXferCancelOne(BulkH, &StageCancelled->X) == RDCU_TRUE,
          "work cancels the gated transfer");
    FhSetContext(ctx);
    CHECK(StageCancelled->Calls == 0, "the cancel leaves delivery to the gate");
}

static void testOffDelay(void)
{
    RDCU_U32 start;

    caseStart("standalone work delay survives cancellation");
    start = RdcuSvcClockMs();
    xadaptOffSuspDelay(&HostA, 3);
    CHECK(RdcuSvcClockMs() - start == 3 && HostA.Sleeps == 1,
          "an ordinary wait uses the contract sleep");

    HostA.Cancel = RDCU_CANCEL_STOPPING;
    start = RdcuSvcClockMs();
    xadaptOffSuspDelay(&HostA, 1);
    CHECK(RdcuSvcClockMs() - start == 1,
          "a cancelled work tick still takes one millisecond");

    HostA.Cancel = RDCU_CANCEL_GONE;
    start = RdcuSvcClockMs();
    xadaptOffSuspDelay(&HostA, 10);
    CHECK(RdcuSvcClockMs() - start == 10,
          "a cancelled hub poll still takes ten milliseconds");
    caseEnd();
}

/* Context: host test work, no lock held. */
static void testOffFrozenClock(void)
{
    volatile RDCU_U32 acked;
    int before;

    caseStart("off-host diagnostic waits with a frozen sample");
    rig();
    FhClockStep = 1000000UL;
    before = HostA.Sleeps;
    RdcuSvcXhciTestWaitTurn(&HostA);
    CHECK(HostA.Sleeps - before == 5 &&
          strcmp(FhLogLast, "test.turn.poll.cap") == 0,
          "the diagnostic turn charges each completed 100 ms sleep");
    acked = 0;
    before = HostA.Sleeps;
    RdcuSvcXhciTestWaitDelivery(&HostA, NULL, &acked);
    CHECK(HostA.Sleeps - before == 401 && !acked &&
          strcmp(FhLogLast, "test.delivery.poll.cap") == 0,
          "delivery times out with no acknowledgement");
    FhClockStep = 1;
    unrig();
    caseEnd();
}

static void testSerializedStageCancel(void)
{
    OWN transfer;

    caseStart("serialized staging covers a work-context cancel");
    rig();
    Bulk->Host->Gate = 1;
    ownInit(&transfer, BulkH, 512);
    transfer.X.Complete = serializedGateDone;
    CHECK(submit(&transfer) == RDCU_OK, "accepted behind the gate");
    StageCancelled = &transfer;
    LifeStageHook = stageCancel;
    Core->StagePending = 1;
    HostA.Kicks = 0;
    deferred();
    CHECK(!Obj->InDeferredDrain, "the staging cancel entry clears the drain mark");
    CHECK(HostA.Kicks == 0, "the staging cancel needs no extra kick");
    CHECK(transfer.Calls == 1 && transfer.Status == RDCU_E_CANCELLED &&
              IsListEmpty(&Obj->Ended),
          "the same deferred gate delivers the cancellation once");
    Bulk->Host->Gate = 0;
    deferred();
    CHECK(!Obj->InDeferredDrain, "the later entry clears the drain mark");
    CHECK(transfer.Calls == 1, "a later entry cannot deliver the cancel again");
    unrig();
    caseEnd();
}

/* Pause the cancel after it ends a gated node, before its own kick. */
static void endedAskHook(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    CHECK(Obj->Submitting == 1 && IsListEmpty(&Core->DoneList) &&
              !IsListEmpty(&Obj->Ended),
          "the cancel has only a local end ready while counted");
    asked();
    CHECK(HostA.Kicks == 1, "the local end alone requests a deferred pass");
}

static void testEndedDuringSubmit(void)
{
    OWN cancelled;

    caseStart("a cancel can ask a pass for an adapter-owned end");
    rig();
    Obj->AtOnce = 1;
    Bulk->Host->Gate = 1;
    ownInit(&cancelled, BulkH, 512);
    CHECK(submit(&cancelled) == RDCU_OK, "accepted behind the gate");
    FhCtlUnlockHook = endedAskHook;
    CHECK(RdcuXferCancelOne(BulkH, &cancelled.X) == RDCU_TRUE &&
              cancelled.Calls == 0,
          "ended by the cancel with its callback still pending");
    deferred();
    CHECK(cancelled.Calls == 1 && cancelled.Status == RDCU_E_CANCELLED &&
              IsListEmpty(&Obj->Ended),
          "the deferred pass delivers the local end once");
    Bulk->Host->Gate = 0;
    unrig();
    caseEnd();
}

/* The work pass is in its local-ends phase when its callback submits.
 * Pause at the submit's unlock and let the interrupt retire another TD. */
static void refusedDrain(PXHCI_EXTENSION ext)
{
    (void)ext;
    if (IsListEmpty(&Core->DoneList)) {
        retireLast(Bulk, 512);
    }
    asked();
}

static void interruptedPassHook(RDCU_HOST *host, void *context)
{
    ULONG runs;
    int kicks;

    (void)host;
    (void)context;
    CHECK(Obj->Passes == 1 && Obj->Submitting == 1,
          "the work pass is paused inside its callback's submit");
    /* The earlier DPC could not tell the kept transfer while a pass ran. */
    deferred();
    CHECK(Obj->TellOwed && HostA.KeptCount == 0, "the kept notice is owed");
    LifeDrainHook = refusedDrain;
    HostA.Kicks = 0;
    for (runs = 0; runs < 8; runs++) {
        kicks = HostA.Kicks;
        deferred();
        if (HostA.Kicks == kicks) {
            break;
        }
    }
    LifeDrainHook = 0;
    CHECK(runs == 0 && HostA.Kicks == 0 && Obj->TellOwed &&
              Obj->PassOwed && !IsListEmpty(&Core->DoneList),
          "the refused pass owes service without requeueing until last out");
    HostA.Kicks = 0;
}

static OWN RefusedNext;

static void submitInWorkPass(RDCU_XFER *xfer)
{
    ownDone(xfer);
    ownInit(&RefusedNext, BulkH, 512);
    FhCtlUnlockHook = interruptedPassHook;
    /* The pipe gate keeps this nested submission off the ring. */
    CHECK(submit(&RefusedNext) == RDCU_OK, "the callback's submit resumed");
}

static void testRefusedPassDuringSubmit(void)
{
    OWN kept;
    OWN done;
    OWN starter;
    XHCI_LOCK_WORD w;

    caseStart("a refused pass does not keep an interrupted submit queued");
    rig();
    Obj->AtOnce = 1;
    ownInit(&kept, BulkH, 512);
    ownInit(&done, BulkH, 512);
    CHECK(submit(&kept) == RDCU_OK && submit(&done) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &kept)) == 1, "transfer held");
    XhciControllerLockRelease(&Core->Hc, w);
    Bulk->Host->Gate = 1;
    ownInit(&starter, BulkH, 512);
    starter.X.Complete = submitInWorkPass;
    CHECK(submit(&starter) == RDCU_OK, "accepted behind the gate");
    CHECK(RdcuXferCancelOne(BulkH, &starter.X) == RDCU_TRUE, "locally ended");

    WorkCallbackOk = 1;
    asked();
    WorkCallbackOk = 0;
    CHECK(starter.Calls == 1 && done.Calls == 0 && Obj->Passes == 0 &&
              Obj->Submitting == 0 && HostA.Kicks == 1,
          "the last pass out kicks once for the owed notice and completion");
    deferred();
    CHECK(HostA.KeptCount == 1 && done.Calls == 1 && done.Status == RDCU_OK &&
              !Obj->TellOwed && !Obj->PassOwed && HostA.Kicks == 1,
          "the next run makes the notice and drains the completion once");
    CHECK(RdcuXferCancelOne(BulkH, &RefusedNext.X) == RDCU_TRUE,
          "end the gated nested submission");
    deferred();
    CHECK(RefusedNext.Calls == 1 && RefusedNext.Status == RDCU_E_CANCELLED,
          "the nested submission completes once");
    Bulk->Host->Gate = 0;
    unrigKept(1);
    caseEnd();
}

/* Retire a transfer at the unlock of a submit made by the notice.
 * The drain asks for service inside that submit while the notice owns it. */
static void submitTellDrain(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    CHECK(Obj->TellBusy && Obj->Submitting == 1 && !Obj->TellOwed &&
              !Obj->PassOwed,
          "only the active notice can defer pass admission");
    retireLast(Bulk, 512);
    CHECK(!IsListEmpty(&Core->DoneList) && !Obj->PassOwed,
          "a real completion is queued before the drain asks");
    asked();
    CHECK(Obj->PassOwed && HostA.Kicks == 0,
          "the first request leaves debt instead of kicking during TellBusy");
    asked();
    CHECK(Obj->PassOwed && HostA.Kicks == 0 &&
              !IsListEmpty(&Core->DoneList),
          "a repeated request still leaves the completion with the notice");
}

static void submitInTell(RDCU_HOST *host, RDCU_XFER *xfer, void *context)
{
    OWN *next = (OWN *)context;

    (void)host;
    (void)xfer;
    FhCtlUnlockHook = submitTellDrain;
    CHECK(submit(next) == RDCU_OK, "the notice callback's submit resumed");
    CHECK(Obj->TellBusy && Obj->PassOwed,
          "the debt stays with the notice until it returns");
}

static void testBusyPassDuringSubmit(void)
{
    OWN kept;
    OWN done;
    OWN next;
    XHCI_LOCK_WORD w;

    caseStart("a submit during a kept notice leaves its completion to the owner");
    rig();
    Obj->AtOnce = 1;
    ownInit(&kept, BulkH, 512);
    ownInit(&done, BulkH, 512);
    CHECK(submit(&kept) == RDCU_OK && submit(&done) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &kept)) == 1, "transfer held");
    XhciControllerLockRelease(&Core->Hc, w);
    Bulk->Host->Gate = 1;
    ownInit(&next, BulkH, 512);
    HostA.KeptHook = submitInTell;
    HostA.KeptHookContext = &next;
    HostA.Kicks = 0;
    deferred();
    CHECK(HostA.KeptCount == 1 && done.Calls == 1 && done.Status == RDCU_OK &&
              !Obj->TellBusy && !Obj->PassOwed && HostA.Kicks == 0,
          "the same deferred entry completes the retired transfer after the notice");
    HostA.KeptHook = (FH_KEPT_HOOK)0;
    CHECK(RdcuXferCancelOne(BulkH, &next.X) == RDCU_TRUE,
          "end the gated nested submission");
    deferred();
    CHECK(next.Calls == 1 && next.Status == RDCU_E_CANCELLED,
          "the nested submission completes once");
    Bulk->Host->Gate = 0;
    unrigKept(1);
    caseEnd();
}

typedef struct {
    OWN Waiting;
    int All;
} TELL_CANCEL;

static void cancelInTell(RDCU_HOST *host, RDCU_XFER *xfer, void *context)
{
    TELL_CANCEL *cancel = (TELL_CANCEL *)context;

    (void)host;
    (void)xfer;
    CHECK(Obj->TellBusy && !Obj->PassOwed, "the notice owns admission");
    if (cancel->All) {
        CHECK(RdcuXferCancelRequest(BulkH) == 1, "request cancel marked the gated transfer");
    } else {
        CHECK(RdcuXferCancelOne(BulkH, &cancel->Waiting.X) == RDCU_TRUE,
              "one-transfer cancel marked the gated transfer");
    }
    CHECK(HostA.Kicks == 0 && Obj->PassOwed && cancel->Waiting.Calls == 0,
          "the cancel owes its callback to the notice owner without a kick");
}

static void testCancelDuringTell(int all)
{
    OWN kept;
    TELL_CANCEL cancel;
    XHCI_LOCK_WORD w;
    int wakes;

    caseStart(all ? "a request cancel owes local ends to the notice owner" :
                    "a one-transfer cancel owes its local end to the notice owner");
    rig();
    Obj->AtOnce = 1;
    ownInit(&kept, BulkH, 512);
    CHECK(submit(&kept) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &kept)) == 1, "transfer held");
    XhciControllerLockRelease(&Core->Hc, w);
    Bulk->Host->Gate = 1;
    ownInit(&cancel.Waiting, BulkH, 512);
    cancel.All = all;
    CHECK(submit(&cancel.Waiting) == RDCU_OK, "accepted behind the gate");
    HostA.KeptHook = cancelInTell;
    HostA.KeptHookContext = &cancel;
    HostA.Kicks = 0;
    wakes = HostA.Wakes;
    deferred();
    CHECK(HostA.KeptCount == 1 && cancel.Waiting.Calls == 1 &&
              cancel.Waiting.Status == RDCU_E_CANCELLED &&
              !Obj->TellBusy && !Obj->PassOwed && HostA.Kicks == 0,
          "the deferred loop delivers the local end once after the notice");
    CHECK(HostA.Wakes == wakes + all, "only the request form wakes hardware work");
    HostA.KeptHook = (FH_KEPT_HOOK)0;
    deferred();
    if (all) {
        (VOID)RdcuCtlWork(Ctl, RDCU_NULL);
    }
    Bulk->Host->Gate = 0;
    unrigKept(1);
    caseEnd();
}

static void releaseCancelledKeptGate(RDCU_HOST *host, void *context)
{
    (void)context;
    /* Release after the third blocked gate check even on the old adapter. */
    if (host->Sleeps < 2) {
        FhCtlUnlockHook = releaseCancelledKeptGate;
        return;
    }
    Obj->Passes = 0;
    Obj->GateRunning = 0;
}

static void testCancelledKeptEnd(int atOnce)
{
    caseStart(atOnce ? "cancelled kept end waits for a pass"
                     : "cancelled kept end waits for the serialized gate");
    rig();
    Obj->AtOnce = atOnce;
    Obj->Passes = atOnce;
    Obj->GateRunning = !atOnce;
    HostA.Cancel = RDCU_CANCEL_STOPPING;
    HostA.Sleeps = 0;
    SuspDelays = 0;
    SuspDelayMs = 0;
    FhCtlUnlockHook = releaseCancelledKeptGate;
    HcdCtlKeptEnd((struct _HCD_CONTROLLER *)(PVOID)&HostA);
    CHECK(HostA.Sleeps == 3 && HostA.KeptDoneCount == 1,
          "the held gate is retried three times and the kept end runs once");
    CHECK(SuspDelays == 3 && SuspDelayMs == 3,
          "every cancelled retry makes one real 1 ms delay");
    HostA.Cancel = RDCU_CANCEL_NONE;
    unrig();
    caseEnd();
}

static void testAtOnce(void)
{
    OWN a;
    OWN b;
    OWN p;
    XHCI_LOCK_WORD w;

    caseStart("0067: a pass asked from work runs there, at once");
    rig();
    Obj->AtOnce = 1;
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    retire(Bulk, 512);
    HostA.Kicks = 0;
    WorkCallbackOk = 1;
    asked();
    WorkCallbackOk = 0;
    CHECK(a.Calls == 1 && a.Status == RDCU_OK && a.Copy == 1 &&
              HostA.Kicks == 0,
          "called back in the asking context, on the copy, no run asked");
    CHECK(a.X.Complete == ownDone && listed(Bulk) == 0 && Obj->Passes == 0,
          "the owner's callback put back, its node gone, no pass left in");
    unrig();
    caseEnd();

    caseStart("0067: a pass asked inside a submit asks a deferred run");
    rig();
    Obj->AtOnce = 1;
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    retire(Bulk, 512);
    HostA.Kicks = 0;
    Obj->Submitting = 1;
    asked();
    CHECK(a.Calls == 0 && HostA.Kicks == 1,
          "no callback inside the submit's chain: a run asked");
    Obj->Submitting = 0;
    deferred();
    CHECK(a.Calls == 1, "the deferred run made it");
    unrig();
    caseEnd();

    caseStart("0067: a callback's own submit runs no callback inside it");
    rig();
    Obj->AtOnce = 1;
    ownInit(&a, BulkH, 512);
    a.Action = ACT_RESUBMIT;
    Nested = 0;
    CHECK(submit(&a) == RDCU_OK, "accepted");
    retire(Bulk, 512);
    WorkCallbackOk = 1;
    asked();
    CHECK(a.Calls == 1 && Nested == 0 && listed(Bulk) == 1,
          "called back once; the storage given again from inside, listed");
    retire(Bulk, 512);
    asked();
    WorkCallbackOk = 0;
    CHECK(a.Calls == 2 && Nested == 0 && listed(Bulk) == 0,
          "the second submission called back in its turn");
    unrig();
    caseEnd();

    caseStart("0067: a pass asked while a notice is owed is the deferred run's");
    rig();
    Obj->AtOnce = 1;
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    retire(Bulk, 512);
    Obj->TellOwed = 1;
    asked();
    CHECK(a.Calls == 0 && Obj->PassOwed == 1, "owed, not run");
    deferred();
    CHECK(a.Calls == 1 && Obj->PassOwed == 0 && Obj->TellOwed == 0,
          "nothing held: the notice's debt dropped and the pass made");
    unrig();
    caseEnd();

    caseStart("0067: the notice waits for the passes in, then the deferred run");
    rig();
    Obj->AtOnce = 1;
    ownInit(&p, BulkH, 512);
    CHECK(submit(&p) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &p)) == 1, "p held");
    Obj->Passes = 1;
    XhciControllerLockRelease(&Core->Hc, w);
    deferred();
    CHECK(HostA.KeptCount == 0 && Obj->TellOwed == 1,
          "a pass in: the notice owed, not made");
    HostA.Kicks = 0;
    xhciAdaptPassRun(Obj);
    CHECK(Obj->Passes == 0 && HostA.Kicks == 1,
          "the last pass out asks a deferred run for it");
    deferred();
    CHECK(HostA.KeptCount == 1 && Obj->TellOwed == 0 && Obj->TellBusy == 0,
          "the deferred run told it, alone");
    unrigKept(1);
    caseEnd();

    caseStart("0067: after the close the release takes over what is owed");
    rig();
    Obj->AtOnce = 1;
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    retire(Bulk, 512);
    Obj->TellOwed = 1;
    Obj->PassOwed = 1;
    Obj->Closed = 1;
    HostA.Kicks = 0;
    asked();
    CHECK(a.Calls == 0 && HostA.Kicks == 0,
          "outside the stop's own work context: nothing run, no run asked");
    Obj->StopWork = 1;
    WorkCallbackOk = 1;
    asked();
    WorkCallbackOk = 0;
    CHECK(a.Calls == 1 && HostA.Kicks == 0 && Obj->TellOwed == 0 &&
              Obj->PassOwed == 0,
          "the release's pass made, the debts cleared, no run asked");
    Obj->StopWork = 0;
    Obj->Closed = 0;
    unrig();
    caseEnd();

    caseStart("0067: a real submit whose start ends its record runs no callback inside");
    rig();
    Obj->AtOnce = 1;
    ownInit(&a, BulkH, 512);
    HostA.Kicks = 0;
    FhCtlUnlockHook = shutHook;
    WorkCallbackOk = 1;
    CHECK(submit(&a) == RDCU_OK, "accepted before the latch");
    CHECK(a.Calls == 0 && HostA.Kicks >= 1 && Obj->Submitting == 0,
          "the start's end asked a deferred run; no callback inside the submit");
    WorkCallbackOk = 0;
    Core->ShutLatched = 0;
    deferred();
    CHECK(a.Calls == 1 && listed(Bulk) == 0, "the deferred run called it back");
    unrig();
    caseEnd();

    caseStart("0067: a pass inside a callback's pass, each paired with its node");
    rig();
    Obj->AtOnce = 1;
    ownInit(&a, BulkH, 512);
    ownInit(&b, BulkH, 512);
    a.Action = ACT_DEFER;
    CHECK(submit(&a) == RDCU_OK && submit(&b) == RDCU_OK, "accepted");
    retire(Bulk, 512);
    retire(Bulk, 512);
    Nested = 0;
    WorkCallbackOk = 1;
    asked();
    WorkCallbackOk = 0;
    CHECK(a.Calls == 1 && b.Calls == 1 && Nested == 1,
          "b called back inside a's callback, by the pass a's asked");
    CHECK(a.X.Complete == ownDone && b.X.Complete == ownDone &&
              listed(Bulk) == 0 && Obj->Passes == 0,
          "both owners' callbacks put back, both nodes gone");
    unrig();
    caseEnd();

    caseStart("0067: a pass asked during a notice is made after it");
    rig();
    Obj->AtOnce = 1;
    ownInit(&p, BulkH, 512);
    ownInit(&a, BulkH, 512);
    CHECK(submit(&p) == RDCU_OK && submit(&a) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &p)) == 1, "p held");
    XhciControllerLockRelease(&Core->Hc, w);
    HostA.KeptHook = tellAskHook;
    TellAsked = 0;
    deferred();
    CHECK(HostA.KeptCount == 1 && TellAsked == 1,
          "the notice made alone; a pass asked inside it");
    CHECK(a.Calls == 1 && Obj->PassOwed == 0 && Obj->TellBusy == 0,
          "owed, and made by the deferred run after the notice");
    HostA.KeptHook = (FH_KEPT_HOOK)0;
    unrigKept(1);
    caseEnd();

    caseStart("0067: the kept end alone, then what was owed");
    rig();
    Obj->AtOnce = 1;
    ownInit(&p, BulkH, 512);
    ownInit(&a, BulkH, 512);
    CHECK(submit(&p) == RDCU_OK && submit(&a) == RDCU_OK, "accepted");
    XhciControllerLockAcquire(&Core->Hc, &w);
    CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &p)) == 1, "p held");
    XhciControllerLockRelease(&Core->Hc, w);
    retireLast(Bulk, 512);
    Obj->TellOwed = 1;
    Obj->PassOwed = 1;
    Obj->Closed = 1;
    Obj->StopWork = 1;
    WorkCallbackOk = 1;
    HcdCtlKeptEnd((struct _HCD_CONTROLLER *)(PVOID)&HostA);
    WorkCallbackOk = 0;
    CHECK(HostA.KeptDoneCount == 1 && HostA.KeptCount == 1,
          "the end told the held transfer and was done once");
    CHECK(a.Calls == 1 && Obj->TellOwed == 0 && Obj->PassOwed == 0 &&
              Obj->TellBusy == 0,
          "the pass owed made after it, the debts cleared");
    Obj->StopWork = 0;
    Obj->Closed = 0;
    unrigKept(1);
    caseEnd();

    {
        int what;

        for (what = WAIT_PASS_OUT; what <= WAIT_TELL_DONE; what++) {
            caseStart(what == WAIT_PASS_OUT
                          ? "0067: the kept end waits out a pass in"
                          : "0067: the kept end waits out a notice running");
            rig();
            Obj->AtOnce = 1;
            ownInit(&p, BulkH, 512);
            CHECK(submit(&p) == RDCU_OK, "accepted");
            XhciControllerLockAcquire(&Core->Hc, &w);
            CHECK(XhciCtlHoldLocked(Core, recOf(Bulk, &p)) == 1, "p held");
            if (what == WAIT_PASS_OUT) {
                Obj->Passes = 1;
            } else {
                Obj->TellBusy = 1;
            }
            XhciControllerLockRelease(&Core->Hc, w);
            /* After the close: the deferred run each wait makes returns
               at once, as in the release. */
            Obj->Closed = 1;
            Core->CtlClosed = 1;
            Obj->StopWork = 1;
            HostA.WaitHook = waitHook;
            WaitTicks = 0;
            WaitWhat = what;
            TellBefore = -1;
            WorkCallbackOk = 1;
            HcdCtlKeptEnd((struct _HCD_CONTROLLER *)(PVOID)&HostA);
            WorkCallbackOk = 0;
            CHECK(WaitTicks >= 2 && TellBefore == 0,
                  "nothing told while it was barred");
            CHECK(HostA.KeptCount == 1 && HostA.KeptDoneCount == 1 &&
                      Obj->TellBusy == 0,
                  "told and done once it was free, alone");
            HostA.WaitHook = (FH_WAIT_HOOK)0;
            Obj->StopWork = 0;
            Obj->Closed = 0;
            Core->CtlClosed = 0;
            unrigKept(1);
            caseEnd();
        }
    }

    caseStart("0067: no kick once the close is published");
    rig();
    Obj->AtOnce = 1;
    ownInit(&a, BulkH, 512);
    CHECK(submit(&a) == RDCU_OK, "accepted");
    retire(Bulk, 512);
    Obj->Passes = 0;
    Obj->TellOwed = 0;
    HostA.Kicks = 0;
    /* A notice owed by the deferred run once this pass is in; the close
       published at the unlock of the pass's last hold, the one that let
       Passes reach zero with the notice owed, as another processor's
       close would come right after it: no kick may follow it. */
    WorkCallbackOk = 1;
    XhciControllerLockAcquire(&Core->Hc, &w);
    Obj->Passes = 1;
    Obj->TellOwed = 1;
    XhciControllerLockRelease(&Core->Hc, w);
    KicksAtClose = -1;
    FhCtlUnlockHook = closeHook;
    xhciAdaptPassRun(Obj);
    WorkCallbackOk = 0;
    CHECK(a.Calls == 1 && Obj->Passes == 0 && Obj->Closed == 1,
          "the pass made, the close published at its last unlock");
    CHECK(KicksAtClose >= 0 && HostA.Kicks == KicksAtClose,
          "no run asked after the close returned");
    /* The close already published (the adapter's word, read in the hold;
       the core's own word not yet set): the last pass out asks nothing. */
    XhciControllerLockAcquire(&Core->Hc, &w);
    Obj->Passes = 1;
    Obj->TellOwed = 1;
    XhciControllerLockRelease(&Core->Hc, w);
    HostA.Kicks = 0;
    WorkCallbackOk = 1;
    xhciAdaptPassRun(Obj);
    WorkCallbackOk = 0;
    CHECK(HostA.Kicks == 0, "a published close read in the last hold: no run");
    Obj->Closed = 0;
    Obj->TellOwed = 0;
    unrig();
    caseEnd();
}

/* ---- An unproven halt ------------------------------------------------- */

static int PubSeen;
static int PubStored;

/* At the exchange that publishes an entry (its live word to 1), before it
 * is made: the entry's host and object must already be stored. */
static void pubHook(volatile RDCU_U32 *p, RDCU_U32 value, void *context)
{
    ULONG i;

    (void)context;
    for (i = 0; i < XHCI_ADAPT_MAX; i++) {
        if (p == &xhciAdaptReg[i].Live && value == 1) {
            PubSeen++;
            PubStored += (xhciAdaptReg[i].Host == &HostA &&
                          xhciAdaptReg[i].Obj != NULL) ? 1 : 0;
        }
    }
}

static void testHalt(void)
{
    OWN p;
    OWN d;
    ULONG before;

    caseStart("step 2: an unproven halt holds Pages and ends DevAddr");
    rig();
    ownInit(&p, BulkH, 512);
    ownInit(&d, BulkH, 512);
    d.X.Pages = RDCU_NULL;
    d.X.DevAddr = 0x400000UL;
    CHECK(submit(&p) == RDCU_OK && submit(&d) == RDCU_OK, "accepted");
    CHECK(Bulk->Queue->Count == 2, "both on the ring");
    Core->CommonBufferPinned = 1;
    before = HostA.Kicks;
    CHECK(HcdIoDeviceDrain(Core, Dev) == 0, "the drain holds: device kept");
    CHECK(Bulk->Queue->Count == 1 && Bulk->Queue->Head == &recOf(Bulk, &p)->Xfer,
          "DevAddr's TD off the queue, the Pages one left");
    CHECK((ULONG)HostA.Kicks == before + 2,
          "a deferred run asked for each: the hold's notice, the retirement");
    CHECK(XhciCtlHoldDevice(Core, Dev) == 0, "a second hold does nothing");
    deferred();
    CHECK(d.Calls == 1 && d.Status == RDCU_E_CANCELLED,
          "DevAddr ended once, cancelled");
    CHECK(p.Calls == 0 && HostA.KeptCount == 1 && HostA.KeptXfer[0] == &p.X,
          "Pages held and told kept");
    (VOID)XhciCtlHoldDevice(Core, Dev);
    deferred();
    CHECK(d.Calls == 1 && HostA.KeptCount == 1, "neither again");
    unrigKept(1);
    caseEnd();

    caseStart("step 2: an unproven halt ends the transfers no record carries");
    rig();
    {
        OWN many[HCD_PIPE_XFERS];
        OWN w0;
        OWN g;
        ULONG i;

        for (i = 0; i < HCD_PIPE_XFERS; i++) {
            ownInit(&many[i], BulkH, 512);
            CHECK(submit(&many[i]) == RDCU_OK, "accepted");
        }
        ownInit(&w0, BulkH, 512);
        CHECK(submit(&w0) == RDCU_OK && !IsListEmpty(&Bulk->Host->Waiting),
              "one waits for a record");
        ownInit(&d, Ep0H, 8);
        CHECK(submit(&d) == RDCU_OK, "a control transfer");
        CHECK(RdcuXferCancelRequest(Ep0H) == 1, "EP0's hardware part owed");
        ownInit(&g, Ep0H, 0);
        CHECK(submit(&g) == RDCU_OK && recOf(&Dev->Ep0Pipe, &g) == NULL,
              "a later one gated on EP0");
        Core->CommonBufferPinned = 1;
        XaStrandedNotes = 0;
        CHECK(HcdIoDeviceDrain(Core, Dev) == 0, "the drain holds: device kept");
        CHECK(XaStrandedNotes == 1 && XaStrandedValue == 2,
              "cfg.stranded noted once, the two ended (record 0072, section 8)");
        deferred();
        CHECK(w0.Calls == 1 && w0.Status == RDCU_E_GONE && w0.Actual == 0,
              "the waiting one ended gone, once");
        CHECK(g.Calls == 1 && g.Status == RDCU_E_GONE, "the gated one too");
        CHECK(!Dev->Ep0Pipe.Host->OwedLinked && Dev->Ep0Pipe.Host->Gate == 0 &&
                  IsListEmpty(&Obj->HwOwed),
              "EP0's owed hardware part dropped");
        CHECK(HostA.KeptCount == HCD_PIPE_XFERS + 1 && d.Calls == 0,
              "the records' transfers held and told kept as before");
        for (i = 0; i < HCD_PIPE_XFERS; i++) {
            CHECK(many[i].Calls == 0, "never completed");
        }
        CHECK(RdcuCtlWork(Ctl, RDCU_NULL) == RDCU_WORK_IDLE && Aborts == 0,
              "no hardware part reached afterwards");
    }
    /* The held transfers' nodes stay listed, EP0's with the bulk pipe's. */
    while (!IsListEmpty(&Dev->Ep0Pipe.Host->Outstanding)) {
        PXHCI_ADAPT_NODE n = CONTAINING_RECORD(
            RemoveHeadList(&Dev->Ep0Pipe.Host->Outstanding), XHCI_ADAPT_NODE, Link);

        if (n != &Dev->Ep0Pipe.Host->Spare) {
            RdcuSvcMemFree(n);
        }
    }
    unrigKept(HCD_PIPE_XFERS);
    caseEnd();

    caseStart("step 2: the register while another controller goes");
    {
        RDCU_CTL *a = create(&HostA);
        RDCU_CTL *b = create(&HostB);
        static RDCU_HOST hostC;
        RDCU_CTL *c;
        ULONG entryB = ((PXHCI_ADAPT_CTL)(PVOID)b)->Entry;

        FhHostInit(&hostC);
        RdcuCtlDestroy(b);
        CHECK(XhciAdaptFind(&HostA) == (PXHCI_ADAPT_CTL)(PVOID)a &&
                  XhciAdaptFind(&HostB) == NULL,
              "A found, B gone");
        c = create(&hostC);
        CHECK(((PXHCI_ADAPT_CTL)(PVOID)c)->Entry == entryB &&
                  XhciAdaptFind(&hostC) == (PXHCI_ADAPT_CTL)(PVOID)c &&
                  XhciAdaptFind(&HostB) == NULL &&
                  XhciAdaptFind(&HostA) == (PXHCI_ADAPT_CTL)(PVOID)a,
              "B's entry reused by C; each lookup its own");
        RdcuCtlDestroy(c);
        RdcuCtlDestroy(a);
    }
    caseEnd();

    caseStart("step 2: the register's publication after its stores");
    PubSeen = 0;
    PubStored = 0;
    FhXchgHook = pubHook;
    {
        RDCU_CTL *a = create(&HostA);

        FhXchgHook = (FH_XCHG_HOOK)0;
        CHECK(PubSeen == 1 && PubStored == 1,
              "the host and the object stored before the live word's exchange");
        RdcuCtlDestroy(a);
    }
    caseEnd();

    caseStart("step 2: the fake host refuses a memory service under the lock");
    rig();
    {
        XHCI_LOCK_WORD w;
        PVOID p;
        int svc;
        int why;

        XhciControllerLockAcquire(&Core->Hc, &w);
        p = RdcuSvcMemAlloc(8);
        XhciControllerLockRelease(&Core->Hc, w);
        RdcuSvcMemFree(p);
        CHECK(FhViolations() == 1 && FhViolationAt(0, &svc, &why) &&
                  svc == FH_SVC_MEM_ALLOC && why == FH_WHY_CTL_HELD,
              "FH_WHY_CTL_HELD recorded: the check every case ends with is live");
    }
    unrig();
    FhReset();
    caseEnd();
}

/* ==== Step 3: the lifecycle (record 0061, "Step 3 as built") ========== */

static RDCU_SETTING LSettings[RDCU_SET_COUNT];
static RDCU_START LStart;
static RDCU_STARTED LStarted;
static RDCU_U32 LRegs[1024];

/* A start as a host of the contract gives it: every setting in place, the
 * command timeout found at 7,000 ms, the first window a mapped memory
 * window, the interrupt mode asked. */
static void lifeStartInit(RDCU_U32 irq)
{
    LRegs[XHCI_CAP_HCSPARAMS2 / 4] = 0;
    memset(&LStart, 0, sizeof(LStart));
    FhSettingsAbsent(LSettings);
    LSettings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = 7000;
    LSettings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].State = RDCU_SET_FOUND;
    LStart.Version = RDCU_CONTRACT_VERSION;
    LStart.Size = (RDCU_U32)sizeof(RDCU_START);
    LStart.Id = IdX;
    LStart.Windows[0].Base = LRegs;
    LStart.Windows[0].Length = sizeof(LRegs);
    LStart.Windows[0].Kind = RDCU_WINDOW_MEMORY;
    LStart.Settings = LSettings;
    LStart.SettingCount = RDCU_SET_COUNT;
    LStart.SettingsVersion = RDCU_SET_TABLE_VERSION;
    LStart.IrqMode = irq;
    LStart.ClockResolutionMs = 1;
    LStart.TickMs = 10;
    LStart.Caps = RDCU_CAP_WORK_THREAD;
    memset(&LStarted, 0xEE, sizeof(LStarted));
}

/* Record 0075: every bitmap word is checked, including unused port bits. */
static void rootMarks(PXHCI_CORE core, ULONG value)
{
    ULONG i;

    for (i = 0; i < HCD_PORT_WORDS; i++) {
        CHECK(core->PortChange[i] == value, "every port-change word");
    }
}

static void testAttemptReset(void)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    ULONG n;
    ULONG i;
    ULONG *fields[9];

    for (n = 0; n < 3; n++) {
        caseStart("record 0082: final attempt reset");
        ctl = create(&HostA);
        core = ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core;
        lifeStartInit(RDCU_IRQ_LINE);
        fields[0] = &core->Hc.Quirk.Raw[0];
        fields[1] = &core->Hc.Quirk.Mode[0];
        fields[2] = &core->Hc.Quirk.Norm[0];
        fields[3] = &core->Hc.Quirk.Matched[0];
        fields[4] = &core->Hc.Quirk.On[0];
        fields[5] = &core->Hc.Quirk.Overridden[0];
        fields[6] = &core->Hc.Quirk.Outcome[0];
        fields[7] = &core->Hc.Quirk.Why[0];
        fields[8] = &core->Hc.Quirk.MsiRefused;
        HcdCountersStartBegin(core);
        core->Counters.QuirkMsiRefused = 37;
        core->MsiAvoidDecided = (n != 1);
        core->QuirkAttemptIdentity = 0x12345678UL;
        core->QuirkAttemptKnown = 1;
        for (i = 0; i < 9; i++) *fields[i] = i + 20;
        if (n == 2) XhciCtlStartReset(core);
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "start succeeds");
        if (n == 0) {
            for (i = 0; i < 9; i++)
                CHECK(*fields[i] == i + 20, "final live word restored exactly");
            CHECK(LifeQuirkReaderKnown == 1 && LifeQuirkReaderIdentity == 0x12345678UL,
                  "diagnostic identity survives second reset");
        } else {
            CHECK(core->Hc.Quirk.MsiRefused == 0 && !LifeQuirkReaderKnown,
                  "undecided or failed old attempt never restored");
        }
        CHECK(core->Counters.QuirkMsiRefused == (n == 2 ? 0UL : 37UL),
              "prepared counters survive; unprepared start initializes once");
        CHECK(!core->AttemptPrepared && !core->MsiAvoidDecided,
              "attempt markers consumed once");
        CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "stopped");
        RdcuCtlDestroy(ctl);
        caseEnd();
    }
}

/* Context: host work, no lock held. Record 0108: the grant reaches the controller's
 * initialization as the restore step's mark for that start alone; a start
 * without it, a restart included, finds no mark, a stale one cleared. */
static void testBmeGrant(void)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;

    caseStart("record 0108: the host's grant of Bus Master Enable");
    ctl = create(&HostA);
    core = ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core;
    lifeStartInit(RDCU_IRQ_LINE);
    core->Hc.BusMasterCleared = 1;
    XaBmeNotes = 0;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "start without the grant");
    CHECK(XaBmeNotes == 0, "no grant: no BME note");
    CHECK(LifeBmeAtInit == 0, "no grant: no mark at the initialization, a stale one cleared");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "stopped");
    RdcuCtlRelease(ctl);

    lifeStartInit(RDCU_IRQ_LINE);
    LStart.Caps |= RDCU_CAP_XHCI_RESTORE_BME;
    HostA.Pci[XHCI_PCI_COMMAND] = 0x02U;
    HostA.Pci[XHCI_PCI_COMMAND + 1] = 0x04U;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "restart with the grant");
    CHECK(XaBmeNotes == 1 && strcmp(XaBmeNote, "bme.clear.granted") == 0 &&
          XaBmeValue == 0x0402UL, "grant: clear BME note carries PCI Command 0402h");
    CHECK(LifeBmeAtInit == 1, "grant: the mark at the initialization");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "stopped again");
    RdcuCtlRelease(ctl);

    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "restart without the grant");
    CHECK(LifeBmeAtInit == 0, "the grant was the one start's");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "stopped a third time");
    RdcuCtlRelease(ctl);

    lifeStartInit(RDCU_IRQ_LINE);
    LStart.Caps |= RDCU_CAP_XHCI_RESTORE_BME;
    HostA.Pci[XHCI_PCI_COMMAND] = 0xFFU;
    HostA.Pci[XHCI_PCI_COMMAND + 1] = 0xFFU;
    XaBmeNotes = 0;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "all ones: fake init ran");
    CHECK(XaBmeNotes == 0, "grant: all-ones PCI Command produces no note");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "all ones: stopped");
    RdcuCtlRelease(ctl);

    lifeStartInit(RDCU_IRQ_LINE);
    LStart.Caps |= RDCU_CAP_XHCI_RESTORE_BME;
    HostA.PciSize = XHCI_PCI_COMMAND + 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "short read: fake init ran");
    CHECK(XaBmeNotes == 0, "grant: short PCI Command read produces no note");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "short read: stopped");
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void ticketWorkPasses(RDCU_CTL *ctl)
{
    RDCU_U32 nb;
    unsigned pass;
    ULONG services, timerSequence;
    PXHCI_CORE core;
    int wakes, defers;

    core = RdcuXhciCore(ctl);
    timerSequence = core->Timers.Sequence;
    services = LifeEnumServices;
    wakes = HostA.Wakes;
    defers = HostA.DeferAsks;
    for (pass = 1; pass <= 3; pass++) {
        FhSetClock(RdcuSvcClockMs() + LStarted.WorkPeriodMs);
        nb = 0;
        CHECK(RdcuCtlWork(ctl, &nb) == RDCU_WORK_IDLE &&
              LifeEnumServices == services + pass && LifeEnumPowered == 1,
              "0114: each advertised periodic deadline admits powered enumeration");
    }
    CHECK(LStarted.WorkPeriodMs == 100 && HostA.Wakes == wakes &&
          HostA.DeferAsks == defers && core->Timers.Sequence == timerSequence,
          "0114: IDLE work needs only the 100 ms period");
}

/* Serialized work. The standalone storage VxD uses the off provider. */
static void testMsbvGoneTicketPoll(void)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;

    caseStart("0114: RDCUMSBV.VXD standalone withdrawal tickets");
    ctl = create(&HostA);
    core = RdcuXhciCore(ctl);
    lifeStartInit(RDCU_IRQ_NONE);
    LStart.Caps = 0;
    LStart.TickMs = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "standalone start succeeds");
    CHECK(core->GoneTicketPoll == 1, "RDCUMSBV.VXD polls Gone withdrawal tickets");
    ticketWorkPasses(ctl);
    RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void testRootPortsStart(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    ULONG i, mode;
    int wakes, ordinaryWakes = 0;

    /* Measure the pre-change start's wakes with the part-host model. */
    for (mode = 0; mode < 2; mode++) {
        caseStart(mode ? "0075: contract-only start and restart" :
                         "0075: part host start");
        TestHostPart = mode == 0;
        ctl = create(&HostA);
        obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
        core = obj->Core;
        lifeStartInit(RDCU_IRQ_LINE);
        core->SettleAsked = 13;
        CHECK(!obj->RemovalNotSignalled && !core->GoneTicketPoll,
              "0114: new adapter and core start with polling disabled");
        /* A stale request must be cleared before the host's settings. */
        obj->RootPortsAtStart = 1;
        obj->RemovalNotSignalled = 1;
        wakes = HostA.Wakes;
        core->Poll.WatchPairs = 17;
        core->PollValues.Found = 1;
        core->PollValues.ModeRead = 2;
        core->PollValues.Mode = 2;
        core->Counters.TmrSwitch = 1;
        core->Counters.TmrSwitchRead = 5;
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK,
              "start succeeds");
        CHECK(SettingsPollClosed && SettingsPollPreserved == 17,
              "0076: settings follow reset, before poll open, "
              "without owner reinitialization");
        CHECK(core->PollValues.ModeRead == XHCI_POLL_NOT_FOUND &&
              core->PollValues.Mode == XHCI_POLL_MODE_AUTO &&
              core->PollValues.Found == 0 && core->Counters.TmrSwitch == 0 &&
              core->Counters.TmrSwitchRead == XHCI_POLL_NOT_FOUND &&
              core->Counters.TmrDesired == 10000,
              "0076: off provider replaces stale settings");
        CHECK(SettingsRootBefore == 0, "request cleared before settings");
        CHECK(SettingsRemovalBefore == 0, "0114: removal policy cleared before settings");
        CHECK(obj->RemovalNotSignalled == mode && core->GoneTicketPoll == mode,
              "0114: removal policy reaches the core only for the contract host");
        CHECK(LifeRootAtInit == 0, "no mark before controller initialization");
        CHECK(obj->Started == 1 &&
              (core->Hc.Flags & XHCI_EXT_FLAG_STARTED) != 0,
              "controller started");
        CHECK(core->RootHubStarted == mode, "root-hub word follows host kind");
        rootMarks(core, mode ? 0xFFFFFFFFUL : 0);
        CHECK(core->SettleAsked == 13, "no settle generation asked");
        CHECK(FhCtlHeld() == 0, "controller lock released");
        CHECK(HostB.Wakes == 0, "no wake of another host");
        if (mode == 0) {
            ordinaryWakes = HostA.Wakes - wakes;
            CHECK(ordinaryWakes == 0, "part host has no extra wake");
        } else {
            CHECK(HostA.Wakes - wakes == ordinaryWakes + 1,
                  "one extra wake by the controller host");
            ticketWorkPasses(ctl);
            CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "stop proven");
            {
                ULONG services = LifeEnumServices;
                CHECK(RdcuCtlWork(ctl, RDCU_NULL) == RDCU_WORK_IDLE &&
                      LifeEnumServices == services,
                      "0114: stopped work never reaches enumeration");
            }
            RdcuCtlRelease(ctl);
            for (i = 0; i < HCD_PORT_WORDS; i++) {
                core->PortChange[i] = 0;
            }
            wakes = HostA.Wakes;
            CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK,
                  "restart succeeds");
            CHECK(core->RootHubStarted == 1, "restart keeps root hub started");
            rootMarks(core, 0xFFFFFFFFUL);
            CHECK(core->SettleAsked == 13, "restart asks no settle");
            CHECK(HostA.Wakes == wakes + ordinaryWakes + 1, "restart wakes once");
            CHECK(FhCtlHeld() == 0, "restart releases lock");
            CHECK(SettingsRemovalBefore == 0 && obj->RemovalNotSignalled &&
                  core->GoneTicketPoll, "0114: restart reapplies the removal policy");
            ticketWorkPasses(ctl);
        }
        RdcuCtlStop(ctl, 0);
        RdcuCtlRelease(ctl);
        RdcuCtlDestroy(ctl);
        TestHostPart = 0;
        caseEnd();
    }
    for (mode = 0; mode < 3; mode++) {
        caseStart("0075: failed start leaves the root hub stopped");
        ctl = create(&HostA);
        obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
        core = obj->Core;
        lifeStartInit(RDCU_IRQ_LINE);
        if (mode == 0) {
            FhDmaFailAt = 1;
        } else if (mode == 1) {
            LifeInitAnswer = MP_STATUS_FAILURE;
        } else {
            LStart.Windows[0].Base = RDCU_NULL;
        }
        wakes = HostA.Wakes;
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) ==
              (mode == 0 ? RDCU_E_NOMEM : mode == 1 ? RDCU_E_FAILED : RDCU_E_PARAM),
              "start refusal returned");
        CHECK(core->RootHubStarted == 0, "failed start leaves root hub stopped");
        rootMarks(core, 0);
        CHECK(core->SettleAsked == 0, "failed start asks no settle");
        CHECK(HostA.Wakes == wakes, "failed start adds no wake");
        CHECK(FhCtlHeld() == 0, "failed start releases lock");
        RdcuCtlClose(ctl);
        RdcuCtlRelease(ctl);
        RdcuCtlDestroy(ctl);
        caseEnd();
    }
}

static int TimerFired;
static int TimerFiredHeld;

static VOID lifeTimerFire(PVOID owner, PVOID context)
{
    (void)owner;
    (void)context;
    TimerFired++;
    if (FhTimerHeld() != 0 || FhContext() != FH_CTX_DEFERRED) {
        TimerFiredHeld++;
    }
}

/* A completed record put on the done list by the drain, as an event's
 * retirement would: its callback then runs in the same deferred run. */
static OWN LifeOwn;
static ULONG DrainDone;

static void lifeDrainRetire(PXHCI_EXTENSION ext)
{
    (void)ext;
    if (!DrainDone && Bulk->Queue->Head != NULL) {
        XHCI_LOCK_WORD w;
        PXHCI_TRANSFER t = Bulk->Queue->Head;

        DrainDone = 1;
        (VOID)XhciXferQueueRemove(Bulk->Queue, t);
        t->BytesTransferred = 512;
        t->UsbdStatus = XHCI_USBD_STATUS_SUCCESS;
        XhciControllerLockAcquire(&Core->Hc, &w);
        HcdIoRetired(Core, t);
        XhciControllerLockRelease(&Core->Hc, w);
        HcdIoDeferred((struct _HCD_CONTROLLER *)(PVOID)&HostA);
    }
}

/* The stop's drop of the devices ending one transfer through the done
 * list and asking a pass, which the stop's own work context runs. */
static int DropRanInStop;

static void lifeDropRetire(PXHCI_CORE hc)
{
    (void)hc;
    WorkCallbackOk = 1;
    lifeDrainRetire(&Core->Hc);
    DropRanInStop = (LifeOwn.Calls == 1);
    WorkCallbackOk = 0;
}

/* Context: work, no lock held. */
static void testStageLife(void)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    RDCU_XHCI_STAGE_OPTIONS options = {0};

    caseStart("record 0081: staging refusal and restart");
    ctl = create(&HostA);
    core = RdcuXhciCore(ctl);
    lifeStartInit(RDCU_IRQ_LINE);
    options.Size = sizeof(options);
    options.StagingFound = 1;
    options.StagingValue = 1;
    CHECK(RdcuXhciStageConfigure(ctl, &options) == RDCU_OK,
          "host can configure before it allocates any map slots");
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_NOMEM,
          "a start without copy capacity is refused");
    CHECK(!LifeInits && core->StageClosed && !core->CtlAdmitted,
          "no controller start or admission on staging refusal");
    CHECK(RdcuXhciStageConfigure(ctl, &options) == RDCU_E_BUSY,
          "failed start still owns staging until release");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    options.CopyMapCapacity = 1;
    CHECK(RdcuXhciStageConfigure(ctl, &options) == RDCU_OK,
          "configure the next start with one copy slot");
    FhDmaFailAt = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_NOMEM &&
          core->StageClosed && core->StageDeferredClosed &&
          !core->CtlAdmitted && LifeStageDrains == 1 && !core->CtlClosed,
          "controller block refusal drains staging before close");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    FhDmaFailAt = 0;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK,
          "restart uses the saved copy capacity");
    CHECK(LifeInits == 1 && core->Hc.DmaStaging == 1 &&
          core->StageOptions.CopyMapCapacity == 1 && !core->StageClosed,
          "core opened staging after reapplying options");
    (VOID)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void testExtendedTbcSetting(void)
{
    static const RDCU_U32 states[] = {
        RDCU_SET_ABSENT, RDCU_SET_INVALID, RDCU_SET_FOUND,
        RDCU_SET_FOUND, RDCU_SET_FOUND
    };
    static const RDCU_U32 values[] = { 1, 1, 0, 1, 2 };
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    ULONG i;

    caseStart("Extended TBC start setting");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    for (i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        lifeStartInit(RDCU_IRQ_LINE);
        LSettings[RDCU_SET_XHCI_EXTENDED_TBC].State = states[i];
        LSettings[RDCU_SET_XHCI_EXTENDED_TBC].Value = values[i];
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK,
              "start with supplied setting state");
        CHECK(obj->Core->Hc.IsoTbcRequested == (i == 3 ? 1UL : 0UL),
              "only FOUND with value one opts in");
        CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "stopped");
        RdcuCtlRelease(ctl);
    }
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void testLife(void)
{
    RDCU_SETTING oldSettings[9];
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    RDCU_U32 nb;
    RDCU_SETTING saved;
    ULONG v;
    int dma;

    caseStart("step 3: the start's refusals touch nothing");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    lifeStartInit(RDCU_IRQ_LINE);
    dma = FhDmaLive;
    CHECK(RdcuCtlStart(ctl, RDCU_NULL, &LStarted) == RDCU_E_PARAM, "no start");
    CHECK(RdcuCtlStart(ctl, &LStart, RDCU_NULL) == RDCU_E_PARAM, "no started");
    LStart.Size = (RDCU_U32)sizeof(RDCU_START) - 4;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM, "a smaller start");
    LStart.Size = (RDCU_U32)sizeof(RDCU_START);
    memcpy(oldSettings, LSettings, sizeof(oldSettings));
    LStart.Settings = oldSettings;
    LStart.SettingCount = 9;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM &&
              strstr(FhLogLast, "entry count 00000009/0000000a") != NULL,
          "nine entries refused and logged");
    LStart.Settings = LSettings;
    LStart.SettingCount = RDCU_SET_COUNT;
    LStart.SettingsVersion = 4;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM &&
              strstr(FhLogLast, "settings version 00000004/00000005") != NULL,
          "table version 4 refused and logged");
    LStart.SettingsVersion = RDCU_SET_TABLE_VERSION;
    LStart.Version = 44;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM &&
              strstr(FhLogLast, "contract 0000002c/00000032") != NULL,
          "contract 0.44 refused and logged");
    LStart.Version = RDCU_CONTRACT_VERSION;
    saved = LSettings[3];
    LSettings[3].Id = 4;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM, "a setting out of place");
    LSettings[3] = saved;
    LStart.IrqMode = 3;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM, "an interrupt mode out of range");
    LStart.IrqMode = RDCU_IRQ_LINE;
    LStart.Windows[0].Kind = RDCU_WINDOW_IO;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM, "an I/O window");
    LStart.Windows[0].Kind = RDCU_WINDOW_MEMORY;
    LStart.Windows[0].Base = RDCU_NULL;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM, "no window");
    LStart.Windows[0].Base = LRegs;
    CHECK(FhDmaLive == dma && LifeInits == 0 && LifeQuirkBegins == 0,
          "nothing allocated, nothing of the core started");
    FhDmaFailAt = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_NOMEM,
          "the controller block refused: RDCU_E_NOMEM");
    CHECK(FhDmaLive == dma && LifeInits == 0 && !obj->Mapped,
          "nothing kept, the core not started");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    CHECK(FhDmaLive == dma, "the release after it gives nothing back twice");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: a line delivery's start");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    lifeStartInit(RDCU_IRQ_LINE);
    HostA.Pci[0x08] = 0x21;     /* the Revision ID, PCI 3.0, Figure 6-1 */
    HostA.Pci[0x09] = 0x30;
    dma = FhDmaLive;
    XaCommonPaNotes = 0;
    CHECK(LSettings[8].State == RDCU_SET_ABSENT &&
              RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK &&
              obj->Core->IsoWideRings && obj->Core->Hc.IsoFenceEnabled &&
              !obj->Core->Hc.IsoTbcRequested &&
              !obj->Core->Hc.IsoTbcEnabled,
          "ten indexed entries with the new setting absent start with legacy TBC");
    CHECK(XaCommonPaNotes == 1 && XaCommonPaValue == (unsigned long)core->Hc.StartPA,
          "start.common.pa noted once at the address rung, the block's address (record 0072, section 8)");
    CHECK(FhDmaLive == dma + 2, "the controller block and the scratch allocated");
    CHECK(LifeInits == 1 && LifeCommandInits == 1 && LifeQuirkBegins == 1,
          "the core's start ran, its reset first");
    CHECK(LifeInitRes.ResourceBase == (PVOID)LRegs &&
              LifeInitRes.IoSpaceLength == sizeof(LRegs),
          "the window in the resource packet");
    CHECK(LifeInitRes.StartVA == (ULONG_PTR)obj->Common &&
              LifeInitRes.StartPA == (ULONG)obj->CommonPa &&
              obj->CommonPa != 0 && (obj->CommonPa & (XHCI_PAGE_SIZE - 1)) == 0,
          "the controller block in the packet, page-aligned");
    CHECK((LifeInitRes.ResourcesTypes & USBPORT_RESOURCES_INTERRUPT) != 0 &&
              (LifeInitRes.ResourcesTypes & USBPORT_RESOURCES_MEMORY) != 0,
          "a line's start asks the interrupt and the memory");
    CHECK(core->Hc.Signature == XHCI_EXTENSION_SIGNATURE &&
              core->Hc.EventDelivery == XHCI_POLL_DELIVERY_LINE,
          "the extension signed, the delivery a line");
    CHECK(LifeTimeoutSet == 7000, "the command timeout from the settings");
    CHECK(core->Staging == 0 && core->Hc.DmaStaging == 0, "staging off");
    CHECK(core->HubSpeedFallback == 1 &&
              core->Counters.Usb2HubSpeedFallbackOn == 1 &&
              core->StrictOn == 1 && core->Counters.StrictOn == 1,
          "the hub speed fallback and the command checker on, their mirrors too");
    CHECK(core->ScratchVa != NULL && core->ScratchPa != 0, "the scratch");
    CHECK(LifeQuirkReaders == 1 && LifeQuirkReaderCore == core &&
              LifeQuirkReaderKnown == 0 && LifeQuirkReaderIdentity == 0,
          "off start hands raw defaults to the shared reader without cached identity");
    CHECK(LifeQuirkAsm == 1, "the ASMedia write's step");
    CHECK(core->CtlAdmitted == 1 && (core->Hc.Flags & XHCI_EXT_FLAG_STARTED) != 0,
          "admission open, started");
    CHECK(LifeEnables == 1, "the interrupts enabled under a line");
    CHECK(LifePollOpens == 1 && LifePollRole == XHCI_POLL_ROLE_WATCH,
          "automatic line opens a watcher");
    CHECK(LifePollGrants == 1, "the poller's grant after the start");
    CHECK(LifeFrameStarts == 1 && LifeTolStarts == 1, "the sampler and the clock");
    CHECK(core->Timers.TickMs == 10 && !core->Timers.Closed,
          "the timer table open at the host's tick");
    CHECK(LStarted.DeferredPeriodMs == XHCI_ADAPT_DEFERRED_MS &&
              LStarted.WorkPeriodMs == XHCI_ADAPT_WORK_MS &&
              LStarted.TimerCount == XHCI_TIMER_COUNT &&
              LStarted.WorkStackBytes == 0,
          "the values stated back");
    CHECK(HcdCtlStarted((struct _HCD_CONTROLLER *)(PVOID)&HostA) &&
              HcdCtlWindowsMapped((struct _HCD_CONTROLLER *)(PVOID)&HostA) &&
              HcdCtlPresent((struct _HCD_CONTROLLER *)(PVOID)&HostA) &&
              HcdCtlPowered((struct _HCD_CONTROLLER *)(PVOID)&HostA),
          "started, mapped, present and powered");
    CHECK(core->PollConnected,
          "a line connected");
    CHECK(HostA.StepCount == 2 && HostA.StepSeen[0] == RDCU_STEP_BEFORE_RESET &&
              HostA.StepSeen[1] == RDCU_STEP_BEFORE_ENABLE,
          "the host's two step points");
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_BUSY,
          "a second start refused");

    /* The interrupt's claim. */
    FhSetContext(FH_CTX_INTERRUPT);
    HostA.Kicks = 0;
    LifeIsrClaim = FALSE;
    CHECK(RdcuCtlInterrupt(ctl) == RDCU_FALSE && HostA.Kicks == 0,
          "not this controller's: no deferred run");
    LifeIsrClaim = TRUE;
    CHECK(RdcuCtlInterrupt(ctl) == RDCU_TRUE && HostA.Kicks == 1,
          "this controller's: a deferred run asked");
    CHECK(LifeIsrs == 2, "the core's claim each time");
    FhSetContext(FH_CTX_WORK);

    /* The deferred entry: the drain, re-arming under a line, a port's
       change waking the work entry. */
    HostA.Wakes = 0;
    LifeDrainPortEvent = 1;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(LifeDrains == 1 && LifeDrainRearm == 1, "the drain, re-arming");
    CHECK(HostA.Wakes == 1, "a port's change wakes the work entry");
    CHECK(LifePollPeeks == 0, "no peek under a line");
    LifeDrainPortEvent = 0;

    /* Record 0068: under the host's mode 4 bar the drain re-arms nothing;
       lifted, it re-arms again. */
    TestMsg4Barred = 1;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(LifeDrains == 2 && LifeDrainRearm == 0,
          "barred by the host's mode 4: no re-arm");
    TestMsg4Barred = 0;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(LifeDrains == 3 && LifeDrainRearm == 1,
          "the bar lifted: re-armed again");
    LifeDrains = 1;

    /* The logical timers: an arm served by the deferred entry at its
       deadline, its callback outside the timer lock. */
    TimerFired = 0;
    TimerFiredHeld = 0;
    FhSetClock(1000);
    CHECK(XhciTimerArm(&core->Timers, XHCI_TIMER_POLL, 5, NULL, 0,
                       lifeTimerFire, NULL, NULL) == XHCI_TIMER_ARM_MADE,
          "a timer armed");
    CHECK(HostA.DeferPending, "its deadline asked of the host");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(ctl);
    CHECK(TimerFired == 0, "not before its deadline");
    FhSetClock(1006);
    RdcuCtlDeferred(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(TimerFired == 1 && TimerFiredHeld == 0,
          "served once, in deferred context, the timer lock let go");
    CHECK(FhTimerHeld() == 0, "the timer lock not left held");

    /* The same work wake used by close and HCRST enters the adapter. */
    core->IsoQueueMs = 320;
    LifeWorkReaps = 0;
    RdcuSvcWakeWork(&HostA);
    CHECK(RdcuCtlWork(ctl, &nb) == RDCU_WORK_IDLE, "work idle");
    CHECK(LifeWorkReaps == 1, "the production work entry dispatches the reaper");
    core->IsoQueueMs = 0;
    CHECK(LifeHealthPolls == 1 && LifeEnumServices == 1 && LifeEnumPowered == 1,
          "the pre-pass and the enumeration, told powered");
    CHECK(LifePollThreadPasses == 1, "the poller's pass in the pre-pass");
    CHECK(LifeQuirkPublishes == 1, "the counters' mirror read");
    HostA.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(RdcuCtlWork(ctl, &nb) == RDCU_WORK_IDLE, "work idle with the cancel word");
    CHECK(LifeHealthPolls == 1 && LifeEnumServices == 1,
          "nothing run with the cancel word set");
    CHECK((LifeLeave & HCD_LEAVE_STOP) != 0, "the enumeration's waits told");
    CHECK(HcdCtlPresent((struct _HCD_CONTROLLER *)(PVOID)&HostA),
          "stopping is not gone");
    CHECK(core->Hc.RemovedLatch == 0, "stopping latches nothing");
    latchWatchReset();
    HostA.Cancel = RDCU_CANCEL_GONE;
    (void)RdcuCtlWork(ctl, &nb);
    CHECK(!HcdCtlPresent((struct _HCD_CONTROLLER *)(PVOID)&HostA),
          "the cancel word's gone kept");
    CHECK(core->Hc.RemovedLatch == 1,
          "the cancel word's gone latched for the core's doorbells");
    CHECK(LatchSetInHold == 1 && LatchOutside == 0,
          "latched inside one hold of the controller lock");
    CHECK(FhCtlHeld() == 0, "the lock let go");
    (void)RdcuCtlWork(ctl, &nb);
    CHECK(core->Hc.RemovedLatch == 1 && LatchSetInHold == 1,
          "a second pass keeps it, setting nothing again");

    /* The stop, proven: its own work context; then the close, the
       release and every block given back. */
    LifeStopProven = 1;
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "the halt proven");
    CHECK(obj->StopWork == 1, "the stop's own work context set");
    CHECK(core->PowerDown == 1 && core->PowerEpoch == 1,
          "selective suspend's epoch moved");
    CHECK(LifeStops == 1 && LifeDisables == 1 && LifeEnumDrops == 1 &&
              LifeStageDrains == 1 && LifeRetryStops == 1,
          "the core's stop, steps 1 to 5");
    CHECK(!HcdCtlStarted((struct _HCD_CONTROLLER *)(PVOID)&HostA),
          "not started after the stop");
    RdcuCtlClose(ctl);
    CHECK(core->CtlClosed && core->Timers.Closed && !core->PollConnected,
          "close clears connection after host disconnect and drain");
    LifeDrains = 0;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(LifeDrains == 0, "after the close the deferred entry returns at once");
    RdcuCtlRelease(ctl);
    CHECK(FhDmaLive == dma, "the proven stop's blocks given back");
    CHECK(!obj->Mapped && obj->StopWork == 0 && obj->Common == NULL &&
              core->ScratchVa == NULL,
          "unmapped, the stop's context ended");
    CHECK(HostA.KeptDoneCount == 1, "the kept queue's end told once");
    CHECK(LifeStageNotes == 1 && LifeStageCloses == 1, "staging's notes and close");
    CHECK(!HcdCtlWindowsMapped((struct _HCD_CONTROLLER *)(PVOID)&HostA),
          "the window no longer the core's");
    HostA.Cancel = RDCU_CANCEL_NONE;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK,
          "a later start allowed");
    CHECK(HcdCtlPresent((struct _HCD_CONTROLLER *)(PVOID)&HostA) &&
              (LifeLeave & HCD_LEAVE_STOP) == 0,
          "a start forgets the last gone and the stop's word");
    CHECK(core->Hc.RemovedLatch == 0, "and the removed latch");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    CHECK(FhDmaLive == dma, "given back again");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: a polled delivery's start");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    lifeStartInit(RDCU_IRQ_NONE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    CHECK((LifeInitRes.ResourcesTypes & USBPORT_RESOURCES_INTERRUPT) == 0 &&
              (LifeInitRes.ResourcesTypes & USBPORT_RESOURCES_MEMORY) != 0,
          "no interrupt asked of a polled start");
    CHECK(core->Hc.EventDelivery == XHCI_POLL_DELIVERY_POLL, "the delivery polled");
    CHECK(LifePollOpens == 1 && LifePollRole == XHCI_POLL_ROLE_SERVE,
          "the poller opened to serve");
    CHECK(core->PollValues.Mode == XHCI_POLL_MODE_AUTO &&
              core->PollValues.IdleMs == XHCI_POLL_IDLE_DEFAULT_MS &&
              core->PollValues.ActiveMs == XHCI_POLL_ACTIVE_DEFAULT_MS &&
              core->PollValues.IdleMs != 0 && core->PollValues.ActiveMs != 0,
          "the poller's mode and periods at their defaults, none zero");
    CHECK(LifeEnables == 0, "no interrupt enabled");
    CHECK(!core->PollConnected,
          "no line");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(LifeDrains == 1 && LifeDrainRearm == 0,
          "the drain re-arms nothing under a poll");
    CHECK(LifePollPeeks == 1, "the poller's peek after it, under the lock");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    CHECK((LifeLeave & HCD_LEAVE_STOP) != 0,
          "the stop tells the enumeration's waits");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlClose(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(core->CtlClosed && core->Timers.Closed,
          "closed from deferred context, the timer lock allowed there");
    v = LifeQuirkPublishes;
    RdcuCtlRelease(ctl);
    CHECK(LifeQuirkPublishes == v + 1, "the counters' mirror read after the release");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: a message's start");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    lifeStartInit(RDCU_IRQ_MESSAGE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    CHECK(obj->Core->Hc.EventDelivery == XHCI_POLL_DELIVERY_MESSAGE &&
              LifePollOpens == 0 && LifeEnables == 1 && core->PollConnected,
          "a message: no watcher, the interrupts enabled");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: a start the controller refuses");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    lifeStartInit(RDCU_IRQ_LINE);
    dma = FhDmaLive;
    LifeInitAnswer = MP_STATUS_FAILURE;
    LifeStopProven = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_FAILED, "RDCU_E_FAILED");
    CHECK(!HcdCtlStarted((struct _HCD_CONTROLLER *)(PVOID)&HostA) &&
              core->CtlAdmitted == 0 && LifePollGrants == 0,
          "not started, admission shut, no grant");
    CHECK(LifeStops == 1 && LifePollCloses == 1, "the failed start's own stop");
    CHECK(LifeStageDrains == 1 && core->StageDeferredClosed && !core->CtlClosed,
          "the failed start joins staging before close");
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_BUSY,
          "no start again before the release");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    CHECK(FhDmaLive == dma, "the release gives the blocks back");
    CHECK(HostA.KeptDoneCount == 0, "no kept notice after a failed start");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: a stop not proven keeps the blocks");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    lifeStartInit(RDCU_IRQ_LINE);
    dma = FhDmaLive;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    LifeStopProven = 0;
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_FALSE, "not proven");
    CHECK(core->Hc.RemovedLatch == 0, "a stop not told gone latches nothing");
    CHECK(core->CommonBufferPinned && HostA.DmaKept >= 1,
          "the pin and the host told to keep");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    CHECK(FhDmaLive == dma + 2, "the kept blocks not given back");
    CHECK(obj->Common == NULL && !obj->Mapped, "but no longer the start's");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: a stop of a controller gone");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    LifeStopProven = 1;
    HostA.BusMasterAnswer = RDCU_OK;
    CHECK(obj->Core->Hc.RemovedLatch == 0, "a start leaves the latch clear");
    latchWatchReset();
    LifeStopRemoved = 0;
    CHECK(RdcuCtlStop(ctl, RDCU_TRUE) == RDCU_FALSE, "gone is no proof");
    CHECK(!HcdCtlPresent((struct _HCD_CONTROLLER *)(PVOID)&HostA),
          "not present after a stop told gone");
    CHECK(obj->Core->Hc.RemovedLatch == 1,
          "the stop's gone latched for the core's doorbells");
    CHECK(LatchSetInHold == 1 && LatchOutside == 0,
          "latched inside one hold of the controller lock");
    CHECK(LifeStopRemoved == 1,
          "latched before the core's stop reaches the controller");
    CHECK(HostA.BusMasterOffs == 1 && obj->Core->StopFenced, "the fence");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: the drain's completions, the stop's own pass");
    rig();
    Core->CtlAdmitted = 0;
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(Ctl, &LStart, &LStarted) == RDCU_OK, "started");
    Core->CtlAdmitted = 1;
    ownInit(&LifeOwn, BulkH, 512);
    CHECK(submit(&LifeOwn) == RDCU_OK, "a transfer submitted");
    DrainDone = 0;
    LifeDrainHook = lifeDrainRetire;
    deferred();
    LifeDrainHook = 0;
    CHECK(DrainDone && LifeOwn.Calls == 1 && LifeOwn.Status == RDCU_OK,
          "the drain's completion called back in the same deferred run");
    ownInit(&LifeOwn, BulkH, 512);
    CHECK(submit(&LifeOwn) == RDCU_OK, "a second transfer submitted");
    DrainDone = 0;
    DropRanInStop = 0;
    LifeDropHook = lifeDropRetire;
    (void)RdcuCtlStop(Ctl, RDCU_FALSE);
    LifeDropHook = 0;
    CHECK(DropRanInStop, "the stop's drop ended it inside the stop, its own pass");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    unrig();
    caseEnd();

    caseStart("step 3: the work entry before a start");
    ctl = create(&HostA);
    CHECK(RdcuCtlWork(ctl, &nb) == RDCU_WORK_IDLE && LifeHealthPolls == 0 &&
              LifeEnumServices == 0,
          "no pre-pass and no enumeration before a start");
    CHECK(HcdCtlPowered((struct _HCD_CONTROLLER *)(PVOID)&HostA) &&
              !HcdCtlStarted((struct _HCD_CONTROLLER *)(PVOID)&HostA),
          "powered, not started");
    core = ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core;
    CHECK(core->Timers.Host == (PVOID)&HostA && core->Timers.Closed,
          "the create's table knows its host and is closed");
    CHECK(core->StageClosed == 1 && core->StageQueue.Flink == &core->StageQueue,
          "staging's queue made, its admission closed");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(LifeDrains == 1 && HostA.DeferAsks == 0,
          "a deferred run before a start: the drain refuses itself, no timer served");
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* ---- Step 3's host names ------------------------------------------------ */

static void testLifeNames(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    struct _HCD_CONTROLLER *hc = (struct _HCD_CONTROLLER *)(PVOID)&HostA;
    XHCI_RESET_REC place;
    XHCI_LOCK_WORD w;
    RDCU_TOKEN t;
    ULONG v;
    ULONG asked;
    UCHAR b4[4];

    caseStart("step 3: the timer table's lock is the contract's");
    ctl = create(&HostA);
    t = HcdTimerLock(&HostA);
    CHECK(FhTimerHeld() == 1 && FhCtlHeld() == 0, "the timer lock, not the controller's");
    HcdTimerUnlock(&HostA, t);
    CHECK(FhTimerHeld() == 0, "let go");
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    XhciControllerLockAcquire(&obj->Core->Hc, &w);
    t = HcdTimerLock(&HostA);
    HcdTimerUnlock(&HostA, t);
    XhciControllerLockRelease(&obj->Core->Hc, w);
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: the failure's notice and configuration space");
    ctl = create(&HostA);
    memset(&place, 0, sizeof(place));
    place.Extra = 0x21;
    place.Slot = 3;
    place.RootPort = 5;
    place.Route = 0x12;
    place.VidPid = 0x80860001UL;
    HcdSvcReportFailed(&HostA, 9, &place);
    CHECK(HostA.Failed == 1 && HostA.FailReason == 9 && HostA.FailHadPlace &&
              HostA.FailPlace.Extra == 0x21 && HostA.FailPlace.Slot == 3 &&
              HostA.FailPlace.Port == 5 && HostA.FailPlace.Route == 0x12 &&
              HostA.FailPlace.VidPid == 0x80860001UL,
          "the reason and the place, the root port as the Port");
    HcdSvcReportFailed(&HostA, 4, NULL);
    CHECK(HostA.Failed == 2 && HostA.FailReason == 4 && !HostA.FailHadPlace,
          "no place");
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    HostA.Pci[0x40] = 0x5A;
    HostA.Pci[0x41] = 0xA5;
    b4[0] = 0;
    b4[1] = 0;
    CHECK(HcdSvcConfigSpace(&obj->Core->Hc, TRUE, b4, 0x40, 2) == MP_STATUS_SUCCESS &&
              b4[0] == 0x5A && b4[1] == 0xA5,
          "a read");
    b4[0] = 0x11;
    CHECK(HcdSvcConfigSpace(&obj->Core->Hc, FALSE, b4, 0x44, 1) == MP_STATUS_SUCCESS &&
              HostA.Pci[0x44] == 0x11,
          "a write");
    HostA.PciSize = 256;
    CHECK(HcdSvcConfigSpace(&obj->Core->Hc, TRUE, b4, 254, 4) == MP_STATUS_FAILURE,
          "a short read a failure");
    HostA.PciFail = RDCU_E_IO;
    CHECK(HcdSvcConfigSpace(&obj->Core->Hc, TRUE, b4, 0x40, 1) == MP_STATUS_FAILURE,
          "a refused read a failure");
    HostA.PciFail = RDCU_OK;
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: the drain's admission and the drains asked");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    XhciControllerLockAcquire(&core->Hc, &w);
    v = HcdCtlDrainAdmitted(hc);
    XhciControllerLockRelease(&core->Hc, w);
    CHECK(v == 1, "a started controller admitted");
    HostA.Kicks = 0;
    LifeRingPending = 0;
    CHECK(HcdDrainPending(hc) == 0 && HostA.Kicks == 0, "nothing pending, nothing asked");
    LifeRingPending = 1;
    CHECK(HcdDrainPending(hc) == 1 && HostA.Kicks == 1, "an event pending: a deferred run");
    CHECK(HcdCommandDrain(hc) == 1 && HostA.Kicks == 2, "the command path's the same");
    core->Hc.ControllerFailed = 1;
    CHECK(HcdDrainPending(hc) == 0, "a failed controller not admitted");
    core->Hc.ControllerFailed = 0;
    core->CtlClosed = 1;
    CHECK(HcdDrainPending(hc) == 0, "a closed controller, its flags as started, not admitted");
    core->CtlClosed = 0;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    XhciControllerLockAcquire(&core->Hc, &w);
    v = HcdCtlDrainAdmitted(hc);
    XhciControllerLockRelease(&core->Hc, w);
    CHECK(v == 0, "a closed controller not admitted");
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3: the features off and the host's answers");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    CHECK(HcdCtlMsg4Barred(hc) == 0 && HcdCtlMsg4Lost(hc) == 0 &&
              HcdMsg4Live(hc) == 0 && core->Msg4JudgeGen == 0,
          "the allocated off controller has no mode-4 connection or generation");
    XhciControllerLockAcquire(&core->Hc, &w);
    v = 7;
    HcdMsg4TickLocked(core, &v);
    CHECK(v == 0, "a tick with mode 4 off reports no loss");
    core->Hc.EventsTotal = 10;
    v = 7;
    HcdMsg4DrainLocked(core, &v);
    CHECK(v == 0 && core->Msg4JudgeEvents == 10 && core->Msg4Judge.Run == 0,
          "an unwatched drain is baselined without a judge charge");
    CHECK(HcdMsg4WatchedLocked(hc) == 0 && HcdMsg4ServedLocked(hc) == 0,
          "nothing watched or served");
    v = 0;
    CHECK(XhciRetryCommitLocked(core, &v) == 0, "no retry committed");
    XhciRetryRecoverEndLocked(core, 1, 0);

    XhciControllerLockRelease(&core->Hc, w);
    CHECK(HcdMsg4TakeLook(core, 0) == 0, "the off controller owes no look");
    HcdMsg4Look(hc);
    HcdMsg4LostThread(hc);
    HcdCtlMsg4LostStranded(hc);
    XhciRetryThreadStep(core);
    core->StagePending = 1;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(core->StagePending == 0, "the deferred entry services staging");
    CHECK(hcdSysUnitsNow() == 0, "no system time");
    asked = 9;
    CHECK(HcdCtlIsoProof(hc, &asked) == 0 && asked == 0, "the tunnel not asked");
    core->PowerDown = 1;
    XhciSuspControllerUp(core);
    CHECK(core->PowerDown == 0, "the controller's up releases admission");
    CHECK(HcdCtlPowered((struct _HCD_CONTROLLER *)(PVOID)&HostB) == 0 &&
              HcdCtlPresent((struct _HCD_CONTROLLER *)(PVOID)&HostB) == 0 &&
              HcdCtlStarted((struct _HCD_CONTROLLER *)(PVOID)&HostB) == 0,
          "no controller: 0");
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* ==== Step 3, its second part ========================================== */

/* A started controller for the second part's cases, its registers as a
 * running controller reads them. */
static RDCU_CTL *powerStart(RDCU_U32 irq)
{
    RDCU_CTL *ctl;

    ctl = create(&HostA);
    lifeStartInit(irq);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    LifeUsbCmd = XHCI_USBCMD_RS | XHCI_USBCMD_INTE | 0x00010000UL;
    LifeUsbSts = 0;
    LifeIman = XHCI_IMAN_IE;
    return ctl;
}

static void powerEnd(RDCU_CTL *ctl)
{
    HostA.Cancel = RDCU_CANCEL_NONE;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
}

static ULONG bmeCommandWrites;

/* Context: fake PCI service in work, no lock held. */
static void bmePciWrite(RDCU_HOST *host, RDCU_U32 offset, RDCU_U32 length)
{
    if (host == &HostA && offset == XHCI_PCI_COMMAND && length == 2) {
        bmeCommandWrites++;
    }
}

/* Context: host work, no lock held. The fake starts with BME already set,
 * then loses it across suspend. Reuse one handle to check grant lifetime. */
static void testBmeResume(void)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    ULONG phase;

    caseStart("Bus Master Enable across PCI power loss");
    ctl = create(&HostA);
    core = RdcuXhciCore(ctl);
    for (phase = 0; phase < 3; phase++) {
        lifeStartInit(RDCU_IRQ_LINE);
        if (phase < 2) {
            LStart.Caps |= RDCU_CAP_XHCI_RESTORE_BME;
        }
        HostA.Pci[XHCI_PCI_COMMAND] = 0x06U;
        XaBmeNotes = 0;
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "BME resume: started");
        if (phase < 2) {
            CHECK(XaBmeNotes == 1 && strcmp(XaBmeNote, "bme.set.granted") == 0 &&
                  XaBmeValue == 0x0006UL, "grant: set BME note carries PCI Command 0006h");
        }
        /* The core has consumed the start mark, as step 17 does. */
        core->Hc.BusMasterCleared = 0;
        CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "BME resume: suspended");
        LifeUsbSts = XHCI_USBSTS_HCH;
        HostA.Pci[XHCI_PCI_COMMAND] = 0x02U;
        LifeResumeReinit = phase == 1;
        LifeResumeRestore = phase != 1;
        LifeResumeBmeReadback = 0;
        XaBmeNotes = 0;
        bmeCommandWrites = 0;
        FhPciWriteHook = bmePciWrite;
        CHECK(RdcuCtlResume(ctl) == RDCU_OK, "BME resume: resumed");
        if (phase < 2) {
            CHECK(LifeResumeBmeAtEntry == 1 &&
                  bmeCommandWrites == 1 &&
                  HostA.Pci[XHCI_PCI_COMMAND] == 0x06U &&
                  LifeResumeBmeReadback == 0x0006UL,
                  "grant: resume sets and reads back BME");
            CHECK(XaBmeNotes == 1 && strcmp(XaBmeNote, "bme.resume.granted") == 0,
                  "grant: resume notes BME re-apply");
            CHECK((core->Hc.Flags & XHCI_EXT_FLAG_STARTED) != 0 &&
                  (core->Hc.Flags & XHCI_EXT_FLAG_SUSPENDED) == 0 &&
                  core->ResumePhase != XHCI_RETRY_RESUME_FAILED &&
                  core->Hc.ResumeReinits == (phase == 1 ? 1UL : 0UL) &&
                  core->Hc.Quirk.Restores == (phase == 0 ? 1UL : 0UL),
                  "grant: the start keeps running");
        } else {
            CHECK(LifeResumeBmeAtEntry == 0 && XaBmeNotes == 0 &&
                  bmeCommandWrites == 0 &&
                  HostA.Pci[XHCI_PCI_COMMAND] == 0x02U,
                  "no grant: resume leaves PCI Command alone");
        }
        CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "BME resume: stopped");
        RdcuCtlRelease(ctl);
    }
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void testPower(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    struct _HCD_CONTROLLER *hc = (struct _HCD_CONTROLLER *)(PVOID)&HostA;
    XHCI_LOCK_WORD w;
    RDCU_U32 nb;
    ULONG v;
    ULONG epoch;
    ULONG gen;
    ULONG mark;
    int wakes;

    caseStart("step 3, second part: a suspend and a restoring resume");
    ctl = powerStart(RDCU_IRQ_LINE);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    epoch = core->PowerEpoch;
    LifeSeq = 0;
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    CHECK(LifePollRevokes == 1 && LifeAtRevoke != 0 &&
              LifeAtRevoke < LifeAtQuirkSuspend &&
              LifeAtQuirkSuspend < LifeAtSuspend,
          "the poller revoked, then the suspend's quirk, then the core's suspend");
    CHECK(LifeQuirkSuspends == 1 && LifeQuirkWhy == XHCI_QK_WHY_NONE,
          "the quirk given a started, mapped, powered verdict");
    CHECK(core->PowerDown == 1 && core->PowerEpoch == epoch + 1,
          "selective suspend's epoch moved, admission down");
    CHECK(core->ResumePhase == XHCI_RETRY_RESUME_PENDING,
          "the resume's phase pending");
    CHECK(LifeRetryPower[1] == 1 && LifeRetryPower[0] == 0,
          "the retry's clean run broken, under the controller lock");
    CHECK(LifeSuspends == 1 && obj->Suspended, "the core's suspend");
    CHECK(!HcdCtlPowered(hc) && HcdCtlStarted(hc), "started, not powered");
    xhciAdaptLock(obj, &w);
    v = HcdCtlDrainAdmitted(hc);
    xhciAdaptUnlock(obj, w);
    CHECK(v == 0, "no drain admitted while suspended");
    CHECK(RdcuCtlSuspend(ctl) == RDCU_E_BUSY && LifeSuspends == 1,
          "a second suspend refused, nothing touched");
    CHECK(RdcuCtlWork(ctl, &nb) == RDCU_WORK_IDLE && LifeEnumPowered == 0,
          "the work entry tells the enumeration not powered");
    xhciAdaptLock(obj, &w);
    core->ShutLatched = 1;
    xhciAdaptUnlock(obj, w);
    gen = core->TolStartGen;
    mark = core->MarkGen;
    wakes = HostA.Wakes;
    LifeResumeRestore = 1;
    LifeSeq = 0;
    CHECK(RdcuCtlResume(ctl) == RDCU_OK, "resumed");
    CHECK(LifeResumes == 1 && LifeRetryPower[0] == 1,
          "the core's resume, the clean run broken again");
    CHECK(core->ShutLatched == 0 && core->TolStartGen == gen + 1,
          "the shutdown's latch cleared, the start generation advanced");
    CHECK(LifeLeftRestored == 1, "a restore: the left command's debt");
    CHECK(core->ResumePhase == XHCI_RETRY_RESUME_RUNNING &&
              core->MarkGen == mark + 1 && core->ResumeKeepPending == 0,
          "no reinitialization: the resume's end here");
    CHECK(LifeQuirkResumedCalls == 1, "the resumed quirks");
    CHECK(!obj->Suspended && HcdCtlPowered(hc), "powered again");
    CHECK(LifeAtGrant > LifeAtResume, "the poller granted after the resume");
    CHECK(HostA.Wakes == wakes + 1, "the work entry woken");
    CHECK(RdcuCtlResume(ctl) == RDCU_E_BUSY && LifeResumes == 1,
          "a second resume refused");
    CHECK(RdcuCtlWork(ctl, &nb) == RDCU_WORK_IDLE && LifeEnumPowered == 1,
          "the enumeration told powered again");
    powerEnd(ctl);
    caseEnd();

    caseStart("successful restore with a root-port connect change");
    {
        static HCD_USB_DEVICE ports[2];
        ctl = powerStart(RDCU_IRQ_LINE);
        core = RdcuXhciCore(ctl);
        memset(ports, 0, sizeof(ports));
        core->Hc.PortMap.PortCount = 2;
        core->Ports[0].PortId = 1;
        core->Ports[1].PortId = 2;
        core->Ports[0].Device = &ports[0];
        core->Ports[1].Device = &ports[1];
        CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
        ports[1].BotFenced = ports[1].BotLatch = ports[1].BotCapturePaused = 1;
        ports[1].BotRecorded.Source = XHCI_BOT_ID_USB;
        ports[1].Ep0Pipe.Paused = 1;
        InitializeListHead(&ports[1].Ep0Pipe.Held);
        LifeResumeRestore = LifeResumeCsc = 1;
        CHECK(RdcuCtlResume(ctl) == RDCU_OK && core->ResumeKeepPending &&
              !core->ResumeSlotsInvalidated, "CSC schedules the local pass");
        CHECK(core->ResumePortReady && !core->ResumeKeepReady,
              "a local CSC pass never arms the HCRST keep pass");
        CHECK(core->Ports[0].ResumeDevice == &ports[0] &&
              ports[0].ResumePortFence && ports[0].Ep0Pipe.Paused == 1 &&
              !core->Ports[1].ResumeDevice && !ports[1].ResumePortFence,
              "only the changed port enters the pass");
        CHECK(!ports[1].BotFenced && !ports[1].BotLatch &&
              !ports[1].BotCapturePaused && !ports[1].BotRecorded.Source &&
              !ports[1].Ep0Pipe.Paused && core->Ports[1].Device == &ports[1],
              "the unchanged port finishes capture and unpauses on restore");
        core->Ports[0].Device = core->Ports[1].Device = NULL;
        powerEnd(ctl);
    }
    caseEnd();

    caseStart("step 3, second part: a reinitializing resume, a failed one");
    ctl = powerStart(RDCU_IRQ_LINE);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    core->Hc.RecoveryFailuresConsecutive = 2;
    mark = core->MarkGen;
    LifeResumeReinit = 1;
    CHECK(RdcuCtlResume(ctl) == RDCU_OK, "resumed");
    CHECK(core->ResumeKeepReady == 1 && core->ResumeKeepPending == 1 &&
              core->ResumePhase == XHCI_RETRY_RESUME_PENDING &&
              core->MarkGen == mark,
          "reinitialized: the keep left to the work entry's pass");
    CHECK(core->Hc.RecoveryFailuresConsecutive == 0,
          "the run of failed recoveries ended by the reinitialization");
    CHECK(core->ResumeInvalidating == 0 && LifeLeftRestored == 0,
          "the mark cleared, no restore's debt");
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended again");
    LifeResumeAnswer = MP_STATUS_FAILURE;
    v = (ULONG)HostA.Failed;
    mark = core->MarkGen;
    CHECK(RdcuCtlResume(ctl) == RDCU_OK, "a failed resume answers OK");
    CHECK(core->ResumePhase == XHCI_RETRY_RESUME_FAILED &&
              core->MarkGen == mark + 1,
          "the phase failed, the marks void");
    CHECK(core->Hc.ControllerFailed && core->Hc.RecoveryRequested &&
              (ULONG)HostA.Failed == v + 1 && LifeWhyRecords == 1,
          "the core's recovery asked, the host told");
    CHECK(LifeQuirkResumedCalls == 1, "no resumed quirk after a failure");
    CHECK(!obj->Suspended && LifePollGrants >= 2,
          "powered, the poller's grant made (its admission its own)");
    core->Hc.ControllerFailed = 0;
    powerEnd(ctl);
    caseEnd();

    caseStart("step 3, second part: a terminal not resumed; the refusals");
    ctl = powerStart(RDCU_IRQ_LINE);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    core->Hc.ControllerFailed = 1;
    core->Hc.RecoveryFailuresConsecutive = XHCI_RECOVERY_MAX_ATTEMPTS;
    CHECK(RdcuCtlResume(ctl) == RDCU_OK && LifeResumes == 0,
          "a terminal: answered, the core's resume not made");
    CHECK(core->Hc.RecoveryFailuresConsecutive == XHCI_RECOVERY_MAX_ATTEMPTS &&
              core->Hc.ControllerFailed,
          "the failure latch kept");
    CHECK(!obj->Suspended, "powered");
    core->Hc.ControllerFailed = 0;
    core->Hc.RecoveryFailuresConsecutive = 0;
    /* Record 0068: the host's mode 4 loss is a terminal the resume does
       not clear; without it the same controller resumes. */
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    TestMsg4Lost = 1;
    CHECK(RdcuCtlResume(ctl) == RDCU_OK && LifeResumes == 0,
          "mode 4 lost: answered, the core's resume not made");
    CHECK(!obj->Suspended, "powered");
    TestMsg4Lost = 0;
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    CHECK(RdcuCtlResume(ctl) == RDCU_OK && LifeResumes == 1,
          "mode 4 not lost: the core's resume made");
    LifeResumes = 0;
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    HostA.Cancel = RDCU_CANCEL_GONE;
    (void)RdcuCtlWork(ctl, &nb);
    CHECK(RdcuCtlResume(ctl) == RDCU_E_GONE && LifeResumes == 0,
          "gone: the resume refused, nothing touched");
    obj->Suspended = 0;
    CHECK(RdcuCtlSuspend(ctl) == RDCU_E_GONE, "gone: the suspend refused");
    powerEnd(ctl);
    caseEnd();

    caseStart("step 3, second part: the shutdown");
    ctl = powerStart(RDCU_IRQ_LINE);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    LifeShutAttempted = 1;
    CHECK(RdcuCtlShutdown(ctl) == RDCU_TRUE, "a quirk attempted");
    CHECK(core->ShutLatched == 1, "the shutdown's latch set");
    CHECK(LifeQuirkShutdowns == 1 && LifeQuirkWhy == XHCI_QK_WHY_NONE &&
              LifeQuirkPsw == 1,
          "the quirks given a ready verdict, the switchover allowing");
    CHECK(LifeSuspends == 0 && LifeStops == 0, "neither a suspend nor a stop");
    LifeShutAttempted = 0;
    CHECK(RdcuCtlShutdown(ctl) == RDCU_FALSE, "no quirk attempted: FALSE");
    xhciAdaptLock(obj, &w);
    core->ShutLatched = 0;
    xhciAdaptUnlock(obj, w);
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    (void)RdcuCtlShutdown(ctl);
    CHECK(LifeQuirkWhy == XHCI_QK_WHY_NOT_D0, "suspended: not in D0");
    CHECK(RdcuCtlResume(ctl) == RDCU_OK && core->ShutLatched == 0,
          "a resume clears the latch");
    powerEnd(ctl);
    ctl = create(&HostA);
    (void)RdcuCtlShutdown(ctl);
    CHECK(LifeQuirkWhy == XHCI_QK_WHY_NOT_STARTED, "never started: not started");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3, second part: the halt from the host's thread");
    ctl = powerStart(RDCU_IRQ_LINE);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    LifeCmdWrites = 0;
    v = ControllerLockCalls;
    CHECK(RdcuCtlHalt(ctl) == RDCU_TRUE, "the halt seen");
    CHECK(ControllerLockCalls == v, "halt takes no controller lock");
    CHECK(LifeCmdWrites == 1 && (LifeCmdLast & XHCI_USBCMD_RS) == 0 &&
              (LifeCmdLast & XHCI_USBCMD_INTE) != 0 &&
              (LifeCmdLast & 0x00010000UL) != 0 &&
              (LifeCmdLast & XHCI_USBCMD_HCRST) == 0,
          "one write: Run/Stop cleared, the other bits kept, no reset");
    CHECK(LifeCmdHeld == 0, "the halt write stays outside the lock");
    CHECK(LifeCmdHalted == 1, "command admission closes before the R/S write");
    CHECK(HostA.DmaKept == 0, "nothing kept");
    LifeUsbCmd = XHCI_USBCMD_RS;
    LifeUsbSts = 0;
    LifeHaltOnClear = 0;
    FhSetClock(100);
    CHECK(RdcuCtlHalt(ctl) == RDCU_FALSE, "a halt not seen");
    CHECK(RdcuSvcClockMs() >= 100 + XHCI_ADAPT_HALT_MS,
          "polled for the bound, stalled");
    CHECK(HostA.DmaKept == 1, "the host told to keep");
    CHECK(RdcuCtlHalt(ctl) == RDCU_FALSE && HostA.DmaKept == 1,
          "told once for the run");
    LifeAllOnes = 1;
    v = LifeCmdWrites;
    CHECK(RdcuCtlHalt(ctl) == RDCU_FALSE && LifeCmdWrites == v,
          "all ones: nothing written, not seen");
    LifeAllOnes = 0;
    LifeHaltOnClear = 1;
    powerEnd(ctl);
    caseEnd();

    caseStart("host halt with a held command turn");
    ctl = powerStart(RDCU_IRQ_LINE);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    obj->Core->Hc.CommandUsers = 1;
    LifeCmdWrites = 0;
    v = ControllerLockCalls;
    FhSetClock(100);
    CHECK(RdcuCtlHalt(ctl) == RDCU_FALSE, "a held command leaves halt unproven");
    CHECK(ControllerLockCalls == v && LifeCmdWrites == 0,
          "held command cannot make halt lock or touch USBCMD");
    CHECK(obj->Core->Hc.CommandHalted && HostA.DmaKept == 1 &&
          RdcuSvcClockMs() == 101, "halt closes admission, stalls one millisecond and keeps DMA");
    obj->Core->Hc.CommandUsers = 0;
    powerEnd(ctl);
    caseEnd();

    caseStart("step 3, second part: the delivery moved by the host");
    ctl = powerStart(RDCU_IRQ_LINE);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    LifeIman = XHCI_IMAN_IE | XHCI_IMAN_IP;
    HostA.Kicks = 0;
    v = LifePollGrants;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_MESSAGE) == RDCU_E_PARAM &&
              RdcuCtlDelivery(ctl, 7) == RDCU_E_PARAM,
          "a mode that is neither refused");
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_LINE) == RDCU_OK && LifeCmdWrites == 0,
          "already live: nothing written");
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_NONE) == RDCU_OK, "moved to polling");
    CHECK(!core->PollConnected, "NONE ends connected interval");
    CHECK(core->Hc.EventDelivery == XHCI_POLL_DELIVERY_POLL && obj->HostPolled &&
              (core->Hc.Flags & XHCI_EXT_FLAG_INTERRUPTS) == 0 &&
              core->Counters.IntrDelivery == XHCI_POLL_DELIVERY_POLL,
          "the delivery the poll's");
    CHECK((LifeCmdLast & XHCI_USBCMD_INTE) == 0 &&
              (LifeCmdLast & XHCI_USBCMD_RS) != 0 &&
              LifeCmdCtx == FH_CTX_INTERRUPT && LifeCmdHeld == 1,
          "INTE cleared inside the interrupt's exclusion, the lock held");
    CHECK((LifeImanLast & (XHCI_IMAN_IE | XHCI_IMAN_IP)) == 0 &&
              (LifeIman & XHCI_IMAN_IP) != 0,
          "IE cleared, the pending one left for the drain");
    CHECK(LifePollOpens == 2 && LifePollRole == XHCI_POLL_ROLE_SERVE &&
              LifePollGrants == v + 1 && HostA.Kicks == 1,
          "the poller opened to serve, granted, a kick");
    CHECK(HostA.DeliveryPolled == 0, "the host's own move not told back");
    FhSetContext(FH_CTX_INTERRUPT);
    LifeIsrClaim = TRUE;
    CHECK(RdcuCtlInterrupt(ctl) == RDCU_FALSE && HostA.Kicks == 1,
          "no interrupt answered as its own after the move");
    FhSetContext(FH_CTX_WORK);
    /* Model an automatic move: it must retain the connection until an
     * explicit NONE retires it. A refused containment keeps that debt. */
    core->PollConnected = 1;
    core->Hc.LineMoved = 1;
    core->Hc.LineRetired = 0;
    v = LifePollContains;
    LifeContainAnswer = 0;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_NONE) == RDCU_E_BUSY &&
              core->PollConnected && LifePollContains == v + 1,
          "uncontained automatic move retains connection");
    LifeContainAnswer = 1;
    v = LifeCmdWrites;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_NONE) == RDCU_OK &&
              !core->PollConnected && LifeCmdWrites == v,
          "already polled NONE contains then ends connected interval");
    v = LifePollContains;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_NONE) == RDCU_OK &&
              LifePollContains == v && !core->PollConnected,
          "repeated NONE does not retire a disconnected handler");
    v = LifePollRevokes;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_LINE) == RDCU_OK, "moved back");
    CHECK(LifePollRevokes == v + 1, "the poll's service revoked first");
    CHECK(core->Hc.EventDelivery == XHCI_POLL_DELIVERY_LINE && !obj->HostPolled &&
              (core->Hc.Flags & XHCI_EXT_FLAG_INTERRUPTS) != 0,
          "live again");
    CHECK(core->PollConnected, "reconnect before enable");
    CHECK((LifeCmdLast & XHCI_USBCMD_INTE) != 0 &&
              (LifeCmdLast & XHCI_USBCMD_HCRST) == 0 &&
              (LifeImanLast & XHCI_IMAN_IE) != 0 &&
              (LifeImanLast & XHCI_IMAN_IP) == 0 && LifeCmdCtx == FH_CTX_INTERRUPT,
          "IE then INTE set inside the exclusion");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(ctl) == RDCU_TRUE, "claims again");
    FhSetContext(FH_CTX_WORK);
    LifeAllOnes = 1;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_NONE) == RDCU_E_GONE &&
              core->PollConnected &&
              core->Hc.EventDelivery == XHCI_POLL_DELIVERY_POLL,
          "all ones: gone, not live");
    LifeAllOnes = 0;
    v = LifeCmdWrites;
    LifeAllOnes = 1;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_LINE) == RDCU_E_GONE &&
              core->Hc.EventDelivery == XHCI_POLL_DELIVERY_POLL &&
              LifeCmdWrites == v,
          "all ones on the way back: gone, nothing written, still polled");
    LifeAllOnes = 0;
    core->Hc.ControllerFailed = 1;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_LINE) == RDCU_E_BUSY, "failed: busy");
    core->Hc.ControllerFailed = 0;
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK &&
              RdcuCtlDelivery(ctl, RDCU_IRQ_LINE) == RDCU_E_BUSY,
          "suspended: busy");
    CHECK(RdcuCtlResume(ctl) == RDCU_OK, "resumed");
    powerEnd(ctl);
    ctl = powerStart(RDCU_IRQ_NONE);
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_LINE) == RDCU_E_PARAM,
          "a polled start cannot be switched on");
    v = LifeCmdWrites;
    CHECK(RdcuCtlDelivery(ctl, RDCU_IRQ_NONE) == RDCU_OK && LifeCmdWrites == v,
          "a polled start: already polled");
    powerEnd(ctl);
    caseEnd();

    caseStart("step 3, second part: the hand-back to the firmware");
    LifeInitLegacy = LifeLegOffset;
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    lifeStartInit(RDCU_IRQ_LINE);
    LStart.PciCommand = XHCI_ADAPT_PCI_MEMORY | XHCI_ADAPT_PCI_MASTER;
    LStart.PciCommandValid = RDCU_TRUE;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    CHECK(obj->BiosOwed && obj->BiosCap == LifeLegOffset,
          "the take-over's capability owed");
    CHECK(RdcuCtlBiosReturn(ctl, RDCU_NULL) == RDCU_E_PARAM, "no outcome");
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_BUSY &&
              nb == RDCU_BIOS_REFUSED,
          "started: busy");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    /* One RsvdP bit (20) and one defined bit (16) set, as read. */
    LifeUsbCmd = 0x00100000UL | 0x00010000UL;
    LifeUsbSts = XHCI_USBSTS_HCH;
    LifeLeg[0] = XHCI_USBLEGSUP_OS_OWNED | 0x00000201UL;
    LifeLeg[1] = XHCI_ADAPT_LEGCTL_SMI_OS_OWN;
    HostA.Pci[4] = 0x00;
    HostA.Pci[5] = 0x04;
    core->Hc.SavedStateValid = 1;
    LifeSeq = 0;
    LifeCmdWrites = 0;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK &&
              nb == RDCU_BIOS_NOTIFIED,
          "relinquished, the firmware told");
    CHECK(LifeHcrstWrites == 1 && LifeCmdWrites == 1 &&
              LifeCmdLast == (0x00100000UL | XHCI_USBCMD_HCRST),
          "one HCRST write, RsvdP as read, no other defined bit");
    CHECK(LifeAtHcrst != 0 && LifeAtHcrst < LifeAtLegWrite && LifeLegWrites == 1,
          "the reset before the offer, one write of the capability");
    CHECK(LifeLeg[0] == 0x00000201UL, "OS Owned cleared, the rest as read");
    CHECK(HostA.Pci[4] == (XHCI_ADAPT_PCI_MEMORY | XHCI_ADAPT_PCI_MASTER) &&
              HostA.Pci[5] == 0x04,
          "the Command register put back, the other bits as read");
    CHECK(core->Hc.SavedStateValid == 0, "the saved image void");
    v = LifeLegWrites;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK &&
              nb == RDCU_BIOS_NOTIFIED && LifeLegWrites == v &&
              LifeHcrstWrites == 1,
          "relinquished already: the outcome kept, nothing written");
    lifeStartInit(RDCU_IRQ_LINE);
    LStart.PciCommandValid = RDCU_FALSE;
    LifeUsbSts = 0;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started again");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    LifeLeg[0] = XHCI_USBLEGSUP_OS_OWNED;
    LifeLeg[1] = 0;
    LifeUsbSts = 0;
    v = LifeLegWrites;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_REFUSED &&
              nb == RDCU_BIOS_REFUSED && LifeLegWrites == v &&
              LifeHcrstWrites == 1,
          "not halted: refused, nothing written");
    LifeUsbSts = XHCI_USBSTS_HCH;
    LifeResetCompletes = 0;
    HostA.BusMasterOffs = 0;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_TIMEOUT &&
              nb == RDCU_BIOS_RESET_FAILED,
          "a reset that does not complete");
    CHECK(LifeLegWrites == v && HostA.BusMasterOffs == 1 && obj->BiosOwed,
          "nothing offered, bus mastering off, still owed");
    LifeResetCompletes = 1;
    LifeUsbCmd &= ~XHCI_USBCMD_HCRST;
    LifeUsbSts = XHCI_USBSTS_HCH;
    HostA.Pci[4] = 0x00;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK && nb == RDCU_BIOS_SILENT,
          "tried again from the reset: relinquished, no SMI asked");
    CHECK(HostA.Pci[4] == 0x00, "no PciCommand read: the register untouched");
    CHECK(LifeLeg[0] == 0, "OS Owned cleared");
    RdcuCtlDestroy(ctl);

    /* Owed, then a restart refused before the core's start (no decode):
       the hand-back reaches the registers through that start's window and
       the owing start's offset; then a controller gone at each stage. */
    LifeInitLegacy = LifeLegOffset;
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    lifeStartInit(RDCU_IRQ_LINE);
    LStart.PciCommand = XHCI_ADAPT_PCI_MEMORY | XHCI_ADAPT_PCI_MASTER;
    LStart.PciCommandValid = RDCU_TRUE;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started, owed");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    FhDmaFailAt = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_NOMEM,
          "a restart refused before the core's start");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    CHECK(obj->BiosOwed && obj->Core->Hc.HcInfo.OperationalOffset == 0,
          "still owed, the extension reset");
    LifeUsbCmd = 0;
    LifeUsbSts = XHCI_USBSTS_HCH;
    LifeLeg[0] = XHCI_USBLEGSUP_OS_OWNED;
    LifeLeg[1] = 0;
    HostA.Pci[4] = 0x06;
    HostA.Pci[5] = 0x00;
    HostA.BusMasterOffs = 0;
    LifeRegBad = 0;
    LifeOnesAfter = 3;
    v = LifeHcrstWrites;
    mark = LifeLegWrites;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_REFUSED &&
              nb == RDCU_BIOS_REFUSED && LifeHcrstWrites == v &&
              HostA.BusMasterOffs == 0 && obj->BiosOwed,
          "gone before the reset: refused, nothing written, still owed");
    LifeAllOnes = 0;
    LifeOnesAfter = 4;
    HostA.Pci[4] = 0x00;
    obj->Core->Hc.SavedStateValid = 1;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_REFUSED &&
              nb == RDCU_BIOS_REFUSED && LifeHcrstWrites == v + 1 &&
              HostA.BusMasterOffs == 0 && LifeLegWrites == mark &&
              HostA.Pci[4] == 0x00 && obj->Core->Hc.SavedStateValid == 1,
          "gone after the reset's write: refused, nothing more written");
    HostA.Pci[4] = 0x06;
    LifeAllOnes = 0;
    LifeLegCtlOnes = 1;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_REFUSED &&
              nb == RDCU_BIOS_REFUSED && LifeLegWrites == mark && obj->BiosOwed,
          "USBLEGCTLSTS all ones: no offer");
    LifeLegCtlOnes = 0;
    HostA.Pci[4] = 0xFF;
    HostA.Pci[5] = 0xFF;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_REFUSED &&
              nb == RDCU_BIOS_REFUSED && LifeLegWrites == mark &&
              HostA.Pci[4] == 0xFF,
          "the Command register FFFFh: no write, no offer");
    HostA.Pci[4] = 0x06;
    HostA.Pci[5] = 0x00;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK && nb == RDCU_BIOS_SILENT &&
              LifeLeg[0] == 0,
          "then relinquished");
    CHECK(LifeRegBad == 0,
          "every access through the window and the owing start's offset");
    RdcuCtlDestroy(ctl);
    LifeInitLegacy = 0;
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "a start");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    v = LifeHcrstWrites;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK &&
              nb == RDCU_BIOS_NO_CAPABILITY && LifeHcrstWrites == v,
          "no capability found: nothing written");
    FhDmaFailAt = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_NOMEM,
          "a restart refused before the core's start");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    mark = LifeLegWrites;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK &&
              nb == RDCU_BIOS_NOT_ACQUIRED && LifeHcrstWrites == v &&
              LifeLegWrites == mark,
          "that restart ran no take-over: not acquired, nothing written");
    RdcuCtlDestroy(ctl);
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    LifeInitAnswer = MP_STATUS_FAILURE;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_FAILED, "a failed start");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK &&
              nb == RDCU_BIOS_NOT_ACQUIRED,
          "a failed start with nothing claimed: not acquired");
    RdcuCtlDestroy(ctl);
    /* The capability found but no ownership written (the take-over
       declined), the start failed, the registers answering later. */
    LifeInitLegacy = LifeLegOffset;
    LifeInitNoClaim = 1;
    LifeLeg[0] = 0x00000001UL;
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_FAILED, "a failed start");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    LifeUsbSts = XHCI_USBSTS_HCH;
    v = LifeHcrstWrites;
    mark = LifeLegWrites;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_OK &&
              nb == RDCU_BIOS_NOT_ACQUIRED && LifeHcrstWrites == v &&
              LifeLegWrites == mark,
          "found, not claimed: not acquired, nothing written");
    RdcuCtlDestroy(ctl);
    LifeInitNoClaim = 0;
    LifeInitLegacy = 0;
    LifeInitAnswer = MP_STATUS_SUCCESS;
    LifeInitLegacy = LifeLegOffset;
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "a start");
    LifeStopProven = 0;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    v = LifeHcrstWrites;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_FAILED &&
              nb == RDCU_BIOS_REFUSED && LifeHcrstWrites == v,
          "the memory kept: refused, nothing written");
    RdcuCtlDestroy(ctl);
    LifeStopProven = 1;
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "a start");
    HostA.BusMasterAnswer = RDCU_OK;
    (void)RdcuCtlStop(ctl, RDCU_TRUE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_FAILED,
          "gone, its memory kept by the stop: the kept memory's refusal first");
    ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core->CommonBufferPinned = 0;
    CHECK(RdcuCtlBiosReturn(ctl, &nb) == RDCU_E_REFUSED &&
              nb == RDCU_BIOS_REFUSED && LifeHcrstWrites == v,
          "gone: refused, nothing written");
    RdcuCtlDestroy(ctl);
    LifeInitLegacy = 0;
    caseEnd();

    caseStart("step 3, second part: the snapshot");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    {
        UCHAR buf[RDCU_SNAP_HEADER_BYTES + sizeof(XHCIHC_COUNTERS) + 8];
        RDCU_SIZE sz;
        ULONG whole = RDCU_SNAP_HEADER_BYTES + (ULONG)sizeof(XHCIHC_COUNTERS);

        obj->Core->Counters.PollKicks = 0x12345678UL;
        obj->Core->Counters.IntrReason = 9;
        memset(buf, 0xA5, sizeof(buf));
        CHECK(RdcuCtlSnapshot(ctl, buf, sizeof(buf), &sz) == RDCU_OK &&
                  sz == whole,
              "the header and the counter block, whole (record 0072)");
        CHECK(SnapW(buf, 0) == RDCU_SNAP_MAGIC && SnapW(buf, 4) == RDCU_SNAP_VERSION &&
                  SnapW(buf, 8) == RDCU_SNAP_HEADER_BYTES && SnapW(buf, 12) == whole &&
                  SnapW(buf, 16) == whole && SnapW(buf, 20) == RDCU_LOG_CORE_XHCI &&
                  SnapW(buf, 24) == RDCU_SNAP_BODY_XHCI && SnapW(buf, 28) == 0 &&
                  SnapW(buf, 32) == RDCU_SNAP_HEADER_BYTES &&
                  SnapW(buf, 36) == sizeof(XHCIHC_COUNTERS) / 4 &&
                  SnapW(buf, 40) == RDCU_CONTRACT_VERSION,
              "the header's words");
        CHECK(memcmp(buf + RDCU_SNAP_HEADER_BYTES, &obj->Core->Counters, sizeof(XHCIHC_COUNTERS)) == 0 &&
                  buf[whole] == 0xA5,
              "the block copied as it stands behind the header, nothing past it");
        memset(buf, 0xA5, sizeof(buf));
        CHECK(RdcuCtlSnapshot(ctl, buf, RDCU_SNAP_HEADER_BYTES + 6, &sz) == RDCU_OK &&
                  sz == RDCU_SNAP_HEADER_BYTES + 6 &&
                  memcmp(buf + RDCU_SNAP_HEADER_BYTES, &obj->Core->Counters, 6) == 0 &&
                  buf[RDCU_SNAP_HEADER_BYTES + 6] == 0xA5 &&
                  SnapW(buf, 12) == RDCU_SNAP_HEADER_BYTES + 6 && SnapW(buf, 16) == whole &&
                  SnapW(buf, 28) == RDCU_SNAPF_CUT_BY_MAX,
              "at most max bytes, cut flagged, the whole size given");
        memset(buf, 0x5A, sizeof(buf));
        CHECK(RdcuCtlSnapshot(ctl, buf, RDCU_SNAP_HEADER_BYTES - 1, &sz) == RDCU_E_PARAM && sz == 0,
              "below the header refused");
        {
            ULONG k;
            int same = 1;

            for (k = 0; k < sizeof(buf); k++) {
                if (buf[k] != 0x5A) {
                    same = 0;
                }
            }
            CHECK(same, "nothing written below the header");
        }
        CHECK(RdcuCtlSnapshot(ctl, buf, 6, RDCU_NULL) == RDCU_E_PARAM,
              "no count's storage");
        sz = 3;
        CHECK(RdcuCtlSnapshot(ctl, RDCU_NULL, 64, &sz) == RDCU_E_PARAM && sz == 0,
              "no buffer for a max");
        FhSetContext(FH_CTX_DEFERRED);
        memset(buf, 0xA5, sizeof(buf));
        CHECK(RdcuCtlSnapshot(ctl, buf, RDCU_SNAP_HEADER_BYTES, &sz) == RDCU_OK && sz == RDCU_SNAP_HEADER_BYTES,
              "from deferred context, the header alone");
        CHECK(SnapW(buf, 0) == RDCU_SNAP_MAGIC && SnapW(buf, 12) == RDCU_SNAP_HEADER_BYTES &&
                  SnapW(buf, 16) == whole && SnapW(buf, 28) == RDCU_SNAPF_CUT_BY_MAX &&
                  SnapW(buf, 32) == RDCU_SNAP_HEADER_BYTES && SnapW(buf, 44) == (ULONG)RdcuSvcClockMs() &&
                  buf[RDCU_SNAP_HEADER_BYTES] == 0xA5,
              "the header alone: the whole size, cut, the clock, nothing past it");
        FhSetContext(FH_CTX_WORK);
        CHECK(FhCtlHeld() == 0, "the lock let go");
    }
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* ---- The second part's host names --------------------------------------- */

static void testConfigDmaClose(ULONG pinned)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    struct _HCD_CONTROLLER *hc = (struct _HCD_CONTROLLER *)(PVOID)&HostA;
    PVOID window;
    int dma;

    caseStart(pinned ? "configuration DMA close while pinned" : "configuration DMA close");
    ctl = create(&HostA);
    core = ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core;
    dma = FhDmaLive;
    window = RdcuSvcDmaAlloc(&HostA, HCD_CONFIG_DMA_BYTES, HCD_CONFIG_DMA_BYTES,
                             HCD_CONFIG_DMA_BYTES, &core->ConfigDmaPa);
    core->ConfigDmaVa = window;
    core->CommonBufferPinned = pinned;
    CHECK(window != NULL && FhDmaLive == dma + 1, "configuration window allocated");
    HcdDmaClose(hc);
    CHECK(FhDmaLive == dma + (int)pinned, "window freed only when unpinned");
    CHECK(core->ConfigDmaVa == NULL && core->ConfigDmaPa == 0, "window fields cleared");
    HcdDmaClose(hc);
    CHECK(FhDmaLive == dma + (int)pinned, "second close has no window to free");
    if (pinned && FhDmaLive == dma + 1) {
        RdcuSvcDmaFree(&HostA, window, HCD_CONFIG_DMA_BYTES);
    }
    core->CommonBufferPinned = 0;
    RdcuCtlDestroy(ctl);
    /* The fake host records a violation for a wrong free size, owner or address. */
    caseEnd();
}

static void testPowerNames(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    PHCD_USB_DEVICE dev;
    HCD_PORT port;
    struct _HCD_CONTROLLER *hc = (struct _HCD_CONTROLLER *)(PVOID)&HostA;
    RDCU_DEVADDR pa;
    PVOID va;
    int dma;

    caseStart("step 3, second part: the blocks of the streams and rings");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    dma = FhDmaLive;
    pa = 1;
    FhDmaNext = 0x00100010UL;   /* the next free address not on a page */
    va = HcdDmaStreamAlloc(hc, 3 * XHCI_PAGE_SIZE, &pa);
    CHECK(va != NULL && pa != 0 && (pa & (XHCI_PAGE_SIZE - 1)) == 0 &&
              FhDmaLive == dma + 1,
          "a page-aligned block");
    HcdDmaStreamFree(hc, 3 * XHCI_PAGE_SIZE, pa, va);
    CHECK(FhDmaLive == dma, "given back");
    FhDmaFailAt = 1;
    pa = 7;
    CHECK(HcdDmaStreamAlloc(hc, XHCI_PAGE_SIZE, &pa) == NULL && pa == 7,
          "a refusal: NULL, nothing written");
    va = HcdDmaStreamAlloc(hc, XHCI_PAGE_SIZE, &pa);
    core->CommonBufferPinned = 1;
    HcdDmaStreamFree(hc, XHCI_PAGE_SIZE, pa, va);
    CHECK(FhDmaLive == dma + 1, "pinned: kept");
    core->CommonBufferPinned = 0;
    HcdDmaStreamKeep(hc, XHCI_PAGE_SIZE);
    CHECK(HostA.DmaKept == 1, "one block kept: every block kept");
    CHECK(HcdDmaStreamAlloc((struct _HCD_CONTROLLER *)(PVOID)&HostB,
                            XHCI_PAGE_SIZE, &pa) == NULL,
          "no controller: NULL");
    FhSetClock(1234);
    CHECK(HcdEnumSettleClock() == 12340000UL, "the settle clock in 100 ns");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("step 3, second part: the features off");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    dev = devNew(&HostA);
    RdcuXhciSuspConfigure(ctl, RDCU_XHCI_SUSP_DWORD, 1, RDCU_FALSE);
    CHECK(core->Counters.SuspSwitchRead == RDCU_XHCI_SUSP_DWORD &&
              !core->SuspOn && !core->Counters.SuspSwitch,
          "worker provisioning failure leaves the feature off");
    RdcuXhciSuspConfigure(ctl, RDCU_XHCI_SUSP_DWORD, 1, RDCU_FALSE);
    CHECK(!core->SuspOn, "second read cannot turn the feature back on");
    CHECK(core->SuspOn == 0, "selective suspend's switch off");
    dev->BotLatch = 1;
    dev->BotKeeping = 1;
    CHECK(XhciBotFlags(core, dev) == 0 && XhciBotLatch(core, dev) == 0 &&
              XhciBotRestore(RdcuXhciCore(ctl), dev) == 0,
          "no Bulk-Only keep");
    CHECK(XhciBotReopen(RdcuXhciCore(ctl), dev) == 0 && dev->BotLatch == 0 && dev->BotKeeping == 0,
          "the reopening clears a latch's words");
    dev->BotXferArmed = 1;
    dev->BotXferDone = 0;
    XhciBotXferRetired(RdcuXhciCore(ctl), dev);
    CHECK(dev->BotXferArmed == 0 && dev->BotXferDone == 1,
          "the bus's own transfer retired as the bus driver retires it");
    memset(&port, 0, sizeof(port));
    port.ConnectGen = 4;
    dev->SuspWakeDue = 1;
    dev->FwFirsts = 2;
    dev->FwCapable = 3;
    dev->FwArmedAll = 4;
    dev->Susp.State = XHCI_SUSP_GONE;
    XhciSuspDeviceInit(dev, &port);
    CHECK(dev->Susp.State == XHCI_SUSP_ACTIVE &&
              dev->SuspWakeDue == 0 && dev->FwFirsts == 0 &&
              dev->FwCapable == 0 && dev->FwArmedAll == 0,
          "a new device's link active, its words clear");
    CHECK(XhciSuspLinkActive(dev) == 1 &&
              !XhciSuspDefers(dev, RDCU_FALSE),
          "active link does not defer");
    CHECK(XhciSuspOwnsPort(core, &port) == 0, "no port owned");
    XhciSuspRootSample(core, &port, 0xFFFFFFFFUL, 0xFFFFFFFFUL);
    XhciSuspHubSample(core, &port, 1, 1, 1);
    XhciSuspSsHubSample(core, &port, 1, 1, 1);
    XhciSuspService(core);
    XhciSuspCfgEnter(core, dev);
    XhciSuspCfgExit(core, dev, NULL, 0, 1);
    CHECK(dev->Susp.State == XHCI_SUSP_ACTIVE && dev->FwCapable == 0,
          "no sample, pass or transaction changes the link");
    dev->SuspWakeDue = 1;
    {
        XHCI_LOCK_WORD word;

        XhciControllerLockAcquire(&core->Hc, &word);
        XhciSuspDeviceGone(core, dev);
        XhciControllerLockRelease(&core->Hc, word);
    }
    CHECK(dev->Susp.State == XHCI_SUSP_GONE &&
              dev->SuspWakeDue == 0 && XhciSuspLinkActive(dev) == 0 &&
              XhciSuspDefers(dev, RDCU_FALSE),
          "a device leaving: gone");
    HcdDoorService(hc, 1);
    HcdDoorService(hc, 0);
    HcdDoorFlushDevice(hc, dev);
    HcdCfgReleaseEnter(hc, dev);
    HcdCfgReleaseLeave(hc, dev);
    XhciMemFree(dev);
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* ==== Record 0063, step 2x: the isochronous slice through the table ===== */

/* The core's frame read (xhci_init.c), which this suite does not link: the
 * axis the case sets, counted, its context checked. */
static ULONG FakeFrame;
static ULONG FakeUframe;
static ULONG FakeFrameReads;
static ULONG FakeFrameAdvance;

ULONG XhciFrameRead(PXHCI_EXTENSION ext, PULONG microframe)
{
    ULONG frame = FakeFrame;

    (VOID)ext;
    FakeFrame += FakeFrameAdvance;
    CHECK(FhContext() == FH_CTX_WORK || FhContext() == FH_CTX_DEFERRED,
          "the frame read in deferred or work context");
    FakeFrameReads++;
    if (microframe != NULL) {
        *microframe = FakeUframe;
    }
    return frame;
}

/* The frame-number-only read uses the same clock as the submit check. */
ULONG XhciFrameNumber(PXHCI_EXTENSION ext)
{
    return XhciFrameRead(ext, NULL);
}

/* The refusal case has no engine packet block to read. */
PUSBPORT_ISO_TRANSFER XhciXferIsoBlockAt(PVOID base, ULONG index, ULONG stride)
{
    (void)index;
    (void)stride;
    CHECK(base == NULL, "no isochronous DMA block was installed");
    return NULL;
}

static RDCU_ISO_PACKET IsoPk[XHCI_XFER_MAX_ISO_QUEUE_PACKETS + 1];

/* An isochronous pipe of Dev, as testPart lays one out, its packet bound
 * `max` (62 on a pool ring, 128 on a ring page). */
static PHCD_PIPE isoPipe(ULONG max)
{
    PHCD_PIPE iso;
    ULONG bytes;

    bytes = XhciPipeRecordBytes(HCD_ISO_PIPE_XFERS) +
            HcdPipeHostBytes(HCD_ISO_PIPE_XFERS, 1);
    iso = (PHCD_PIPE)RdcuSvcMemAlloc(bytes);
    HcdPipeHostInit(iso, Dev, HCD_ISO_PIPE_XFERS, 1);
    iso->TransferType = XHCI_PIPE_XFER_ISOCH;
    iso->Dci = 5;
    iso->EndpointAddress = 0x03;
    iso->IsoMaxPackets = max;
    iso->Ep.Interval = 3;
    iso->Ep.MaxEsitPayload = 1023;
    iso->Ring = &iso->OwnRing;
    iso->Queue = &iso->OwnQueue;
    return iso;
}

static void isoOwn(OWN *o, PHCD_PIPE iso, ULONG count, RDCU_U32 policy,
                   RDCU_U32 start)
{
    ULONG i;

    ownInit(o, (RDCU_PIPE *)(PVOID)iso->Host, 0);
    o->X.DevAddr = 0x200000UL;
    o->X.Length = (RDCU_SIZE)(count * 100UL);
    o->X.Packets = IsoPk;
    o->X.PacketCount = count;
    o->X.StartPolicy = policy;
    o->X.StartFrame = start;
    for (i = 0; i < count && i < sizeof(IsoPk) / sizeof(IsoPk[0]); i++) {
        IsoPk[i].Offset = i * 100UL;
        IsoPk[i].Length = 100UL;
    }
}

/* A submit expected to be refused: one accepted in error (kept at the
 * pipe's gate, which the cases close first) is ended alone, so that the
 * case fails on its check and not later. */
static RDCU_STATUS isoRefused(OWN *o)
{
    RDCU_STATUS s = submit(o);

    if (s == RDCU_OK) {
        (VOID)RdcuXferCancelOne(o->X.Pipe, &o->X);
        deferred();
    }
    return s;
}

static void testIsoFillRefusal(void)
{
    PHCD_PIPE iso;
    OWN transfer;
    int i;

    caseStart("iso: a start that expires between submit and fill");
    rig();
    Obj->AtOnce = 1;
    iso = isoPipe(62);
    FakeFrame = 5000;
    FakeFrameAdvance = 1;
    isoOwn(&transfer, iso, 4, RDCU_ISO_AT_FRAME, FakeFrame - 1024UL);
    HostA.Kicks = 0;

    for (i = 0; i < 3; i++) {
        transfer.X.StartFrame = FakeFrame - 1024UL;
        CHECK(submit(&transfer) == RDCU_OK, "submit accepts the start before it expires");
        CHECK(transfer.Calls == i && !IsListEmpty(&Core->DoneList),
              "fill refusal queues completion without an inline callback");
        CHECK(HostA.Kicks == i + 1, "one kick for this refused fill");
        deferred();
        CHECK(transfer.Calls == i + 1 && transfer.Status == RDCU_E_FRAME &&
              transfer.Actual == 0 && IsListEmpty(&Core->DoneList),
              "the deferred pass completes the refusal once");
        deferred();
        CHECK(transfer.Calls == i + 1 && HostA.Kicks == i + 1,
              "an empty pass delivers no callback and requests no kick");
    }

    FakeFrameAdvance = 0;
    XhciMemFree(iso);
    unrig();
    caseEnd();
}

static void testIsoQueueSetting(void)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    RDCU_DMA_NEED standard;
    RDCU_DMA_NEED deep;

    caseStart("iso: latch the queue setting at start and provision deep DMA");
    ctl = create(&HostA);
    core = ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core;
    lifeStartInit(RDCU_IRQ_LINE);
    LSettings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_FOUND;
    LSettings[RDCU_SET_ISO_QUEUE_MS].Value = 320;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    LSettings[RDCU_SET_ISO_QUEUE_MS].Value = 0;
    CHECK(core->IsoQueueMs == 320, "setting latched independently of host storage");
    CHECK(xhciAdaptCtlDmaNeed(ctl, &deep) == RDCU_OK, "deep DMA estimate");
    core->IsoQueueMs = 0;
    CHECK(xhciAdaptCtlDmaNeed(ctl, &standard) == RDCU_OK, "default DMA estimate");
    CHECK(deep.Base == standard.Base + 31 && deep.PerIntPipe == standard.PerIntPipe + 19 &&
          deep.Margin == standard.Margin + 26, "event and padded transfer backing");
    powerEnd(ctl);
    caseEnd();
}

static void testIso(void)
{
    PHCD_PIPE iso;
    RDCU_PIPE *isoH;
    RDCU_FRAME fr;
    RDCU_ISO_INFO info;
    OWN a;
    OWN b;
    int live;
    ULONG reads;
    ULONG k;
    static const ULONG maxes[] = { 62, 128, 328, 467, 510, 512, 1024 };

    caseStart("iso: the table's frame and pipe limits (record 0063, step 2x)");
    rig();
    CHECK(RdcuCoreXhci.CtlFrame == xhciAdaptCtlFrame &&
              RdcuCoreXhci.PipeIsoInfo == xhciAdaptPipeIsoInfo,
          "the two members named");
    FakeFrame = 0x12345678UL;
    FakeUframe = 5;
    reads = FakeFrameReads;
    CHECK(RdcuCtlFrame(Ctl, RDCU_NULL) == RDCU_E_PARAM &&
              FakeFrameReads == reads, "no storage: RDCU_E_PARAM, nothing read");
    memset(&fr, 0xEE, sizeof(fr));
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 0x12345678UL &&
              fr.Microframe == 5 && FakeFrameReads == reads + 1,
          "the frame and its microframe from one read");
    FakeUframe = RDCU_NO_MICROFRAME;
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK &&
              fr.Microframe == RDCU_NO_MICROFRAME,
          "no microframe where the counter was not read");

    iso = isoPipe(62);
    isoH = (RDCU_PIPE *)(PVOID)iso->Host;
    Core->Hc.HcInfo.IstFrames = 1;
    FakeUframe = 2;
    memset(&info, 0xEE, sizeof(info));
    CHECK(RdcuPipeIsoInfo(isoH, &info) == RDCU_OK, "the limits answered");
    CHECK(info.Frame == 0x12345678UL && info.Microframe == 2,
          "now, read in the same call");
    CHECK(info.IntervalUframes == 8 && info.MaxPackets == 62 &&
              info.MaxPacketBytes == 1023,
          "the interval in microframes, the pipe's bound, its payload");
    CHECK(info.Lead == 2 && info.Ahead == 895 && info.Behind == 1024 &&
              info.Span == 0 && info.Flags == RDCU_ISOF_MOVES,
          "IST + 1, the Frame ID window, no span, the start may move");
    iso->Ep.Interval = 0;
    for (k = 0; k < 3; k++) {
        static const ULONG payloads[3] = { 49152, 65536, 524288 };
        static const ULONG counts[3] = { 3, 2, 1 };

        iso->Ep.MaxEsitPayload = payloads[k];
        iso->IsoMaxPackets = counts[k];
        CHECK(RdcuPipeIsoInfo(isoH, &info) == RDCU_OK &&
                  info.MaxPacketBytes == payloads[k] &&
                  info.MaxPackets == counts[k] && info.IntervalUframes == 1,
              "wide limits report the actual ESIT and admitted packet count");
    }
    iso->IsoMaxPackets = 62;
    iso->Ep.MaxEsitPayload = 1023;
    iso->Ep.Interval = 3;
    CHECK(RdcuPipeIsoInfo(isoH, RDCU_NULL) == RDCU_E_PARAM, "no storage");
    CHECK(RdcuPipeIsoInfo(BulkH, &info) == RDCU_E_PARAM, "a bulk pipe");
    Dev->Host->Absent = 1;
    CHECK(RdcuPipeIsoInfo(isoH, &info) == RDCU_E_GONE,
          "RDCU_E_GONE once the absence notice has begun");
    Dev->Host->Absent = 0;
    CHECK(xhciAdaptStatusOf(HCD_USBD_BAD_START_FRAME) == RDCU_E_FRAME,
          "a bad start frame the adapter ends is RDCU_E_FRAME");
    XhciMemFree(iso);
    unrig();
    caseEnd();

    for (k = 0; k < sizeof(maxes) / sizeof(maxes[0]); k++) {
        caseStart("iso: the per-pipe packet bound at submit");
        rig();
        iso = isoPipe(maxes[k]);
        isoH = (RDCU_PIPE *)(PVOID)iso->Host;
        FakeFrame = 5000;
        live = FhMemLive;
        /* the gate closed so that no record is filled for a transfer
           accepted, at the bound below or in error here */
        iso->Host->Gate = 1;
        isoOwn(&a, iso, maxes[k] + 1, RDCU_ISO_ASAP, 0);
        CHECK(isoRefused(&a) == RDCU_E_PARAM, "ASAP, MaxPackets + 1 refused");
        isoOwn(&a, iso, maxes[k] + 1, RDCU_ISO_AT_FRAME, 5010);
        CHECK(isoRefused(&a) == RDCU_E_PARAM, "at a frame, MaxPackets + 1 refused");
        isoOwn(&a, iso, 0, RDCU_ISO_ASAP, 0);
        a.X.Length = 100;
        CHECK(isoRefused(&a) == RDCU_E_PARAM, "no packet refused");
        isoOwn(&a, iso, 4, 7, 0);
        CHECK(isoRefused(&a) == RDCU_E_PARAM, "a policy not listed refused");
        isoOwn(&a, iso, 4, RDCU_ISO_ASAP, 0);
        a.X.Packets = RDCU_NULL;
        CHECK(isoRefused(&a) == RDCU_E_PARAM, "no packet list refused");
        CHECK(FhMemLive == live && IsListEmpty(&iso->Host->Outstanding) &&
                  a.Calls == 0, "nothing kept, no callback");
        /* at the bound, accepted: kept at the gate, then ended alone by the
           one-transfer cancel */
        isoOwn(&a, iso, maxes[k], RDCU_ISO_ASAP, 0);
        CHECK(submit(&a) == RDCU_OK, "ASAP, MaxPackets accepted");
        isoOwn(&b, iso, maxes[k], RDCU_ISO_AT_FRAME, 5010);
        CHECK(submit(&b) == RDCU_OK, "at a frame, MaxPackets accepted");
        CHECK(RdcuXferCancelOne(isoH, &a.X) == RDCU_TRUE &&
                  RdcuXferCancelOne(isoH, &b.X) == RDCU_TRUE, "both ended alone");
        deferred();
        CHECK(a.Calls == 1 && a.Status == RDCU_E_CANCELLED && b.Calls == 1 &&
                  b.Status == RDCU_E_CANCELLED, "each called back once");
        CHECK(b.X.StartFrame == 5010, "a start no core placed given back");
        iso->Host->Gate = 0;
        CHECK(FhMemLive == live, "the nodes given back");
        XhciMemFree(iso);
        unrig();
        caseEnd();
    }

    caseStart("iso: the explicit start's window at the submit");
    rig();
    iso = isoPipe(62);
    isoH = (RDCU_PIPE *)(PVOID)iso->Host;
    iso->Host->Gate = 1;
    FakeFrame = 0xFFFFFF00UL;
    live = FhMemLive;
    reads = FakeFrameReads;
    isoOwn(&a, iso, 4, RDCU_ISO_AT_FRAME, FakeFrame + 896UL);
    CHECK(isoRefused(&a) == RDCU_E_FRAME, "896 frames ahead: RDCU_E_FRAME");
    isoOwn(&a, iso, 4, RDCU_ISO_AT_FRAME, FakeFrame - 1025UL);
    CHECK(isoRefused(&a) == RDCU_E_FRAME, "1,025 frames behind: RDCU_E_FRAME");
    CHECK(FhMemLive == live && a.Calls == 0 && FakeFrameReads == reads + 2,
          "nothing kept, the frame read for each");
    isoOwn(&a, iso, 4, RDCU_ISO_AT_FRAME, FakeFrame + 895UL);
    CHECK(submit(&a) == RDCU_OK, "895 ahead, across the wrap, accepted");
    isoOwn(&b, iso, 4, RDCU_ISO_AT_FRAME, FakeFrame - 1024UL);
    CHECK(submit(&b) == RDCU_OK, "1,024 behind accepted");
    reads = FakeFrameReads;
    {
        OWN c;

        isoOwn(&c, iso, 4, RDCU_ISO_ASAP, 0xDEADUL);
        CHECK(submit(&c) == RDCU_OK && FakeFrameReads == reads,
              "ASAP: no window, no frame read");
        CHECK(RdcuXferCancelOne(isoH, &c.X) == RDCU_TRUE, "ended");
        CHECK(RdcuXferCancelOne(isoH, &a.X) == RDCU_TRUE &&
                  RdcuXferCancelOne(isoH, &b.X) == RDCU_TRUE, "ended");
        deferred();
        CHECK(a.Calls == 1 && b.Calls == 1 && c.Calls == 1, "called back");
    }
    iso->Host->Gate = 0;
    XhciMemFree(iso);
    unrig();
    caseEnd();
}

/* ==== Record 0060, step 2c: the log's part through the table ========== */

static unsigned char LogImg[24576];

static RDCU_U32 logRd(RDCU_U32 at)
{
    if (at > sizeof(LogImg) - 4) {
        CHECK(0, "a word read inside the image");
        return 0xFFFFFFFFUL;
    }
    return (RDCU_U32)LogImg[at] | ((RDCU_U32)LogImg[at + 1] << 8) |
           ((RDCU_U32)LogImg[at + 2] << 16) | ((RDCU_U32)LogImg[at + 3] << 24);
}

/* Entry e's word w of the last answer. */
static RDCU_U32 logEn(RDCU_U32 e, RDCU_U32 w)
{
    if (e > 1 + XHCI_LOGX_ENTRIES) {
        CHECK(0, "an entry of the answer");
        return 0xFFFFFFFFUL;
    }
    return logRd(logRd(4 * RDCU_LOGH_ENTRIES_AT) +
                 e * RDCU_LOG_ENTRY_BYTES + 4 * w);
}

/* The entry of the last answer of kind k, or 0xFFFFFFFF. */
static RDCU_U32 logFind(RDCU_U32 k)
{
    RDCU_U32 e;
    RDCU_U32 n = logRd(4 * RDCU_LOGH_ENTRIES);

    /* an answer refused or garbled lists no entry this suite reads */
    if (logRd(0) != RDCU_LOG_MAGIC || n > 1 + XHCI_LOGX_ENTRIES) {
        return 0xFFFFFFFFUL;
    }
    for (e = 0; e < n; e++) {
        if (logEn(e, RDCU_LOGE_KIND) == k) {
            return e;
        }
    }
    return 0xFFFFFFFFUL;
}

static RDCU_STATUS logExport(RDCU_CTL *ctl, RDCU_U32 instance, RDCU_SIZE max,
                             RDCU_SIZE *bytes)
{
    RDCU_LOG_ASK ask;

    memset(&ask, 0, sizeof(ask));
    memset(LogImg, 0xEE, sizeof(LogImg));
    ask.Size = sizeof(ask);
    ask.Version = RDCU_LOG_ASK_VERSION;
    ask.Mode = RDCU_LOG_FROM_OLDEST;
    ask.CtlCount = 1;
    ask.Ctls = &ctl;
    ask.Instances = &instance;
    return RdcuLogExport(&ask, LogImg, max, bytes);
}

static void testLog(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_LOG log;
    RDCU_SIZE bytes;
    RDCU_U32 e;
    RDCU_U32 at;
    ULONG k;
    ULONG appends;

    caseStart("log: the table's part (record 0060, step 2c)");
    CHECK(RdcuCoreXhci.LogEntries == XHCI_LOGX_ENTRIES &&
              RdcuCoreXhci.LogEntries == 4, "four entries a controller");
    CHECK(RdcuCoreXhci.LogPart == xhciAdaptLogPart &&
              RdcuCoreXhci.LogClear == xhciAdaptLogClear,
          "the part and the clear named");
    IdX.Vendor = 0x1912;
    IdX.Device = 0x0015;
    IdX.Revision = 0x03;
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    log = &obj->Core->Hc.Log;

    /* A controller made by its create, never started: the ladder at 0, the
       identity alone, the other three flagged OFF (record 0060, 5.5). */
    CHECK(logExport(ctl, 7, sizeof(LogImg), &bytes) == RDCU_OK,
          "an ask naming the controller answered");
    CHECK(logRd(0) == RDCU_LOG_MAGIC && bytes == logRd(4 * RDCU_LOGH_TOTAL_BYTES),
          "the image's header");
    CHECK((logRd(4 * RDCU_LOGH_FLAGS) & RDCU_LOGF_NO_TEXT_RING) != 0,
          "no text ring in this image");
    CHECK(logRd(4 * RDCU_LOGH_ENTRIES) == 1 + XHCI_LOGX_ENTRIES,
          "the counts and the controller's four entries");
    e = logFind(RDCU_LOG_KIND_CTL_IDENT);
    CHECK(e == 1, "the identity first after the counts");
    CHECK(logEn(e, RDCU_LOGE_INSTANCE) == 7 && logEn(e, RDCU_LOGE_BYTES) == 36,
          "the host's index, nine words");
    at = logEn(e, RDCU_LOGE_OFFSET);
    CHECK(logRd(at) == RDCU_LOG_CORE_XHCI && logRd(at + 4) == RDCU_LOG_IDENT_NONE,
          "xHCI98's core, no location");
    CHECK(logRd(at + 8) == 0x00151912UL &&
              logRd(at + 12) == ((RDCU_PCI_CLASS_XHCI << 8) | 0x03UL),
          "vendor, device, revision and class the create kept");
    CHECK(logRd(at + 16) == 0 && logRd(at + 20) == 0, "not started, not failed");
    CHECK(logEn(2, RDCU_LOGE_KIND) == RDCU_LOG_KIND_XHCI_LOG_STATE &&
              logEn(3, RDCU_LOGE_KIND) == RDCU_LOG_KIND_XHCI_COUNTERS &&
              logEn(4, RDCU_LOGE_KIND) == RDCU_LOG_KIND_XHCI_NOTES,
          "the log state, the counters and the notes in order");
    for (k = 2; k <= 4; k++) {
        CHECK((logEn(k, RDCU_LOGE_FLAGS) & RDCU_LOGS_OFF) != 0 &&
                  logEn(k, RDCU_LOGE_BYTES) == 0, "OFF at level 0");
    }

    /* The ring's level: the notes served, whole records, from the core's
       own ring in the state this object holds. */
    (VOID)XhciLogApplySwitches(log, XHCI_LOG_VERBOSITY_RING, 0);
    for (k = 0; k < 3; k++) {
        XhciLogAppend(log, "step2c.note", k, 1);
    }
    appends = log->Appends;
    CHECK(logExport(ctl, 7, sizeof(LogImg), &bytes) == RDCU_OK, "answered");
    e = logFind(RDCU_LOG_KIND_XHCI_NOTES);
    CHECK(e != 0xFFFFFFFFUL && logEn(e, RDCU_LOGE_UNITS) == 3 &&
              logEn(e, RDCU_LOGE_BYTES) == log->Used &&
              logEn(e, RDCU_LOGE_FLAGS) == 0,
          "the three notes served");
    CHECK(logEn(e, RDCU_LOGE_INSTANCE) == 7 &&
              logEn(e, RDCU_LOGE_NEXT) == appends, "its cursor's next");
    at = logEn(e, RDCU_LOGE_OFFSET);
    CHECK(memcmp(&LogImg[at], &log->Ring[0], log->Used) == 0,
          "the ring's bytes, oldest first");
    e = logFind(RDCU_LOG_KIND_XHCI_COUNTERS);
    CHECK(e != 0xFFFFFFFFUL &&
              logEn(e, RDCU_LOGE_BYTES) == sizeof(obj->Core->Counters),
          "the counters served at the ring's level");

    /* The header-only answer: the part is asked with no room and answers
       what it needs. */
    {
        RDCU_U32 needed = logRd(4 * RDCU_LOGH_NEEDED_BYTES);

        CHECK(logExport(ctl, 7, 64, &bytes) == RDCU_OK && bytes == 64,
              "the header alone");
        CHECK((logRd(4 * RDCU_LOGH_FLAGS) & RDCU_LOGF_HEADER_ONLY) != 0 &&
                  logRd(4 * RDCU_LOGH_NEEDED_BYTES) == needed,
              "the whole answer's size told");
    }

    /* The clear through the table: the notes gone, the clear counted, the
       counters kept. */
    CHECK(RdcuLogClear(&ctl, 1, RDCU_LOG_CLEAR_NOTES) == RDCU_OK,
          "the notes cleared");
    CHECK(log->Used == 0 && obj->Core->Logx.Clears == 1 &&
              obj->Core->Logx.ClearLive != 0 &&
              obj->Core->Logx.ClearAt == appends,
          "drained in the core's state, the clear live at Appends");
    CHECK(logExport(ctl, 7, sizeof(LogImg), &bytes) == RDCU_OK, "answered");
    e = logFind(RDCU_LOG_KIND_XHCI_NOTES);
    CHECK(e != 0xFFFFFFFFUL && logEn(e, RDCU_LOGE_UNITS) == 0 &&
              logEn(e, RDCU_LOGE_BYTES) == 0, "no notes after the clear");
    e = logFind(RDCU_LOG_KIND_XHCI_LOG_STATE);
    at = logEn(e, RDCU_LOGE_OFFSET);
    CHECK(logRd(at + 4 * 39) == 1 && logRd(at + 4 * 40) == appends,
          "Clears and ClearAt in the log state");
    RdcuCtlDestroy(ctl);
    CHECK(FhMemLive == 0, "all given back");
    caseEnd();

    caseStart("log: a started controller's identity");
    IdX.Vendor = 0x8086;
    IdX.Device = 0x1E31;
    ctl = powerStart(RDCU_IRQ_LINE);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    CHECK(logExport(ctl, 0, sizeof(LogImg), &bytes) == RDCU_OK, "answered");
    at = logEn(logFind(RDCU_LOG_KIND_CTL_IDENT), RDCU_LOGE_OFFSET);
    CHECK(logRd(at + 8) == 0x1E318086UL, "the identity of this create");
    CHECK(logRd(at + 16) == 1 && logRd(at + 20) == 0,
          "started, read from the extension's flag");
    CHECK(logRd(at + 24) == obj->Core->Hc.Log.Verbosity,
          "the level the start applied");
    obj->Core->Hc.ControllerFailed = 1;
    CHECK(logExport(ctl, 0, sizeof(LogImg), &bytes) == RDCU_OK, "answered");
    CHECK(logRd(at + 20) == 1, "failed, read from the extension");
    obj->Core->Hc.ControllerFailed = 0;
    HostA.Cancel = RDCU_CANCEL_NONE;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    CHECK(logExport(ctl, 0, sizeof(LogImg), &bytes) == RDCU_OK,
          "a stopped controller named");
    at = logEn(logFind(RDCU_LOG_KIND_CTL_IDENT), RDCU_LOGE_OFFSET);
    CHECK(logRd(at + 16) == 0, "not started after the stop");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    CHECK(FhMemLive == 0, "all given back");
    caseEnd();
}


/* Firmware record transfer through two distinct cores, on xadapt_life.c's
 * persistent legacy capability (design record 0073, section 7). */
#include "usblogx.h"
static char AdaptLogRing[4096], AdaptLogText[4096];
static void adaptLogSetup(void)
{
    RdcuLogxForget();
    CHECK(RdcuLogSetup(AdaptLogRing, sizeof(AdaptLogRing)) == RDCU_OK, "text ring ready");
}
static int adaptLogged(const char *line)
{
    RDCU_SIZE n = RdcuLogRead(AdaptLogText, sizeof(AdaptLogText) - 1, 0);
    AdaptLogText[n] = 0;
    return strstr(AdaptLogText, line) != NULL;
}
/* Record 0121, section 8: each setting 0 off, 1 on for the listed
 * controllers (1912:0014, 1912:0015) only, 2 on every controller; absent,
 * invalid, above 2 or not supplied by an older table reads as 1. Judged
 * against the identity the controller was created with. */
#define PDS_UNLISTED_V 0x1B21
#define PDS_UNLISTED_D 0x1142
#define PDS_UL PDS_UNLISTED_V, PDS_UNLISTED_D
#define PDS_ALIGN_ABOVE "xhci: RdcUsbXhciPacketAlign above 2, read as 1: 0x"
#define PDS_READBACK_ABOVE \
    "xhci: RdcUsbXhciDoorbellReadback above 2, read as 1: 0x"
/* How many times `line` is in the text ring. */
static int adaptLoggedTimes(const char *line)
{
    RDCU_SIZE n = RdcuLogRead(AdaptLogText, sizeof(AdaptLogText) - 1, 0);
    const char *at = AdaptLogText;
    int times = 0;

    AdaptLogText[n] = 0;
    while ((at = strstr(at, line)) != NULL) {
        times++;
        at += strlen(line);
    }
    return times;
}
typedef struct PdsCase {
    const char *Name;
    RDCU_U32 Vendor;
    RDCU_U32 Device;
    RDCU_U32 Count;
    RDCU_U32 Version;
    RDCU_U32 PacketState;
    RDCU_U32 PacketValue;
    RDCU_U32 ReadbackState;
    RDCU_U32 ReadbackValue;
    ULONG PacketAlign;
    ULONG DoorbellReadback;
} PDS_CASE;
static RDCU_SETTING PdsOld[10];
static RDCU_SETTING PdsShort[11];

/* One start of `ctl` with the case's settings, its outcome checked, then
 * stopped and released. The start's own Id names the opposite kind of
 * controller, so only the created identity can be what is judged. */
static void pdsStart(RDCU_CTL *ctl, const PDS_CASE *c)
{
    PXHCI_EXTENSION ext = &RdcuXhciCore(ctl)->Hc;
    int full = c->Count == 12 && c->Version == 6;
    int alignAbove = full && c->PacketState == RDCU_SET_FOUND &&
                     c->PacketValue > 2;
    int readbackAbove = full && c->ReadbackState == RDCU_SET_FOUND &&
                        c->ReadbackValue > 2;
    char line[96];
    int listed = c->Vendor == 0x1912 &&
                 (c->Device == 0x0014 || c->Device == 0x0015);

    lifeStartInit(RDCU_IRQ_LINE);
    LStart.Id.Vendor = listed ? PDS_UNLISTED_V : 0x1912;
    LStart.Id.Device = listed ? PDS_UNLISTED_D : 0x0014;
    adaptLogSetup();
    LSettings[RDCU_SET_XHCI_PACKET_ALIGN].State = c->PacketState;
    LSettings[RDCU_SET_XHCI_PACKET_ALIGN].Value = c->PacketValue;
    LSettings[RDCU_SET_XHCI_DOORBELL_READBACK].State = c->ReadbackState;
    LSettings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = c->ReadbackValue;
    LStart.SettingsVersion = c->Version;
    LStart.SettingCount = c->Count;
    if (c->Count == 10) {
        memcpy(PdsOld, LSettings, sizeof(PdsOld));
        LStart.Settings = PdsOld;
    }
    if (c->Count == 11) {
        memcpy(PdsShort, LSettings, sizeof(PdsShort));
        LStart.Settings = PdsShort;
    }
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK,
          "start with current or older settings table");
    if (ext->PacketAlign != c->PacketAlign ||
        ext->DoorbellReadback != c->DoorbellReadback) {
        printf("  settings case: %s\n", c->Name);
    }
    CHECK(ext->PacketAlign == c->PacketAlign, "packet align latched");
    CHECK(ext->DoorbellReadback == c->DoorbellReadback,
          "doorbell readback latched");
    CHECK(adaptLogged("xhci: packet align off\n") == !c->PacketAlign,
          "packet align off logged");
    CHECK(adaptLogged("xhci: doorbell readback off\n") ==
              !c->DoorbellReadback,
          "doorbell readback off logged");
    /* record 0121, section 8: a found value above 2, once a start, named */
    CHECK(adaptLoggedTimes(PDS_ALIGN_ABOVE) == alignAbove,
          "packet align above 2 logged once");
    CHECK(adaptLoggedTimes(PDS_READBACK_ABOVE) == readbackAbove,
          "doorbell readback above 2 logged once");
    sprintf(line, "%s%08lX\n", PDS_ALIGN_ABOVE, (unsigned long)c->PacketValue);
    CHECK(!alignAbove || adaptLogged(line),
          "packet align above 2 names the value");
    sprintf(line, "%s%08lX\n", PDS_READBACK_ABOVE,
            (unsigned long)c->ReadbackValue);
    CHECK(!readbackAbove || adaptLogged(line),
          "doorbell readback above 2 names the value");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "stopped");
    RdcuCtlRelease(ctl);
    RdcuLogxForget();
}

static void testPacketAndDoorbellSettings(void)
{
    static const PDS_CASE cases[] = {
        {"absent on listed 0014", 0x1912, 0x0014, 12, 6,
         RDCU_SET_ABSENT, 0, RDCU_SET_ABSENT, 0, 1, 1},
        {"absent on listed 0015", 0x1912, 0x0015, 12, 6,
         RDCU_SET_ABSENT, 0, RDCU_SET_ABSENT, 0, 1, 1},
        {"absent off unlisted", PDS_UL, 12, 6,
         RDCU_SET_ABSENT, 0, RDCU_SET_ABSENT, 0, 0, 0},
        {"0 off listed", 0x1912, 0x0014, 12, 6,
         RDCU_SET_FOUND, 0, RDCU_SET_FOUND, 0, 0, 0},
        {"0 off unlisted", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 0, RDCU_SET_FOUND, 0, 0, 0},
        {"1 on listed 0014", 0x1912, 0x0014, 12, 6,
         RDCU_SET_FOUND, 1, RDCU_SET_FOUND, 1, 1, 1},
        {"1 on listed 0015", 0x1912, 0x0015, 12, 6,
         RDCU_SET_FOUND, 1, RDCU_SET_FOUND, 1, 1, 1},
        {"1 off unlisted", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 1, RDCU_SET_FOUND, 1, 0, 0},
        {"1 off listed device other vendor", 0x1033, 0x0014, 12, 6,
         RDCU_SET_FOUND, 1, RDCU_SET_FOUND, 1, 0, 0},
        {"1 off listed vendor other device", 0x1912, 0x0016, 12, 6,
         RDCU_SET_FOUND, 1, RDCU_SET_FOUND, 1, 0, 0},
        {"2 on unlisted", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 2, RDCU_SET_FOUND, 2, 1, 1},
        {"2 on listed", 0x1912, 0x0015, 12, 6,
         RDCU_SET_FOUND, 2, RDCU_SET_FOUND, 2, 1, 1},
        {"each its own, unlisted 0 and 2", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 0, RDCU_SET_FOUND, 2, 0, 1},
        {"each its own, unlisted 2 and 0", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 2, RDCU_SET_FOUND, 0, 1, 0},
        {"each its own, listed 1 and 0", 0x1912, 0x0014, 12, 6,
         RDCU_SET_FOUND, 1, RDCU_SET_FOUND, 0, 1, 0},
        {"each its own, listed 0 and 1", 0x1912, 0x0014, 12, 6,
         RDCU_SET_FOUND, 0, RDCU_SET_FOUND, 1, 0, 1},
        {"above 2 is the default on listed", 0x1912, 0x0014, 12, 6,
         RDCU_SET_FOUND, 3, RDCU_SET_FOUND, 0xFFFFFFFFUL, 1, 1},
        {"above 2 is the default on unlisted", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 3, RDCU_SET_FOUND, 0xFFFFFFFFUL, 0, 0},
        {"packet align alone above 2", 0x1912, 0x0015, 12, 6,
         RDCU_SET_FOUND, 5, RDCU_SET_FOUND, 0, 1, 0},
        {"doorbell readback alone above 2", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 2, RDCU_SET_FOUND, 0x10UL, 1, 0},
        {"invalid is the default on listed", 0x1912, 0x0015, 12, 6,
         RDCU_SET_INVALID, 0, RDCU_SET_INVALID, 0, 1, 1},
        {"invalid is the default on unlisted", PDS_UL, 12, 6,
         RDCU_SET_INVALID, 2, RDCU_SET_INVALID, 2, 0, 0},
        {"version 5 table is the default on listed", 0x1912, 0x0014, 10, 5,
         RDCU_SET_FOUND, 0, RDCU_SET_FOUND, 0, 1, 1},
        {"version 5 table is the default on unlisted", PDS_UL, 10, 5,
         RDCU_SET_FOUND, 2, RDCU_SET_FOUND, 2, 0, 0},
        {"eleven entries is the default", 0x1912, 0x0014, 11, 6,
         RDCU_SET_FOUND, 0, RDCU_SET_FOUND, 0, 1, 1},
        {"version 5 with twelve is the default", PDS_UL, 12, 5,
         RDCU_SET_FOUND, 2, RDCU_SET_FOUND, 2, 0, 0}
    };
    /* one unlisted controller started again and again: each start judges
       its own values, none kept from the start before */
    static const PDS_CASE again[] = {
        {"again: 2 on", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 2, RDCU_SET_FOUND, 2, 1, 1},
        {"again: absent off", PDS_UL, 12, 6,
         RDCU_SET_ABSENT, 0, RDCU_SET_ABSENT, 0, 0, 0},
        {"again: 2 and 0", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 2, RDCU_SET_FOUND, 0, 1, 0},
        {"again: 0 and 2", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 0, RDCU_SET_FOUND, 2, 0, 1},
        {"again: both above 2", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 3, RDCU_SET_FOUND, 4, 0, 0},
        {"again: both above 2 once more", PDS_UL, 12, 6,
         RDCU_SET_FOUND, 3, RDCU_SET_FOUND, 4, 0, 0}
    };
    RDCU_CTL *ctl;
    ULONG i;

    caseStart("record 0121: packet alignment and doorbell read-back settings");
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        IdX.Vendor = cases[i].Vendor;
        IdX.Device = cases[i].Device;
        ctl = create(&HostA);
        pdsStart(ctl, &cases[i]);
        RdcuCtlDestroy(ctl);
    }
    caseEnd();

    caseStart("record 0121: each start judges its settings afresh");
    IdX.Vendor = PDS_UNLISTED_V;
    IdX.Device = PDS_UNLISTED_D;
    ctl = create(&HostA);
    for (i = 0; i < sizeof(again) / sizeof(again[0]); i++) {
        pdsStart(ctl, &again[i]);
    }
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void r73Release(RDCU_CTL *ctl)
{
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) == RDCU_TRUE, "0073: stopped");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    HostA.Cancel = RDCU_CANCEL_NONE;
    LifeUsbCmd = 0;
    LifeUsbSts = XHCI_USBSTS_HCH;
}
static void testFirmwareRecord(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    RDCU_BIOS_RECORD rec, out, untouched;
    RDCU_U32 outcome;
    ULONG writes, resets;
    int mode, bad;

    for (mode = 0; mode < 6; mode++) {
        caseStart("0073: two owners and the record kept over restarts");
        LifeInitLegacy = LifeLegOffset;
        LifeLeg[0] = XHCI_USBLEGSUP_BIOS_OWNED | 1;
        LifeLeg[1] = (mode & 1) ? 0x2000 : 0;
        ctl = create(&HostA);
        lifeStartInit(RDCU_IRQ_NONE);
        LStart.PciCommand = 2;
        LStart.PciCommandValid = RDCU_TRUE;
        memset(&out, 0xA5, sizeof(out));
        untouched = out;
        CHECK(RdcuCtlBiosRecord(ctl, NULL) == RDCU_E_PARAM, "0073: no output refused");
        CHECK(RdcuCtlBiosRecord(ctl, &out) == RDCU_E_REFUSED &&
              memcmp(&out, &untouched, sizeof(out)) == 0, "0073: before start, output untouched");
        LStart.Size = RDCU_OFFSET(RDCU_START, Firmware);
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_PARAM &&
              LifeInits == 0 && LifeLegWrites == 0 && FhDmaLive == 0 &&
              !((PXHCI_ADAPT_CTL)(PVOID)ctl)->StartSeen,
              "0073: 0.24 start refused, no controller or allocation touched");
        LStart.Size = sizeof(LStart);
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "0073: first owner started");
        r73Release(ctl);
        CHECK(RdcuCtlBiosRecord(ctl, &rec) == RDCU_OK && rec.Owed == 1 &&
              rec.PciCmd == 2 && rec.CmdValid == 1 && rec.Offered == 0 && rec.Legsup == 0 &&
              rec.Version == RDCU_CONTRACT_VERSION && rec.Size == sizeof(rec) &&
              memcmp(&rec.Id, &IdX, sizeof(IdX)) == 0 &&
              rec.Reserved[0] == 0 && rec.Reserved[1] == 0 && rec.Reserved[2] == 0,
              "0073: first owner's record after stop and release");
        RdcuCtlDestroy(ctl);
        ctl = create(&HostA);
        obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
        lifeStartInit(RDCU_IRQ_NONE);
        LStart.PciCommand = 6;
        LStart.PciCommandValid = RDCU_TRUE;
        LStart.Firmware = mode == 0 ? NULL : &rec;
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "0073: second owner started");
        r73Release(ctl);
        if (mode == 3) {
            lifeStartInit(RDCU_IRQ_NONE);
            LStart.PciCommand = 0;
            CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "0073: restarted without record");
            r73Release(ctl);
        }
        /* The firmware's live choice changes after both take-overs. */
        if (mode >= 4) { LifeLeg[1] ^= 0x2000; }
        HostA.Pci[4] = 0;
        CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_OK &&
              outcome == (((mode & 1) ^ (mode >= 4)) ? RDCU_BIOS_NOTIFIED : RDCU_BIOS_SILENT),
              "0073: hand-back follows the latest live firmware enable");
        CHECK((HostA.Pci[4] & 6) == (mode == 0 ? 6 : 2), "0073: original Command restored");
        CHECK(!obj->BiosGiven && !obj->BiosOwed && RdcuCtlBiosRecord(ctl, &out) == RDCU_OK &&
              out.Owed == 0, "0073: hand-back clears both debts");
        RdcuCtlDestroy(ctl);
        caseEnd();
    }

    caseStart("0073: record's debt before a failed decode");
    adaptLogSetup();
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    memset(&rec, 0, sizeof(rec));
    rec.Size = sizeof(rec);
    rec.Id = IdX;
    rec.Owed = rec.CmdValid = 1;
    rec.PciCmd = 2;
    lifeStartInit(RDCU_IRQ_NONE);
    LStart.Firmware = &rec;
    FhDmaFailAt = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_NOMEM, "0073: decode not reached");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    writes = LifeLegWrites;
    resets = LifeCmdWrites;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED &&
          LifeLegWrites == writes && LifeCmdWrites == resets && HostA.Pci[4] == 0,
          "0073: undecoded debt refused, nothing written");
    CHECK(XaUndecodedNotes == 1 && adaptLogged("bios: owed to the firmware, the controller not decoded; not handed back"),
          "0073: undecoded refusal logged");
    CHECK(RdcuCtlBiosRecord(ctl, &out) == RDCU_OK && out.Owed == 1 && out.PciCmd == 2,
          "0073: failed start still owes the record's debt");
    lifeStartInit(RDCU_IRQ_NONE);
    LifeInitLegacy = LifeLegOffset;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "0073: later start decodes");
    r73Release(ctl);
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_SILENT &&
          !obj->BiosGiven && RdcuCtlBiosRecord(ctl, &out) == RDCU_OK && !out.Owed,
          "0073: later decoding permits hand-back and clears the given debt");
    RdcuCtlDestroy(ctl);
    RdcuLogxForget();
    caseEnd();

    for (bad = 0; bad < 13; bad++) {
        caseStart("0073: each malformed record field ignored");
        adaptLogSetup();
        ctl = create(&HostA);
        obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
        memset(&rec, 0, sizeof(rec));
        rec.Size = sizeof(rec);
        rec.Id = IdX;
        rec.Owed = rec.CmdValid = 1;
        rec.PciCmd = 2;
        switch (bad) {
        case 0: rec.Id.Vendor++; break;
        case 1: rec.Id.Device++; break;
        case 2: rec.Id.Class++; break;
        case 3: rec.Id.Revision++; break;
        case 4: rec.Size--; break;
        case 5: rec.Reserved[0] = 1; break;
        case 6: rec.Reserved[1] = 1; break;
        case 7: rec.Reserved[2] = 1; break;
        case 8: rec.Owed = 2; break;
        case 9: rec.Offered = 2; break;
        case 10: rec.CmdValid = 2; break;
        case 11: rec.Legsup = 1; break;
        default: rec.Id.Vendor++; break;
        }
        lifeStartInit(RDCU_IRQ_NONE);
        LStart.Firmware = &rec;
        if (bad == 12) { FhDmaFailAt = 1; }
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == (bad == 12 ? RDCU_E_NOMEM : RDCU_OK) && !obj->BiosTaken &&
              !obj->BiosGiven && !obj->BiosCmdGiven && obj->PciCommand == 0,
              "0073: malformed record ignored and ordinary start continued");
        CHECK(adaptLogged("bios: a firmware record malformed or for another kind of controller, ignored"),
              "0073: malformed record logged");
        if (bad == 12) {
            RdcuCtlClose(ctl);
            RdcuCtlRelease(ctl);
            RdcuCtlDestroy(ctl);
        } else { powerEnd(ctl); }
        RdcuLogxForget();
        caseEnd();
    }
    caseStart("0073: a zero-flags record excludes every later record");
    adaptLogSetup();
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    memset(&rec, 0, sizeof(rec));
    rec.Size = sizeof(rec) + 4;
    rec.Version = 0xFFFFFFFFUL;
    rec.Id = IdX;
    lifeStartInit(RDCU_IRQ_NONE);
    LStart.Firmware = &rec;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK && obj->BiosTaken && !obj->BiosCmdGiven,
          "0073: marker set for zero flags, future size and version accepted");
    r73Release(ctl);
    rec.Owed = rec.CmdValid = 1;
    rec.PciCmd = 2;
    lifeStartInit(RDCU_IRQ_NONE);
    LStart.Firmware = &rec;
    LStart.PciCommand = 6;
    LStart.PciCommandValid = RDCU_TRUE;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK && !obj->BiosGiven &&
          !obj->BiosCmdGiven && obj->PciCommand == 6,
          "0073: second record ignored after zero flags, host's Command used");
    CHECK(adaptLogged("bios: a second firmware record, ignored"), "0073: second record logged");
    r73Release(ctl);
    adaptLogSetup();
    lifeStartInit(RDCU_IRQ_NONE);
    LStart.Firmware = &rec;
    FhDmaFailAt = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_NOMEM &&
          adaptLogged("bios: a second firmware record, ignored"),
          "0073: second-record text retained even before decode fails");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    RdcuLogxForget();
    caseEnd();
}

/* Context: work, no lock held on entry. The public inputs resolve a
   contract handle before publishing the core state. */
static void testBotInputs(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    caseStart("0079: portable Bulk-Only inputs");
    ctl = create(&HostA);
    CHECK(ctl != RDCU_NULL, "controller created");
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    RdcuXhciBotValues(ctl, 1, 2, 0);
    RdcuXhciBotSleepClass(ctl, 2);
    CHECK(obj->Core->ResumeKeepOn == 1 && obj->Core->ResumeKeepBot == 2 &&
          obj->Core->BotSleepMask == 2, "resolved inputs reach the controller");
    CHECK(!FhCtlHeld(), "publication hold released");
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* Record 0076: real input entry, including rejection without mutation.
 * Context: test work entry, no contract lock held. */
static void testTickInput(void)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    RDCU_XHCI_TICK_STATE tick, saved;
    RDCU_CTL_HEAD other;
    RDCU_CORE wrong;
    RDCU_TOKEN word;
    ULONG gen;

    caseStart("0076: timer lifecycle input");
    ctl = create(&HostA);
    core = RdcuXhciCore(ctl);
    CHECK(RdcuXhciTickRead(ctl, &tick) == RDCU_OK &&
          !tick.WantUs && !tick.Enabled && !tick.Eligible && !tick.Stop,
          "0076: before start snapshot disabled and ineligible");
    saved = tick;
    memset(&wrong, 0, sizeof(wrong));
    other.Core = &wrong;
    CHECK(RdcuXhciTickRead(ctl, NULL) == RDCU_E_PARAM,
          "0076: snapshot null output refused");
    CHECK(RdcuXhciTickRead((RDCU_CTL *)&other, &tick) == RDCU_E_NOT_SUPPLIED &&
          memcmp(&tick, &saved, sizeof(tick)) == 0,
          "0076: wrong core leaves snapshot untouched");
    CHECK(RdcuXhciTickReport((RDCU_CTL *)&other, 0,
              RDCU_XHCI_TICK_BEGIN_HOLD, 0) == 0, "wrong report core");
    gen = RdcuXhciTickReport(ctl, 0, RDCU_XHCI_TICK_BEGIN_HOLD, 0);
    CHECK(gen != 0 && (core->Tick.Epoch & 1), "begin application");
    CHECK(RdcuXhciTickReport(ctl, gen, RDCU_XHCI_TICK_END_RELEASE, 0)
              == 0, "wrong report kind");
    CHECK(RdcuXhciTickReport(ctl, gen, RDCU_XHCI_TICK_END_HOLD, 0)
              == gen && core->Tick.Phase == XHCI_POLL_TMR_HELD,
          "completed hold even when actual resolution is zero");
    RdcuXhciTickStop((RDCU_CTL *)&other);
    RdcuXhciTickBar((RDCU_CTL *)&other);
    word = RdcuSvcCtlLock(&HostA);
    core->Counters.TmrSwitch = 1;
    core->PollValues.ActiveMs = 2;
    core->Poll.State = XHCI_POLL_S_PARKED;
    core->Poll.Role = XHCI_POLL_ROLE_SERVE;
    core->Hc.PollService = 1;
    core->Hc.EventDelivery = XHCI_POLL_DELIVERY_POLL;
    XhciTickActiveLocked(core, 1);
    RdcuSvcCtlUnlock(&HostA, word);
    CHECK(RdcuXhciTickRead(ctl, &tick) == RDCU_OK && tick.WantUs == 2000 &&
          tick.Enabled && tick.Eligible, "0076: coherent eligible request");
    gen = tick.Generation;
    RdcuXhciTickBar(ctl);
    CHECK(RdcuXhciTickRead(ctl, &tick) == RDCU_OK && tick.Bar &&
          !tick.WantUs && tick.Generation == gen + 1,
          "0076: early bar boundary");
    RdcuXhciTickBar(ctl);
    CHECK(RdcuXhciTickRead(ctl, &tick) == RDCU_OK &&
          tick.Generation == gen + 1,
          "0076: repeated host bars preserve the first boundary");
    RdcuXhciTickStop(ctl);
    CHECK(RdcuXhciTickRead(ctl, &tick) == RDCU_OK && tick.Stop && tick.Bar &&
          !tick.WantUs, "0076: early stop bars before controller stop");
    gen = tick.Generation;
    RdcuXhciTickStop(ctl);
    CHECK(RdcuXhciTickRead(ctl, &tick) == RDCU_OK && tick.Generation == gen,
          "0076: repeated stop is idempotent");
    core->Poll.State = XHCI_POLL_S_CLOSED;
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void testPollInput(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    RDCU_XHCI_POLL_INPUT in;
    XHCI_POLL_VALUES saved;
    RDCU_CTL_HEAD other;
    RDCU_CORE otherCore;
    ULONG i;
    RDCU_U32 *flag;

    caseStart("0076: poll input");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    CHECK(core->Poll.Role == XHCI_POLL_ROLE_NONE,
          "0076: create initializes poll owner");
    memset(&in, 0, sizeof(in));
    in.Mode = in.IdleMs = in.ActiveMs = in.Fine = 0xFFFFFFFFUL;
    CHECK(RdcuXhciPollInput(ctl, &in) == RDCU_OK,
          "0076: absent input accepted");
    CHECK(core->PollValues.ModeRead == XHCI_POLL_NOT_FOUND &&
          core->PollValues.IdleRead == XHCI_POLL_NOT_FOUND &&
          core->PollValues.ActiveRead == XHCI_POLL_NOT_FOUND &&
          core->PollValues.Mode == XHCI_POLL_MODE_AUTO &&
          core->PollValues.IdleMs == 50 && core->PollValues.ActiveMs == 1 &&
          core->Counters.TmrSwitchRead == XHCI_POLL_NOT_FOUND &&
          !core->Counters.TmrSwitch && core->Counters.TmrDesired == 10000,
          "0076: absent values ignored and defaults retained");
    in.ModeFound = in.IdleFound = in.ActiveFound = in.FineFound = 1;
    in.Mode = 4; in.EffectiveMode = 0;
    in.IdleMs = 9000; in.ActiveMs = 6000; in.Fine = 7;
    CHECK(RdcuXhciPollInput(ctl, &in) == RDCU_OK,
          "0076: raw settings accepted");
    CHECK(core->PollValues.ModeRead == 4 && core->PollValues.Mode == 0 &&
          core->PollValues.IdleRead == 9000 &&
          core->PollValues.IdleMs == 5000 &&
          core->PollValues.ActiveRead == 6000 &&
          core->PollValues.ActiveMs == 5000 &&
          core->Counters.TmrSwitchRead == 7 && core->Counters.TmrSwitch == 1 &&
          core->Counters.TmrDesired == 50000000,
          "0076: raw/effective split, caps and separate diagnostic units");
    saved = core->PollValues;
    CHECK(RdcuXhciPollInput(ctl, NULL) == RDCU_E_PARAM, "0076: null refused");
    memset(&otherCore, 0, sizeof(otherCore));
    other.Core = &otherCore;
    CHECK(RdcuXhciPollInput((RDCU_CTL *)&other, &in) == RDCU_E_NOT_SUPPLIED,
          "0076: another core refused");
    for (i = 0; i < 4; i++) {
        flag = i == 0 ? &in.ModeFound : i == 1 ? &in.IdleFound :
               i == 2 ? &in.ActiveFound : &in.FineFound;
        *flag = 2;
        CHECK(RdcuXhciPollInput(ctl, &in) == RDCU_E_PARAM,
              "0076: invalid found flag refused");
        *flag = 1;
    }
    in.EffectiveMode = 5;
    CHECK(RdcuXhciPollInput(ctl, &in) == RDCU_E_PARAM,
          "0076: unnormalized mode refused");
    CHECK(memcmp(&saved, &core->PollValues, sizeof(saved)) == 0 &&
          core->Counters.TmrSwitchRead == 7 &&
          core->Counters.TmrSwitch == 1 &&
          core->Counters.TmrDesired == 50000000,
          "0076: invalid input changes nothing");
    in.EffectiveMode = 2;
    core->Poll.State = XHCI_POLL_S_PARKED;
    CHECK(RdcuXhciPollInput(ctl, &in) == RDCU_E_BUSY,
          "0076: live poll owner refused");
    core->Poll.State = XHCI_POLL_S_CLOSED;
    obj->Started = 1;
    CHECK(RdcuXhciPollInput(ctl, &in) == RDCU_E_BUSY,
          "0076: live start refused");
    obj->Started = 0;
    CHECK(memcmp(&saved, &core->PollValues, sizeof(saved)) == 0 &&
          core->Counters.TmrSwitchRead == 7 &&
          core->Counters.TmrSwitch == 1 &&
          core->Counters.TmrDesired == 50000000,
          "0076: busy input changes nothing");
    core->Poll.Role = XHCI_POLL_ROLE_WATCH;
    CHECK(RdcuXhciPollInput(ctl, &in) == RDCU_OK,
          "0076: closed previous role permits new settings");
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* Context: host test thread, no locks. */
static void testScratchpadDma(void)
{
    /* HCSPARAMS2 hi:lo (xHCI 1.2 section 5.3.4), including 200 and 513. */
    static const RDCU_U32 caps[] = {
        0, (1UL << 21) | (2UL << 27), 2UL << 21,
        (6UL << 21) | (8UL << 27), (16UL << 21) | (1UL << 27)
    };
    static const ULONG pages[] = {36, 70, 100, 236, 551};
    static const char * const refused[] = {
        "short capability window",
        "HCSPARAMS2 reads all ones"
    };
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    ULONG i;
    RDCU_U32 base;
    RDCU_STATUS status;

    for (i = 0; i < sizeof(caps) / sizeof(caps[0]); i++) {
        caseStart("scratchpad demand sizes the common block");
        adaptLogSetup();
        ctl = create(&HostA);
        obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
        lifeStartInit(RDCU_IRQ_LINE);
        LRegs[XHCI_CAP_HCSPARAMS2 / 4] = caps[i];
        /* A 4 KiB-only base here would put the two-page array across
         * a 64 KiB boundary (xHCI 1.2 section 6). */
        if (i == 4) {
            FhDmaNext = 0x0010B000UL;
        }
        base = i == 4 ? 0x0010C000UL : FhDmaNext;
        if (i == 2) {
            FhDmaFailAt = 2;
        }
        if (i == 2) {
            /* design record 0122: with no scratch page no port would ever
             * be enumerated, so the start is refused */
            CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_NOMEM &&
                      LifeInits == 0 && FhDmaLive == 0 && obj->CommonBytes == 0,
                  "a refused scratch page refuses the start");
            RdcuCtlDestroy(ctl);
            caseEnd();
            continue;
        }
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
        CHECK(LifeInits == 1 && LifeInitRes.StartPA == base,
              "init receives the aligned controller block");
        if (i == 3) {
            CHECK(adaptLogged("xhci: scratchpad buffers 0x000000C8"),
                  "the adapter logs the count used for the request");
        }
        RdcuLogxForget();
        CHECK(obj->CommonBytes == pages[i] * 4096UL,
              "adapter requests the full controller block");
        CHECK(obj->Core->Hc.Layout.TotalBytes == pages[i] * XHCI_PAGE_SIZE,
              "the allocation bounds the first carve");
        CHECK(FhDmaNext == base + pages[i] * XHCI_PAGE_SIZE +
                           HCD_SCRATCH_BYTES,
              "only the demanded pages were allocated");
        CHECK(FhDmaLive == 2, "the common block and the scratch page");
        CHECK(RdcuCtlStop(ctl, RDCU_FALSE), "stop proven");
        RdcuCtlClose(ctl);
        RdcuCtlRelease(ctl);
        CHECK(FhDmaLive == 0 && obj->CommonBytes == 0,
              "release returns the actual extent and clears its ownership");
        RdcuCtlDestroy(ctl);
        caseEnd();
    }

    caseStart("misaligned two-page scratchpad array");
    adaptLogSetup();
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    LRegs[XHCI_CAP_HCSPARAMS2 / 4] = caps[4];
    /* The array starts at base + 0x24000, or 0x12F000 here. Its 513th
     * entry would cross the 64 KiB boundary at 0x130000. */
    FhDmaForceNext = 0x0010B000UL;
    status = RdcuCtlStart(ctl, &LStart, &LStarted);
    CHECK(status == RDCU_E_NOMEM, "misaligned controller block refused");
    CHECK(adaptLogged("misaligned controller DMA block"),
          "controller DMA alignment refusal logged");
    CHECK(FhDmaForceNext == 0 && FhDmaLive == 0,
          "misaligned grant obtained and freed before return");
    CHECK(LifeInits == 0, "controller init never sees the misaligned grant");
    RdcuLogxForget();
    if (status == RDCU_OK) {
        (void)RdcuCtlStop(ctl, RDCU_FALSE);
    }
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();

    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        caseStart("invalid scratchpad demand refuses before any allocation");
        adaptLogSetup();
        ctl = create(&HostA);
        lifeStartInit(RDCU_IRQ_LINE);
        if (i == 0) {
            LStart.Windows[0].Length = XHCI_CAP_HCSPARAMS2;
        } else {
            LRegs[XHCI_CAP_HCSPARAMS2 / 4] = 0xFFFFFFFFUL;
        }
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_FAILED,
              "short BAR or all ones refused");
        CHECK(adaptLogged(refused[i]), "start refusal cause logged");
        RdcuLogxForget();
        RdcuCtlClose(ctl);
        RdcuCtlRelease(ctl);
        CHECK(FhDmaLive == 0 && LifeInits == 0, "no DMA and no init");
        RdcuCtlDestroy(ctl);
        caseEnd();
    }
}

#define PSW_USB3 0xD8UL
#define PSW_USB2 0xD0UL

typedef struct _PSW_BINDING {
    RDCU_HOST *Host;
    RDCU_PSW_STATE State;
    ULONG RestoreCalls;
    ULONG RestoreAt;
    ULONG ReapplyAt;
    ULONG Writes;
    RDCU_STATUS RestoreError;
    ULONG GoneCalls;
    ULONG ShortApply;
} PSW_BINDING;

static ULONG pswWord(RDCU_HOST *host, ULONG offset)
{
    ULONG word;
    memcpy(&word, host->Pci + offset, sizeof(word));
    return word;
}

static void pswSeed(RDCU_HOST *host, ULONG offset, ULONG word)
{
    memcpy(host->Pci + offset, &word, sizeof(word));
}

static RDCU_STATUS pswRead(void *context, RDCU_U32 offset, RDCU_U32 *value,
                           RDCU_U32 *moved)
{
    PSW_BINDING *bind = context;
    return RdcuSvcPciRead(bind->Host, offset, value, 4, moved);
}

static RDCU_STATUS pswWrite(void *context, RDCU_U32 offset, RDCU_U32 value,
                            RDCU_U32 *moved)
{
    PSW_BINDING *bind = context;
    ULONG width = bind->ShortApply && bind->Writes == 0 ? 2UL : 4UL;
    bind->Writes++;
    return RdcuSvcPciWrite(bind->Host, offset, &value,
                           width, moved);
}

static RDCU_STATUS pswLifecycle(void *context, RDCU_U32 phase)
{
    PSW_BINDING *bind = context;
    RDCU_PSW_IO io;

    CHECK(bind != NULL, "public binder delivers the callback context");
    if (bind == NULL) {
        return RDCU_E_IO;
    }
    io.Context = bind;
    io.Read = pswRead;
    io.Write = pswWrite;
    io.HaltedOrFenced = RDCU_FALSE;
    if (phase == RDCU_XHCI_PSW_APPLY) {
        CHECK((LifeUsbSts & XHCI_USBSTS_HCH) != 0, "Apply sees a halted xHC");
        return RdcuPswApply(&io, &bind->State, NULL);
    }
    if (phase == RDCU_XHCI_PSW_REAPPLY) {
        bind->ReapplyAt = ++LifeSeq;
        return RdcuPswReapply(&io, &bind->State, NULL);
    }
    if (phase == RDCU_XHCI_PSW_GONE) {
        bind->GoneCalls++;
        memset(&bind->State, 0, sizeof(bind->State));
        return RDCU_E_GONE;
    }
    CHECK(phase == RDCU_XHCI_PSW_RESTORE, "known routing phase");
    bind->RestoreCalls++;
    bind->RestoreAt = ++LifeSeq;
    CHECK((LifeUsbSts & XHCI_USBSTS_HCH) != 0, "Restore follows halt proof");
    if (bind->RestoreError) {
        return bind->RestoreError;
    }
    io.HaltedOrFenced = RDCU_TRUE;
    return RdcuPswRestore(&io, &bind->State, NULL);
}

static void pswBind(RDCU_CTL *ctl, RDCU_HOST *host, PSW_BINDING *bind,
                    ULONG usb3, ULONG usb2)
{
    memset(bind, 0, sizeof(*bind));
    bind->Host = host;
    CHECK(RdcuXhciPswBind(ctl, pswLifecycle, bind) == RDCU_OK,
          "bind through the public entry before start");
    pswSeed(host, 0x00, 0x1E318086UL);
    pswSeed(host, 0x08, RDCU_PCI_CLASS_XHCI << 8);
    pswSeed(host, 0x2C, 0x12348086UL);
    pswSeed(host, 0xDC, 0x0000000FUL);
    pswSeed(host, 0xD4, 0x0000000FUL);
    pswSeed(host, PSW_USB3, usb3);
    pswSeed(host, PSW_USB2, usb2);
}

static void pswRelease(RDCU_CTL *ctl)
{
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
}

static ULONG PswEhciWrites;

/* Context: fake PCI service, serialized work. */
static void pswTraceEhci(RDCU_HOST *host, RDCU_U32 offset, RDCU_U32 length)
{
    (void)offset;
    (void)length;
    if (host == &HostB) {
        PswEhciWrites++;
    }
}

/* Context: serialized work in the public hook, no contract lock held. */
static RDCU_STATUS pswReplacement(void *context, RDCU_U32 phase)
{
    return pswLifecycle(context, phase);
}

/* Context: serialized host test, no contract lock held. */
static void testPublicPswBindGuards(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;

    caseStart("public routing binder: isolated guards");
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = RdcuXhciCore(ctl);
    {
        static int sentinel;
        CHECK(RdcuXhciPswBind(ctl, pswLifecycle, &sentinel) == RDCU_OK,
              "guard cases start from a sentinel binding");
#define PSW_GUARD_KEPT(name) \
        CHECK(core->PswHook == pswLifecycle && core->PswContext == &sentinel, \
              "public binder keeps the sentinel after " name)
        /* Real transitions can set several guards together. Set and clear one
         * flag at a time on a fresh controller to test each refusal on its own.
         */
        obj->Started = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_BUSY,
              "public binder refuses Started alone with BUSY");
        PSW_GUARD_KEPT("Started");
        obj->Started = 0;

        obj->Mapped = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_BUSY,
              "public binder refuses Mapped alone with BUSY");
        PSW_GUARD_KEPT("Mapped");
        obj->Mapped = 0;

        core->CommonBufferPinned = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_FAILED,
              "public binder refuses CommonBufferPinned alone with FAILED");
        PSW_GUARD_KEPT("CommonBufferPinned");
        core->CommonBufferPinned = 0;

        obj->HaltKept = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_FAILED,
              "public binder refuses HaltKept alone with FAILED");
        PSW_GUARD_KEPT("HaltKept");
        obj->HaltKept = 0;

        core->PswOwed = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_FAILED,
              "public binder refuses PswOwed alone with FAILED");
        PSW_GUARD_KEPT("PswOwed");
        core->PswOwed = 0;

        core->PswGone = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_REFUSED,
              "public binder refuses PswGone alone with REFUSED");
        PSW_GUARD_KEPT("PswGone");
        core->PswGone = 0;

        obj->Gone = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_REFUSED,
              "public binder refuses Gone alone with REFUSED");
        PSW_GUARD_KEPT("Gone");
        obj->Gone = 0;

        obj->BiosOwed = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_REFUSED,
              "public binder refuses BiosOwed alone with REFUSED");
        PSW_GUARD_KEPT("BiosOwed");
        obj->BiosOwed = 0;

        obj->BiosGiven = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_REFUSED,
              "public binder refuses BiosGiven alone with REFUSED");
        PSW_GUARD_KEPT("BiosGiven");
        obj->BiosGiven = 0;

        obj->StartUnreleased = 1;
        CHECK(RdcuXhciPswBind(ctl, pswReplacement, &ctl) == RDCU_E_BUSY,
              "public binder refuses StartUnreleased alone with BUSY");
        PSW_GUARD_KEPT("StartUnreleased");
        obj->StartUnreleased = 0;

        CHECK(RdcuXhciPswBind(ctl, NULL, NULL) == RDCU_OK, "guard cases unbind"); }
#undef PSW_GUARD_KEPT
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void testPublicPswBind(void)
{
    RDCU_CTL *ctl;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    RDCU_CTL_HEAD other;
    RDCU_CORE wrong;
    RDCU_U32 outcome;
    PSW_BINDING bind;
    PSW_BINDING second;
    ULONG calls;
    ULONG length;

    caseStart("public routing binder: release, retry and replacement");
    LifeInitLegacy = LifeLegOffset;
    ctl = create(&HostA);
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = RdcuXhciCore(ctl);
    memset(&other, 0, sizeof(other));
    memset(&wrong, 0, sizeof(wrong));
    wrong.Class = RDCU_PCI_CLASS_EHCI;
    other.Core = &wrong;
    CHECK(RdcuXhciPswBind(NULL, pswLifecycle, &bind) == RDCU_E_PARAM,
          "public binder rejects a null controller");
    CHECK(RdcuXhciPswBind((RDCU_CTL *)&other, pswLifecycle, &bind) == RDCU_E_PARAM,
          "public binder rejects an EHCI controller");
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    memset(&second, 0, sizeof(second));
    second.Host = &HostA;
    CHECK(bind.Writes == 0, "binding alone leaves PCI configuration alone");

    lifeStartInit(RDCU_IRQ_LINE);
    length = LStart.Windows[0].Length;
    LStart.Windows[0].Length = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_FAILED,
          "short window fails before mapping");
    CHECK(!obj->Mapped && !obj->Started && obj->StartUnreleased,
          "short-window failure leaves only StartUnreleased among BUSY guards");
    CHECK(RdcuXhciPswBind(ctl, NULL, NULL) == RDCU_E_BUSY,
          "public binder refuses StartUnreleased alone with BUSY");
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_BUSY &&
          outcome == RDCU_BIOS_REFUSED,
          "BIOS hand-back refuses an unreleased short-window start");
    pswRelease(ctl);
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_OK &&
          outcome == RDCU_BIOS_NOT_ACQUIRED,
          "BIOS hand-back after release reports nothing acquired");
    LStart.Windows[0].Length = length;

    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK &&
          bind.Writes == 2 && pswWord(&HostA, PSW_USB3) == 0x1FUL,
          "Apply routes through the original public binding");
    CHECK(RdcuXhciPswBind(ctl, pswReplacement, &second) == RDCU_E_BUSY,
          "public binder refuses a running controller with BUSY");
    bind.RestoreError = RDCU_E_IO;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    pswRelease(ctl);
    CHECK(RdcuXhciPswBind(ctl, pswReplacement, &second) == RDCU_E_FAILED,
          "public binder refuses rebind while restoration is owed");
    CHECK(RdcuXhciPswBind(ctl, NULL, NULL) == RDCU_E_FAILED,
          "public binder refuses unbind while restoration is owed");
    calls = bind.RestoreCalls;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_FAILED &&
          outcome == RDCU_BIOS_REFUSED && bind.RestoreCalls == calls + 1 &&
          second.RestoreCalls == 0,
          "failed hand-back still calls the original context");
    bind.RestoreError = RDCU_OK;
    LifeLegCtlOnes = 1;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_REFUSED &&
          outcome == RDCU_BIOS_REFUSED && bind.RestoreCalls == calls + 2 &&
          pswWord(&HostA, PSW_USB3) == 0x12UL,
          "hand-back restores routing before checking firmware");
    CHECK(RdcuXhciPswBind(ctl, pswReplacement, &second) == RDCU_E_REFUSED,
          "public binder refuses rebind while firmware hand-back is owed");
    CHECK(core->PswHook == pswLifecycle && core->PswContext == &bind,
          "refused firmware rebind preserves the original hook and context");
    LifeLegCtlOnes = 0;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_OK,
          "firmware hand-back retry succeeds");
    CHECK(RdcuXhciPswBind(ctl, pswReplacement, &second) == RDCU_OK,
          "rebind succeeds after release and hand-back");
    LifeInitLegacy = 0;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK &&
          second.Writes == 2, "next Apply uses the replacement context");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE), "replacement stops");
    CHECK(RdcuXhciPswBind(ctl, NULL, NULL) == RDCU_E_BUSY,
          "stop alone does not allow unbind before release");
    CHECK(core->PswHook == pswReplacement && core->PswContext == &second,
          "refused stop-only unbind preserves the replacement hook and context");
    pswRelease(ctl);
    CHECK(RdcuXhciPswBind(ctl, NULL, &second) == RDCU_OK,
          "null hook unbinds after stop and release");
    CHECK(core->PswHook == NULL && core->PswContext == NULL,
          "null-hook unbind clears the stored hook and context");
    calls = second.Writes;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK &&
          second.Writes == calls && pswWord(&HostA, PSW_USB3) == 0x12UL,
          "start after unbind leaves the helper inactive");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE), "unbound controller stops");
    pswRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();
}

static void testPswLifecycle(void)
{
    RDCU_CTL *ctl;
    RDCU_CTL *other;
    RDCU_U32 outcome;
    PSW_BINDING bind;
    PSW_BINDING second;
    ULONG writes;
    int steps;

    caseStart("private routing: restart, restore and BIOS hand-back");
    LifeInitLegacy = LifeLegOffset;
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    pswSeed(&HostB, 0x08, RDCU_PCI_CLASS_EHCI << 8);
    pswSeed(&HostB, PSW_USB3, 0xCAFEUL);
    pswSeed(&HostB, PSW_USB2, 0xBABEUL);
    PswEhciWrites = 0;
    FhPciWriteHook = pswTraceEhci;
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK &&
          pswWord(&HostA, PSW_USB3) == 0x1FUL &&
          pswWord(&HostA, PSW_USB2) == 0x2FUL, "start applies both routes");
    LifeUsbCmd = XHCI_USBCMD_RS;
    CHECK(RdcuCtlHalt(ctl) && bind.RestoreCalls == 0 &&
          pswWord(&HostA, PSW_USB3) == 0x1FUL,
          "halt alone leaves the routing in place");
    pswSeed(&HostA, PSW_USB3, 0x5FUL);
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) && bind.RestoreCalls == 1 &&
          pswWord(&HostA, PSW_USB3) == 0x52UL &&
          pswWord(&HostA, PSW_USB2) == 0x24UL,
          "stop restores nonzero baseline and preserves fresh unrelated bits");
    writes = bind.Writes;
    steps = HostA.StepCount;
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) && bind.RestoreCalls == 1 &&
          bind.Writes == writes && HostA.StepCount == steps && LifeStops == 1,
          "stop twice restores and hands connectors back once");
    pswRelease(ctl);
    outcome = 0xFFFFFFFFUL;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_OK &&
          bind.RestoreAt < LifeAtLegWrite, "restore precedes ownership hand-back");
    CHECK(PswEhciWrites == 0 && pswWord(&HostB, PSW_USB3) == 0xCAFEUL &&
          pswWord(&HostB, PSW_USB2) == 0xBABEUL, "EHCI function never written");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: failure, close and release");
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    lifeStartInit(RDCU_IRQ_LINE);
    HostA.StepAnswer[RDCU_STEP_BEFORE_RESET] = RDCU_E_REFUSED;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_REFUSED &&
          bind.Writes == 0 && LifeInits == 0,
          "host refusal before reset prevents routing");
    pswRelease(ctl);
    HostA.StepAnswer[RDCU_STEP_BEFORE_RESET] = RDCU_OK;
    bind.ShortApply = 1;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_IO &&
          LifeStops == 0 && pswWord(&HostA, PSW_USB3) == 0x12UL &&
          pswWord(&HostA, PSW_USB2) == 0x24UL,
          "Apply refusal rolls back and propagates its exact status");
    pswRelease(ctl);

    HostA.StepAnswer[RDCU_STEP_BEFORE_ENABLE] = RDCU_E_TIMEOUT;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_TIMEOUT &&
          pswWord(&HostA, PSW_USB3) == 0x12UL &&
          pswWord(&HostA, PSW_USB2) == 0x24UL,
          "later start refusal rolls back both routes and preserves the error");
    pswRelease(ctl);

    bind.RestoreError = RDCU_E_IO;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_FAILED &&
          RdcuXhciCore(ctl)->PswOwed, "failed rollback retains the obligation");
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_FAILED,
          "an earlier obligation blocks a fresh start");
    XhciCtlStartReset(RdcuXhciCore(ctl));
    CHECK(RdcuXhciCore(ctl)->PswSafe && RdcuXhciCore(ctl)->PswOwed &&
          RdcuXhciCore(ctl)->PswHook == pswLifecycle &&
          RdcuXhciCore(ctl)->PswContext == &bind,
          "start-value reset preserves binding, obligation and halt proof");
    bind.RestoreError = RDCU_OK;
    pswRelease(ctl);
    CHECK(pswWord(&HostA, PSW_USB3) == 0x12UL &&
          pswWord(&HostA, PSW_USB2) == 0x24UL,
          "close and release retry a failed start without stop");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: shutdown, release and no legacy capability");
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    LifeShutAttempted = 1;
    CHECK(RdcuCtlShutdown(ctl) && bind.RestoreCalls == 1 &&
          LifeQuirkShutdowns == 1 && !LifeQuirkPsw,
          "helper shutdown restores and disallows the zero-both quirk");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) && bind.RestoreCalls == 1,
          "stop after shutdown does not restore twice");
    pswRelease(ctl);

    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "fresh start");
    bind.RestoreError = RDCU_E_IO;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    pswRelease(ctl);
    outcome = 0xFFFFFFFFUL;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_FAILED &&
          outcome == RDCU_BIOS_REFUSED,
          "unresolved restore refuses hand-back without a legacy capability");
    bind.RestoreError = RDCU_E_PARAM;
    outcome = 0xFFFFFFFFUL;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_FAILED &&
          outcome == RDCU_BIOS_REFUSED,
          "BIOS hand-back answers FAILED for any other non-OK restore");
    bind.RestoreError = RDCU_E_TIMEOUT;
    outcome = 0xFFFFFFFFUL;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_FAILED &&
          outcome == RDCU_BIOS_REFUSED,
          "BIOS hand-back answers FAILED for a TIMEOUT restore");
    bind.RestoreError = RDCU_E_BUSY;
    outcome = 0xFFFFFFFFUL;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_FAILED &&
          outcome == RDCU_BIOS_REFUSED,
          "BIOS hand-back answers FAILED for a BUSY restore");
    bind.RestoreError = RDCU_OK;
    outcome = 0xFFFFFFFFUL;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_OK &&
          outcome == RDCU_BIOS_NO_CAPABILITY &&
          pswWord(&HostA, PSW_USB3) == 0x12UL, "BIOS entry retries restoration");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: disappearance during BIOS hand-back");
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    bind.RestoreError = RDCU_E_IO;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    pswRelease(ctl);
    bind.RestoreError = RDCU_E_GONE;
    outcome = 0xFFFFFFFFUL;
    CHECK(RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_REFUSED &&
          outcome == RDCU_BIOS_REFUSED,
          "BIOS hand-back answers REFUSED for a GONE restore");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: disappearance during restore");
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    LifeInitLegacy = LifeLegOffset;
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    HostA.PciFail = RDCU_E_GONE;
    writes = bind.Writes;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_BUSY,
          "mapped binding reports busy before gone");
    pswRelease(ctl);
    HostA.PciFail = RDCU_OK;
    outcome = 0xFFFFFFFFUL;
    CHECK(bind.Writes == writes && !bind.State.Pending &&
          RdcuCtlBiosReturn(ctl, &outcome) == RDCU_E_REFUSED &&
          outcome == RDCU_BIOS_REFUSED && LifeLegWrites == 0 &&
          RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_GONE,
          "proven loss prevents writes, firmware return and handle reuse");
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: resume and teardown");
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    pswSeed(&HostA, PSW_USB3, 0x50UL);
    pswSeed(&HostA, PSW_USB2, 0x60UL);
    CHECK(RdcuCtlResume(ctl) == RDCU_OK && bind.ReapplyAt < LifeAtResume &&
          pswWord(&HostA, PSW_USB3) == 0x5FUL &&
          pswWord(&HostA, PSW_USB2) == 0x6FUL, "route reapplied before resume");
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended again");
    pswSeed(&HostA, 0xDC, 0x3UL);
    CHECK(RdcuCtlResume(ctl) == RDCU_E_LOST && LifeResumes == 1 &&
          bind.RestoreCalls == 1 && pswWord(&HostA, PSW_USB3) == 0x52UL &&
          pswWord(&HostA, PSW_USB2) == 0x64UL,
          "failed reapply stops and restores the original baseline");
    pswRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: unproved resume teardown");
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "suspended");
    pswSeed(&HostA, 0xDC, 0x3UL);
    LifeStopProven = 0;
    LifeUsbSts = 0;
    CHECK(RdcuCtlResume(ctl) == RDCU_E_FAILED && LifeResumes == 0 &&
          bind.ReapplyAt == 0 && bind.RestoreCalls == 0 && LifeDmaNotStopped == 1,
          "unproved stop retains DMA and does not restore routing");
    steps = HostA.StepCount;
    RdcuXhciCore(ctl)->Hc.BusMasterCleared = 1;
    HostA.Pci[XHCI_PCI_COMMAND] = XHCI_PCI_COMMAND_BME;
    CHECK(RdcuCtlResume(ctl) == RDCU_E_FAILED && bind.RestoreCalls == 0 &&
          HostA.StepCount == steps && LifeResumes == 0,
          "resume retry stays in teardown and rejects stale fence proof");
    LifeStopProven = 1;
    CHECK(RdcuCtlResume(ctl) == RDCU_E_LOST && bind.RestoreCalls == 1 &&
          HostA.StepCount == steps && LifeResumes == 0,
          "a later resume retry restores without reapplying or handing back twice");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) && HostA.StepCount == steps,
          "host stop after failed resume is idempotent");
    pswRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: shutdown on a gone binding");
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "started");
    ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Gone = 1;
    CHECK(RdcuCtlShutdown(ctl) && bind.GoneCalls == 1 &&
          bind.RestoreCalls == 0 && LifeQuirkShutdowns == 0,
          "shutdown reports the gone routing cleanup");
    pswRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: skipped and absent binding");
    ctl = create(&HostA);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    pswSeed(&HostA, 0x2C, 0x90A8104DUL);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK &&
          RdcuCtlSuspend(ctl) == RDCU_OK && RdcuCtlResume(ctl) == RDCU_OK,
          "helper skip preserves ordinary operation");
    (void)RdcuCtlShutdown(ctl);
    CHECK(!LifeQuirkPsw && bind.Writes == 0, "a skipped helper owns shutdown");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    pswRelease(ctl);
    CHECK(RdcuXhciPswBind(ctl, NULL, &bind) == RDCU_OK,
          "unbind after release with no routing or firmware debt");
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "unbound start");
    (void)RdcuCtlShutdown(ctl);
    CHECK(LifeQuirkPsw == 1 && bind.Writes == 0,
          "no binding preserves the existing shutdown verdict");
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    pswRelease(ctl);
    RdcuCtlDestroy(ctl);
    caseEnd();

    caseStart("private routing: one baseline per controller");
    ctl = create(&HostA);
    other = create(&HostB);
    pswBind(ctl, &HostA, &bind, 0x12UL, 0x24UL);
    pswBind(other, &HostB, &second, 0x38UL, 0x41UL);
    lifeStartInit(RDCU_IRQ_LINE);
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK &&
          RdcuCtlStart(other, &LStart, &LStarted) == RDCU_OK,
          "both controllers start with independent snapshots");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE) && RdcuCtlStop(other, RDCU_FALSE) &&
          pswWord(&HostA, PSW_USB3) == 0x12UL &&
          pswWord(&HostA, PSW_USB2) == 0x24UL &&
          pswWord(&HostB, PSW_USB3) == 0x38UL &&
          pswWord(&HostB, PSW_USB2) == 0x41UL,
          "two routed controllers restore their own baselines");
    pswRelease(ctl);
    pswRelease(other);
    RdcuCtlDestroy(ctl);
    RdcuCtlDestroy(other);
    caseEnd();
}

/* Work context inside the fake stall service, no controller lock held. */
static void countHaltStalls(RDCU_U32 us, void *context)
{
    unsigned int *counts = (unsigned int *)context;

    if (us == 20) counts[0]++;
    else if (us == 100) counts[1]++;
    else counts[2]++;
}

/* Serialized reset-settle work with no controller lock. */
static VOID cancelledResetRead(PVOID context, PULONG cmd, PULONG sts)
{
    (void)context;
    *cmd = XHCI_USBCMD_HCRST;
    *sts = XHCI_USBSTS_CNR;
}

/* Serialized reset-settle work with no controller lock. */
static VOID cancelledResetSleep(PVOID context, ULONG ms)
{
    HcdSvcWaitMs((PXHCI_EXTENSION)context, ms);
}

/* Serialized work with no controller lock. Exercise the reset settling
 * loop and the delay service used by the port-power path. */
static void testCancelledNonHaltWaits(void)
{
    RDCU_CTL *ctl;
    RDCU_U32 start;
    XHCI_TOL_RESET_IO io;
    ULONG waited, cmd, sts, result;
    int sleeps;
    unsigned int counts[3] = {0, 0, 0};

    caseStart("non-halt waits with the host cancel word set");
    ctl = powerStart(RDCU_IRQ_LINE);
    io.Context = &RdcuXhciCore(ctl)->Hc;
    io.Read = cancelledResetRead;
    io.Sleep = cancelledResetSleep;
    HostA.Cancel = RDCU_CANCEL_STOPPING;
    sleeps = HostA.Sleeps;
    start = RdcuSvcClockMs();
    FhStallHook = countHaltStalls;
    FhStallHookContext = counts;
    result = XhciTolResetSettle(&io, XHCI_TOL_RESET_SETTLE_MS,
                               XHCI_TOL_RESET_STEP_MS, &waited, &cmd, &sts);
    CHECK(result != XHCI_TOL_SETTLE_DONE && cmd == XHCI_USBCMD_HCRST &&
          sts == XHCI_USBSTS_CNR && HostA.Sleeps > sleeps &&
          RdcuSvcClockMs() == start && !counts[0] && !counts[1] && !counts[2],
          "cancelled reset settle reads the busy registers without stalling");
    counts[0] = counts[1] = counts[2] = 0;
    sleeps = HostA.Sleeps;
    start = RdcuSvcClockMs();
    HcdSvcWaitMs((PXHCI_EXTENSION)io.Context, 5);
    CHECK(HostA.Sleeps == sleeps + 1 && RdcuSvcClockMs() == start &&
          !counts[0] && !counts[1] && !counts[2],
          "cancelled port delay returns without stalling");
    FhStallHook = NULL;
    FhStallHookContext = NULL;
    HostA.Cancel = RDCU_CANCEL_NONE;
    (void)RdcuCtlStop(ctl, RDCU_FALSE);
    powerEnd(ctl);
    caseEnd();
}

/* Serialized work with no controller lock, as for the real halt path. */
static void testCancelledStopWait(int halts, int portPass)
{
    extern ULONG LifeTimedStop, LifeHaltDelay, LifePortPassDelay, LifeStopHaltCleared;
    RDCU_CTL *ctl;
    PXHCI_EXTENSION ext;
    RDCU_BOOL proved;
    RDCU_U32 start;
    int sleeps;
    unsigned int counts[3] = {0, 0, 0};

    caseStart("stop with the host cancel word set");
    ctl = powerStart(RDCU_IRQ_LINE);
    ext = &RdcuXhciCore(ctl)->Hc;
    ext->Flags |= XHCI_EXT_FLAG_RUNNING;
    LifeHaltOnClear = 0;
    LifeTimedStop = 1;
    LifeHaltDelay = halts ? 12 : 0;
    LifePortPassDelay = portPass != 0;
    if (portPass) {
        ext->PortMap.PortCount = 1;
        ext->PortMap.Class[0] = XHCI_PORT_CLASS_USB2_ONLY;
    }
    LifeUsbCmd = XHCI_USBCMD_RS;
    LifeUsbSts = 0;
    HostA.Cancel = RDCU_CANCEL_STOPPING;
    sleeps = HostA.Sleeps;
    FhSetClock(100);
    start = RdcuSvcClockMs();
    FhStallHook = countHaltStalls;
    FhStallHookContext = counts;
    proved = RdcuCtlStop(ctl, RDCU_FALSE);
    FhStallHook = NULL;
    FhStallHookContext = NULL;
    CHECK(ext->TeardownCount == 1 && !(LifeUsbCmd & XHCI_USBCMD_RS),
          "cancelled stop quiesces the modeled controller through the real teardown");
    CHECK(LifeStopHaltCleared && ext->StopHaltWait == XHCI_STOP_HALT_NONE,
          "stop halt marker is clear when slot teardown runs");
    CHECK(counts[0] == 500 && counts[1] == (halts ? 100U : 300U) && !counts[2],
          "cancelled halt uses one hundred microsecond pieces after the short polls");
    if (portPass) {
        CHECK(proved && RdcuSvcClockMs() - start == 20 &&
              HostA.Sleeps - sleeps == 2 && counts[1] == 100 &&
              ext->PortsUnpoweredAtStop == 1 && !ext->PortTeardownFailures,
              "cancelled stop port pass adds one sleep and no stalls");
    } else if (halts) {
        CHECK(proved && LifeUsbSts == XHCI_USBSTS_HCH &&
              RdcuSvcClockMs() - start == 20 && HostA.Sleeps - sleeps == 1 &&
              !HostA.DmaKept,
              "cancelled halt sleep is made whole before the next successful poll");
    } else {
        CHECK(!proved && RdcuSvcClockMs() - start == 40 &&
              HostA.Sleeps - sleeps == 3 && HostA.DmaKept == 1,
              "cancelled halt spends the rounded forty milliseconds and keeps DMA");
    }
    LifeTimedStop = 0;
    LifePortPassDelay = 0;
    HostA.Cancel = RDCU_CANCEL_NONE;
    powerEnd(ctl);
    caseEnd();
}

/* Serialized work with no controller lock, using the WDM stop cancel rule. */
static void testWdmStopWait(RDCU_BOOL gone, int allOnes)
{
    extern ULONG LifeTimedStop, LifeHaltDelay, LifeStopHaltCleared;
    RDCU_CTL *ctl;
    PXHCI_EXTENSION ext;
    RDCU_U32 start;
    int sleeps;
    unsigned int counts[3] = {0, 0, 0};

    caseStart(!gone ? "WDM orderly stop halt" :
              allOnes ? "WDM surprise removal with lost decode" :
                        "WDM surprise removal with live decode");
    TestHostPart = 1;
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    LStart.Caps = RDCU_CAP_WORK_THREAD | RDCU_CAP_PASS_AT_ONCE;
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "WDM start succeeds");
    ext = &RdcuXhciCore(ctl)->Hc;
    ext->Flags |= XHCI_EXT_FLAG_RUNNING;
    LifeHaltOnClear = 0;
    LifeTimedStop = 1;
    LifeHaltDelay = 0;
    LifeUsbCmd = XHCI_USBCMD_RS;
    LifeUsbSts = 0;
    LifeAllOnes = allOnes;
    HostA.Cancel = gone ? RDCU_CANCEL_GONE : RDCU_CANCEL_STOPPING;
    HostA.StopWaits = RDCU_TRUE;
    start = RdcuSvcClockMs();
    sleeps = HostA.Sleeps;
    FhStallHook = countHaltStalls;
    FhStallHookContext = counts;
    (void)RdcuCtlStop(ctl, gone);
    CHECK(ext->TeardownCount == 1 && LifeStopHaltCleared &&
          ext->StopHaltWait == XHCI_STOP_HALT_NONE, "WDM stop clears the halt marker");
    if (!gone) {
        CHECK(RdcuSvcClockMs() - start == 40 &&
              HostA.Sleeps - sleeps == 3 && counts[0] == 500 &&
              counts[1] == 0 && counts[2] == 0 && !(LifeUsbCmd & XHCI_USBCMD_RS),
              "WDM orderly stop preserves the halt sleeps");
    } else if (allOnes) {
        CHECK(HostA.Sleeps == sleeps && !counts[0] && !counts[1] && !counts[2],
              "WDM stop on all ones skips the halt wait");
    } else {
        CHECK(HostA.Sleeps - sleeps == 3 && counts[0] == 500 &&
              counts[1] == 300 && counts[2] == 0 && !(LifeUsbCmd & XHCI_USBCMD_RS),
              "WDM surprise removal makes exactly three cancelled halt sleeps whole");
    }

    if (gone && !allOnes) {
        /* Re-arm only the register model to exercise the subsequent core call. */
        HostA.StopWaits = RDCU_FALSE;
        ext->HcInfoStatus = XHCI_HC_OK;
        ext->Flags |= XHCI_EXT_FLAG_RUNNING;
        LifeUsbCmd = XHCI_USBCMD_RS;
        LifeUsbSts = 0;
        sleeps = HostA.Sleeps;
        counts[0] = counts[1] = counts[2] = 0;
        XhciSuspendController(ext);
        CHECK(ext->SuspendCount == 1 && !(LifeUsbCmd & XHCI_USBCMD_RS) &&
              HostA.Sleeps - sleeps == 3 && counts[0] == 500 &&
              !counts[1] && !counts[2] && ext->StopHaltWait == XHCI_STOP_HALT_NONE,
              "WDM suspend under GONE adds no whole-sleep stalls");
    }
    FhStallHook = NULL;
    FhStallHookContext = NULL;
    HostA.StopWaits = RDCU_FALSE;
    LifeTimedStop = 0;
    LifeAllOnes = 0;
    powerEnd(ctl);
    caseEnd();
}

/* Serialized work with no controller lock. Exercise start failure and
 * the production suspend's halt call with the host cancel word set. */
static void testCancelledOtherHalt(int suspend)
{
    extern ULONG LifeTimedStop, LifeHaltDelay;
    RDCU_CTL *ctl;
    RDCU_U32 start;
    int sleeps;
    unsigned int counts[3] = {0, 0, 0};

    caseStart(suspend ? "suspend with a cancelled halt sleep" :
                        "start failure with a cancelled halt sleep");
    if (suspend) {
        ctl = powerStart(RDCU_IRQ_LINE);
    } else {
        ctl = create(&HostA);
        lifeStartInit(RDCU_IRQ_LINE);
        LifeInitAnswer = MP_STATUS_FAILURE;
    }
    LifeTimedStop = 1;
    LifeHaltDelay = 0;
    LifeHaltOnClear = 0;
    HostA.Cancel = RDCU_CANCEL_STOPPING;
    FhSetClock(100);
    start = RdcuSvcClockMs();
    sleeps = HostA.Sleeps;
    FhStallHook = countHaltStalls;
    FhStallHookContext = counts;
    if (suspend) {
        PXHCI_EXTENSION ext = &RdcuXhciCore(ctl)->Hc;
        ext->Flags |= XHCI_EXT_FLAG_RUNNING;
        LifeUsbCmd = XHCI_USBCMD_RS;
        LifeUsbSts = 0;
        CHECK(RdcuCtlSuspend(ctl) == RDCU_OK && LifeSuspends == 1 &&
              ext->SuspendCount == 1 && ext->SuspendFailures == 1 &&
              !(LifeUsbCmd & XHCI_USBCMD_RS),
              "cancelled suspend reaches the production quiesce");
    } else {
        PXHCI_EXTENSION ext = &RdcuXhciCore(ctl)->Hc;
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_E_FAILED &&
              LifeStops == 1 && ext->TeardownCount == 1 &&
              !(LifeUsbCmd & XHCI_USBCMD_RS) && !(LifeUsbSts & XHCI_USBSTS_HCH),
              "cancelled start failure reaches the production quiesce");
    }
    FhStallHook = NULL;
    FhStallHookContext = NULL;
    CHECK(counts[0] == 500 && !counts[1] && !counts[2] &&
          RdcuSvcClockMs() - start == 10 && HostA.Sleeps - sleeps == 3,
          "cancelled halt sleeps outside controller stop add no stalls");
    LifeTimedStop = 0;
    powerEnd(ctl);
    caseEnd();
}

/* Work context, with the controller lifecycle serialized. */
static void testDmaNeed(void)
{
    RDCU_CTL *ctl;
    RDCU_DMA_NEED worst, exact, after;
    RDCU_U32 next, first;

    caseStart("controller DMA sizing");
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    first = FhDmaNext = 0x80000000UL - RDCU_PAGE_SIZE;
    CHECK(RdcuCtlDmaNeed(ctl, &worst) == RDCU_OK && !worst.Exact &&
          worst.Base >= XHCI_MAX_SCRATCHPAD,
          "xHCI DMA sizing before mapping covers the maximum scratchpads");
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK,
          "controller with no scratchpads starts");
    next = FhDmaNext;
    CHECK(RdcuCtlDmaNeed(ctl, &exact) == RDCU_OK && exact.Exact &&
          exact.Base < worst.Base && exact.PerDevice && exact.PerBulkPipe &&
          exact.PerIntPipe && exact.Margin && FhDmaNext == next,
          "xHCI DMA sizing after start reflects the mapped controller");
    CHECK(next - first <= exact.Base * RDCU_PAGE_SIZE,
          "xHCI DMA Base covers a start across a physical boundary");
    LRegs[XHCI_CAP_HCSPARAMS2 / 4] = 0xFFFFFFFFUL;
    CHECK(RdcuCtlDmaNeed(ctl, &after) == RDCU_E_GONE,
          "xHCI DMA sizing rejects an all-ones capability read");
    LRegs[XHCI_CAP_HCSPARAMS2 / 4] = 0;
    CHECK(RdcuCtlSuspend(ctl) == RDCU_OK, "DMA sizing controller enters retained sleep");
    LRegs[XHCI_CAP_HCSPARAMS2 / 4] = 0xFFFFFFFFUL;
    CHECK(RdcuCtlDmaNeed(ctl, &after) == RDCU_OK && after.Exact && after.Base == exact.Base,
          "xHCI DMA sizing skips MMIO during retained sleep");
    LRegs[XHCI_CAP_HCSPARAMS2 / 4] = 0;
    CHECK(RdcuCtlResume(ctl) == RDCU_OK, "DMA sizing controller resumes");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE), "DMA sizing controller stops");
    LRegs[XHCI_CAP_HCSPARAMS2 / 4] = 0xFFFFFFFFUL;
    CHECK(RdcuCtlDmaNeed(ctl, &after) == RDCU_OK && !after.Exact && after.Base == worst.Base,
          "xHCI DMA sizing skips MMIO after stop");
    LRegs[XHCI_CAP_HCSPARAMS2 / 4] = 0;
    (void)RdcuCtlStop(ctl, RDCU_TRUE);
    CHECK(RdcuCtlDmaNeed(ctl, &after) == RDCU_E_GONE,
          "xHCI DMA sizing refuses a gone controller");
    powerEnd(ctl);
    caseEnd();
}

/* Host-test control, serialized and unlocked. */
/* Design record 0122: every allocation of the start failed in turn: refused
   with nothing kept, or started with its scratch page; and a submit on an idle
   pipe takes no memory. */
static void testAllocSweep(void)
{
    RDCU_CTL *ctl;
    RDCU_STATUS status;
    OWN a, b;
    int kind, n, left;

    for (kind = 0; kind < 2; kind++) {
        for (n = 1; n <= 64; n++) {
            caseStart("each allocation of the start failing");
            adaptLogSetup();
            ctl = create(&HostA);
            lifeStartInit(RDCU_IRQ_LINE);
            if (kind) {
                FhDmaFailAt = n;
            } else {
                FhMemFailAt = n;
            }
            status = RdcuCtlStart(ctl, &LStart, &LStarted);
            left = kind ? FhDmaFailAt : FhMemFailAt;
            FhDmaFailAt = FhMemFailAt = 0;
            if (status == RDCU_OK) {
                CHECK(((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core->ScratchVa != NULL,
                      "a started controller can enumerate");
                CHECK(RdcuCtlStop(ctl, RDCU_FALSE), "stop proven");
                RdcuCtlClose(ctl);
                RdcuCtlRelease(ctl);
            } else {
                CHECK(left == 0, "refused only for the failed allocation");
                CHECK(FhDmaLive == 0, "no page kept");
            }
            RdcuCtlDestroy(ctl);
            RdcuLogxForget();
            CHECK(FhMemLive == 0 && FhDmaLive == 0, "all given back");
            caseEnd();
            if (left != 0) {
                break;
            }
        }
        CHECK(n <= 64 && (!kind || n > 1), "the start's allocations were reached");
    }

    caseStart("a submit on an idle pipe takes no memory");
    rig();
    ownInit(&a, BulkH, 512);
    ownInit(&b, BulkH, 512);
    FhMemFailAt = 1;
    CHECK(submit(&a) == RDCU_OK, "the pipe's own node");
    CHECK(submit(&b) == RDCU_E_NOMEM, "a second at once needs one of the heap");
    CHECK(submit(&b) == RDCU_OK, "and takes it once there is memory");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(a.Calls == 1 && b.Calls == 1, "both completed");
    ownInit(&a, BulkH, 512);
    FhMemFailAt = 1;
    CHECK(submit(&a) == RDCU_OK, "the pipe's own node again");
    FhMemFailAt = 0;
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    unrig();
    caseEnd();
}

int main(void)
{
    testDmaNeed();
    testTickInput();
    testPollInput();

    testFirmwareRecord();
    testCreate();
    testBotInputs();
    testAtOnce();
    testCancelledKeptEnd(0);
    testCancelledKeptEnd(1);
    testDeferredDuringSubmit();
    testEndedDuringSubmit();
    testRefusedPassDuringSubmit();
    testSerializedDeferred();
    testSerializedWorkDrain();
    testSerializedStageCopy(0);
    testSerializedStageCopy(1);
    testSerializedStageCancel();
    testOffDelay();
    testOffFrozenClock();
    testBusyPassDuringSubmit();
    testCancelDuringTell(0);
    testCancelDuringTell(1);
    testRace();
    testHeads();
    testWay1();
    testRefused();
    testTransfers();
    testCancel();
    testDrainBounds();
    testPart();
    testGate();
    testHalt();
    testAttemptReset();
    testBmeGrant();
    testBmeResume();
    testRootPortsStart();
    testMsbvGoneTicketPoll();
    testZeroWithdrawalTicket();
    testStageLife();
    testScratchpadDma();
    testLife();
    testExtendedTbcSetting();
    testPacketAndDoorbellSettings();
    testCancelledNonHaltWaits();
    testCancelledStopWait(0, 0);
    testCancelledStopWait(1, 0);
    testCancelledStopWait(1, 1);
    testWdmStopWait(RDCU_FALSE, 0);
    testWdmStopWait(RDCU_TRUE, 0);
    testWdmStopWait(RDCU_TRUE, 1);
    testCancelledOtherHalt(0);
    testCancelledOtherHalt(1);
    testPublicPswBindGuards();
    testPublicPswBind();
    testPswLifecycle();
    testLifeNames();
    testPower();
    testPowerNames();
    testConfigDmaClose(0);
    testConfigDmaClose(1);
    testLog();
    testIso();
    testIsoQueueSetting();
    testIsoFillRefusal();
    testAllocSweep();
    if (Fails != 0) {
        printf("test_xhci_adapt: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_adapt: all %lu checks passed\n", Checks);
    return 0;
}

/* Context: work; no lock held. This suite never restores a BOT medium. */
ULONG HcdCfgResumeReplay(PXHCI_CORE core, PHCD_USB_DEVICE dev, ULONG unique)
{
    (void)core; (void)dev; (void)unique;
    return 0;
}
/* Context: work; no lock held. No internal BOT timeout is driven here. */
VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext; (void)reason; (void)slot; (void)port; (void)extra;
}
