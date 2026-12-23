/*
 * test_ct_sleep.c - the shared layer's part of a controller's suspend
 * and resume with its devices kept, on the fake host of the contract
 * (src/common's contract build over the model core of ct_model.h): the
 * sleep marks (UsbCtlSleepMarks), the walks that pass a sleeping
 * controller and a sleeping hub over, the resume's detach and wake
 * (UsbCtlResumeDevices, UsbCtlWakeDevices), the failed sleep's stop
 * (UsbCtlSleepFailed) and the stop of a sleeping controller. These are
 * the interim seam's cases of test_sleep.c that test_ctlcommon.c,
 * test_ctdev.c and the cores' contract suites do not cover (design record
 * 0042, sections 3, 4 and 11; record 0056, section 13.4; release 2's
 * task 2.3-2; docs/testing/seam-cases-common.md). Which of these a core's
 * own suspend and resume entries call, and when, is the core's (UHCI and
 * OHCI call them; their suites read their entries).
 *
 * The test includes src/common/usbhub.c, as the seam's test_sleep.c did,
 * to read a hub's state; the rest of the shared layer is linked as it is.
 * Two controllers, each an EHCI by its type unless a case says: the first
 * with a high speed device on root port 1 and a hub on root port 2, the
 * second with a device on root port 1, each enumerated through the work
 * entry's pass. The host's upcall at a device's absence records whether
 * the device or its controller was still marked.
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

static const UCHAR CfgHub[] = {
    9, USB_DT_INTERFACE, 0, 0, 1, USB_CLASS_HUB, 0, 0, 0,
    7, USB_DT_ENDPOINT, 0x81, USB_EP_INTERRUPT, 1, 0, 12
};

static CM *A, *B;
static USB_HC *Ha, *Hb;
static USB_DEV *D1, *Hub, *Db;
static USB_PIPE Bulk, Bulk2;
static USB_XFER X1, X2, Xi;
static UCHAR Buf[2][256];
static ULONG Completed;
static int Absents, AbsentMarked;

static void Done(USB_XFER *x)
{
    (void)x;
    Completed++;
}

/* the host's upcall at a device's absence: its marks as the detach left
   them */
static void DevHook(RDCU_HOST *h, RDCU_DEV *dev, int step)
{
    USB_DEV *d = (USB_DEV *)(void *)dev;

    (void)h;
    if (step == FH_DEV_ABSENT) {
        Absents++;
        if (d->Sleeping || d->Hc->Sleeping) {
            AbsentMarked++;
        }
    }
}

/* every device in use on hc marked, and none of another controller: what
   the record's step 1 sets before the core is asked */
static int MarksSet(USB_HC *hc, USB_HC *other)
{
    int i;

    if (hc->Sleeping != USB_SLEEP_KEPT) {
        return 0;
    }
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        if (hc->Devs[i].InUse && hc->Devs[i].Sleeping != 1) {
            return 0;
        }
        if (other != NULL && other->Devs[i].InUse && other->Devs[i].Sleeping != 0) {
            return 0;
        }
    }
    return 1;
}

static int MarksClear(USB_HC *hc)
{
    int i;

    if (hc->Sleeping != 0) {
        return 0;
    }
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        if (hc->Devs[i].InUse && hc->Devs[i].Sleeping != 0) {
            return 0;
        }
    }
    return 1;
}

/* the two controllers, their devices enumerated; aType the first's type,
   aPorts its root ports */
static int Up(const char *name, UCHAR aType, int aPorts)
{
    Case = name;
    CmFresh();
    A = &Cm[0];
    B = &Cm[1];
    D1 = Hub = Db = NULL;
    memset(&Bulk, 0, sizeof(Bulk));
    memset(&Bulk2, 0, sizeof(Bulk2));
    Completed = 0;
    Absents = AbsentMarked = 0;
    A->Host.DevHook = DevHook;
    B->Host.DevHook = DevHook;
    A->Ports = aPorts;
    A->HubRoot = 2;
    A->HubProto = 0;
    A->HubPorts = 1;
    CmHubCfgSet(CfgHub, sizeof(CfgHub));
    Ha = CmNew(0, aType);
    Hb = CmNew(1, HC_EHCI);
    if (Ha == NULL || Hb == NULL) {
        return 0;
    }
    CHECK(CmStartIt(A) == USB_OK && CmStartIt(B) == USB_OK, "both started");
    D1 = CmAttach(A, 1, USB_SPEED_HIGH);
    Hub = CmAttach(A, 2, USB_SPEED_HIGH);
    Db = CmAttach(B, 1, USB_SPEED_HIGH);
    CHECK(D1 != NULL && Hub != NULL && Hub->IsHub && Db != NULL, "a device and a hub on the first, a device on the second");
    if (D1 == NULL || Hub == NULL || Db == NULL) {
        return 0;
    }
    CHECK(CmOpen(&Bulk, D1, 2, 1, USB_EP_BULK, 512) == USB_OK, "a bulk pipe opened");
    return 1;
}

static void Marks(USB_HC *hc, UCHAR mark)
{
    OS_IRQL t;

    FhSetContext(FH_CTX_WORK);
    t = HsLock(hc);
    UsbCtlSleepMarks(hc, mark);
    HsUnlock(hc, t);
}

static void Down(void)
{
    FhSetContext(FH_CTX_WORK);
    if (Ha != NULL && Ha->Sleeping) {
        Marks(Ha, 0);
    }
    if (Ha != NULL && Ha->Running) {
        (void)UsbCtlStop(Ha, FALSE);
    }
    if (Bulk.Opened) UsbClosePipe(&Bulk);
    if (Bulk2.Opened) UsbClosePipe(&Bulk2);
    CmFinish(&Cm[0]);
    CmFinish(&Cm[1]);
    Ha = Hb = NULL;
    CHECK(FhMemLive == 0, "every block of plain memory given back");
    NoViolation();
}

/* (1) the marks, and the walks while it sleeps */
static void SleepKept(void)
{
    USB_PIPE iso;
    USB_ISO_PACKET pk[1];
    int pa, pb, ra, rb, ctl, i;

    if (!Up("the marks and the walks while it sleeps", HC_EHCI, 2)) {
        Down();
        return;
    }
    Marks(Ha, USB_SLEEP_KEPT);
    CHECK(MarksSet(Ha, Hb), "the marks set on it and each of its devices, no other");
    CHECK(D1->Sleeping && Hub->Sleeping && !Db->Sleeping, "the devices' marks");
    CHECK(D1->InUse && !D1->Gone && Hub->InUse && !Hub->Gone, "the devices kept");
    CHECK(Ha->Running && Ha->Sleeping == USB_SLEEP_KEPT && A->Stops == 0 && A->Releases == 0, "running and sleeping, no stop and no release");

    /* the deferred run passes it over and still takes its done list */
    pa = A->Polls;
    pb = B->Polls;
    CmPrep(&X1, &Bulk, Buf[0], Done);
    CHECK(UsbSubmit(&X1) == USB_OK && X1.Busy && CmInFlight(&X1), "a bulk transfer taken and given while it sleeps");
    CmEnd(&X1, USB_ERR_ABORTED, 0);
    CmDeferred(A);
    CmDeferred(B);
    CHECK(A->Polls == pa, "no poll of the sleeping controller");
    CHECK(B->Polls == pb + 1, "the other controller polled");
    CHECK(Completed == 1, "the done list taken while it sleeps");

    /* the interrupt entry with the window closed, as the core closes it
       at its suspend: FALSE, the controller not asked */
    {
        OS_IRQL t = HsLock(Ha);
        UsbIrqCloseWindow(Ha);
        HsUnlock(Ha, t);
    }
    A->IrqPending = 1;
    B->IrqPending = 1;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(!UsbInterruptController(Ha) && A->Ints == 0, "the sleeping controller not asked at interrupt");
    CHECK(UsbInterruptController(Hb) && B->Ints == 1, "the other controller asked");
    FhSetContext(FH_CTX_WORK);
    A->IrqPending = 0;
    /* the window reopened, as the core's resume reopens it */
    {
        OS_IRQL t = HsLock(Ha);
        Ha->IrqWindowClosed = 0;
        HsUnlock(Ha, t);
    }

    /* a work pass: no port of it read, no hub request */
    ((HUB *)Hub->Hub)->PollAll = 1;
    ra = A->PortReads;
    rb = B->PortReads;
    ctl = CmNSeen;
    CmWork(A);
    CmWork(B);
    CHECK(A->PortReads == ra, "no port of the sleeping controller read");
    CHECK(B->PortReads == rb + 2, "the other controller's ports read");
    for (i = ctl; i < CmNSeen; i++) {
        CHECK(CmSeenAt[i].Dev != Hub, "no control transfer to a sleeping hub");
    }
    FhSetContext(FH_CTX_WORK);
    ctl = CmNSeen;
    HubServiceAll(Ha);
    CHECK(CmNSeen == ctl, "HubServiceAll passes a sleeping hub over: no request");
    CHECK(((HUB *)Hub->Hub)->PollAll == 1, "the hub's due service left for the resume");
    CHECK(Db->InUse && !Db->Gone, "the other controller's device kept");

    /* an isochronous stream refused, a bulk transfer taken */
    memset(&iso, 0, sizeof(iso));
    iso.Dev = D1;
    iso.Type = USB_EP_ISOCH;
    iso.Endpoint = 4;
    iso.DirIn = 1;
    iso.MaxPacket = 192;
    iso.Opened = 1;
    memset(pk, 0, sizeof(pk));
    pk[0].Length = 192;
    memset(&Xi, 0, sizeof(Xi));
    Xi.Pipe = &iso;
    Xi.Buf = Buf[1];
    Xi.Length = 192;
    Xi.DirIn = 1;
    Xi.Iso = pk;
    Xi.IsoCount = 1;
    Xi.Complete = Done;
    CHECK(UsbSubmit(&Xi) == USB_ERR_BUSY && !Xi.Busy, "an isochronous submit refused USB_ERR_BUSY");
    CHECK(iso.Cur == NULL && iso.HeldHead == NULL, "the refused transfer not queued");
    CmPrep(&X2, &Bulk, Buf[0], Done);
    CHECK(UsbSubmit(&X2) == USB_OK && X2.Busy && CmInFlight(&X2), "a bulk submit taken");
    CmEnd(&X2, USB_ERR_ABORTED, 0);
    CmDeferred(A);
    CHECK(A->Releases == 0 && A->Stops == 0, "no release and no stop");
    Down();
}

/* a UHCI or OHCI controller's submit while it sleeps: held for the
   resume, never given to its halted schedule */
static void SleepHeld(UCHAR type)
{
    int submits;

    if (!Up(type == HC_UHCI ? "a UHCI's bulk submit while it sleeps" : "an OHCI's bulk submit while it sleeps", type, 2)) {
        Down();
        return;
    }
    Marks(Ha, USB_SLEEP_KEPT);
    submits = A->Submits;
    CmPrep(&X1, &Bulk, Buf[0], Done);
    CHECK(UsbSubmit(&X1) == USB_OK && X1.Busy, "taken");
    CHECK(!CmInFlight(&X1) && A->Submits == submits && Bulk.HeldHead == &X1, "held, not given to the core");
    Marks(Ha, 0);
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Ha);
    FhSetContext(FH_CTX_WORK);
    CHECK(CmInFlight(&X1) && Bulk.HeldHead == NULL && Bulk.Cur == &X1, "given to the core once the marks are cleared");
    CmEnd(&X1, USB_OK, 0);
    CmDeferred(A);
    CHECK(Completed == 1, "called back");
    Down();
}

/* (2) the resume of a suspend that kept the devices: the ports the core
   keeps, the others detached, the kept hub told to read every port, then
   the wake */
static void ResumeKept(void)
{
    USB_DEV *d3, *d4, *d5;
    HUB *h;
    int kicks, wakes, ctl, i, toHub;

    if (!Up("resume kept", HC_EHCI, 5)) {
        Down();
        return;
    }
    d3 = CmAttach(A, 3, USB_SPEED_HIGH);
    d4 = CmAttach(A, 4, USB_SPEED_HIGH);
    d5 = CmAttach(A, 5, USB_SPEED_HIGH);
    CHECK(d3 != NULL && d4 != NULL && d5 != NULL, "devices on root ports 3, 4 and 5");
    if (d3 == NULL || d4 == NULL || d5 == NULL) {
        Down();
        return;
    }
    h = (HUB *)Hub->Hub;
    Marks(Ha, USB_SLEEP_KEPT);
    h->PollAll = 0;
    Absents = AbsentMarked = 0;
    FhSetContext(FH_CTX_WORK);
    UsbCtlResumeDevices(Ha, 0x3);
    CHECK(D1->InUse && !D1->Gone && Ha->RootDev[1] == D1, "the device on a port the core keeps kept");
    CHECK(Hub->InUse && !Hub->Gone && Ha->RootDev[2] == Hub, "the hub kept");
    CHECK(!d3->InUse && !d4->InUse && !d5->InUse && Ha->RootDev[3] == NULL && Ha->RootDev[4] == NULL &&
              Ha->RootDev[5] == NULL, "the devices on the other ports detached");
    CHECK(Absents == 3, "each told absent");
    CHECK(h->PollAll == 1, "the kept hub told to read every port");
    CHECK(Ha->Sleeping == USB_SLEEP_KEPT && D1->Sleeping, "still marked until the wake");
    kicks = A->Host.Kicks;
    wakes = A->Host.Wakes;
    UsbCtlWakeDevices(Ha);
    CHECK(MarksClear(Ha), "every mark of the controller and its devices cleared");
    CHECK(A->Host.Kicks == kicks + 1 && A->Host.Wakes == wakes + 1, "the deferred run asked and the worker woken");
    CHECK(Db->InUse && !Db->Sleeping, "the other controller's device untouched");
    CHECK(Ha->Running && A->Releases == 0 && A->Stops == 0 && A->Starts == 1, "running, no release, stop or start");

    /* its next service reads its port though no change was reported and
       its 2 s are not up */
    h->Changed = 0;
    h->LastPoll = RdcuSvcClockMs();
    ctl = CmNSeen;
    HubServiceAll(Ha);
    toHub = 0;
    for (i = ctl; i < CmNSeen; i++) {
        if (CmSeenAt[i].Dev == Hub && CmSeenAt[i].Setup[0] == 0xA3 && CmSeenAt[i].Setup[1] == USB_REQ_GET_STATUS) {
            toHub++;
        }
    }
    CHECK(toHub >= 1, "the kept hub's port read at its next service");
    CHECK(h->PollAll == 0, "the poll of every port made");
    Down();
}

/* (3) and (4) a suspend or resume that fails: the stop of
   UsbCtlSleepFailed, each answer */
static void SleepFails(const char *name, int error)
{
    RDCU_STATUS st;
    int pb;

    if (!Up(name, HC_EHCI, 2)) {
        Down();
        return;
    }
    Marks(Ha, USB_SLEEP_KEPT);
    if (error == USB_ERR_DMAKEPT) {
        A->HaltUnseen = 1;
    }
    if (error == USB_ERR_NODEV) {
        OS_IRQL t = HsLock(Ha);
        Ha->Removed = 1;
        HsUnlock(Ha, t);
    }
    Absents = AbsentMarked = 0;
    pb = B->Polls;
    FhSetContext(FH_CTX_WORK);
    st = UsbCtlSleepFailed(Ha, error);
    if (error == USB_ERR_NODEV) {
        CHECK(st == RDCU_E_GONE && Ha->Removed && Ha->DmaKept, "gone: marked removed and kept");
    } else if (error == USB_ERR_LOST) {
        CHECK(st == RDCU_E_LOST && !Ha->Removed && !Ha->DmaKept, "the state lost, the halt proven");
    } else if (error == USB_ERR_DMAKEPT) {
        CHECK(st == RDCU_E_FAILED && !Ha->Removed && Ha->DmaKept, "failed: kept, not removed");
    } else {
        CHECK(st == RDCU_E_FAILED && !Ha->Removed && !Ha->DmaKept, "failed: neither removed nor kept");
    }
    CHECK(A->Stops == 1, "the core's stop once");
    CHECK(MarksClear(Ha), "the marks cleared");
    CHECK(!D1->InUse && !Hub->InUse && Ha->RootDev[1] == NULL && Ha->RootDev[2] == NULL, "every device detached");
    CHECK(Absents == 1 && AbsentMarked == 0, "the detach found no mark");
    CHECK(!Ha->Running && A->Releases == 0, "not running, not released");
    CHECK(Db->InUse && !Db->Gone && Hb->Running && B->Stops == 0 && B->Polls == pb, "the other controller untouched");
    if (Ha->DmaKept) {
        /* the kept controller freed by the test, as the host never does */
        if (Bulk.Opened) UsbClosePipe(&Bulk);
        UsbCtlClose(Ha);
        UsbCtlRelease(Ha);
        while (Ha->HubsSpent != NULL) {
            HUB *spent = Ha->HubsSpent;
            Ha->HubsSpent = spent->SpentNext;
            OsFree(spent);
        }
        UsbDmaRelease(Ha);
        UsbDmaDestroy(Ha);
        OsFree(Ha->Devs);
        OsFree(Ha);
        A->Hc = NULL;
        Ha = NULL;
    }
    Down();
}

/* (7) Clear TT Buffer requests queued on a sleeping hub; before: queued
   before the marks or while they are set */
static void TtSleeping(int before)
{
    USB_DEV *dc;
    HUB *h;
    TT_CLEAR *tb = NULL, *tc = NULL;
    OS_IRQL t;
    int k, ctl, i;

    Case = before ? "clear TT queued before the suspend" : "clear TT queued while sleeping";
    CmFresh();
    A = &Cm[0];
    A->Ports = 1;
    A->HubRoot = 1;
    A->HubProto = 1;
    A->HubPorts = 1;
    A->HubPort[1].Present = 1;
    A->HubPort[1].Speed = USB_SPEED_FULL;
    CmHubCfgSet(CfgHub, sizeof(CfgHub));
    memset(&Bulk, 0, sizeof(Bulk));
    memset(&Bulk2, 0, sizeof(Bulk2));
    Ha = CmNew(0, HC_EHCI);
    Hb = NULL;
    if (Ha == NULL) {
        Down();
        return;
    }
    CHECK(CmStartIt(A) == USB_OK, "started");
    Hub = CmAttach(A, 1, USB_SPEED_HIGH);
    dc = Hub != NULL ? CmChild(Hub, 1) : NULL;
    CHECK(Hub != NULL && dc != NULL && dc->TtHub == Hub, "a hub, its full speed child behind its TT");
    if (dc == NULL) {
        Down();
        return;
    }
    h = (HUB *)Hub->Hub;
    CHECK(CmOpen(&Bulk, dc, 2, 1, USB_EP_BULK, 64) == USB_OK, "the child's bulk pipe opened");
    if (!before) {
        Marks(Ha, USB_SLEEP_KEPT);
    }
    FhSetContext(FH_CTX_DEFERRED);
    t = HsLock(Ha);
    UsbTtClearReport(&Bulk);
    UsbTtClearReport(&dc->Ep0);
    HsUnlock(Ha, t);
    FhSetContext(FH_CTX_WORK);
    for (k = 0; k < HUB_TT_CLEARS; k++) {
        if (h->TtClear[k].State == TT_QUEUED && h->TtClear[k].Pipe == &Bulk) tb = &h->TtClear[k];
        if (h->TtClear[k].State == TT_QUEUED && h->TtClear[k].Pipe == &dc->Ep0) tc = &h->TtClear[k];
    }
    CHECK(tb != NULL && tc != NULL, "both requests queued");
    if (tb == NULL || tc == NULL) {
        Down();
        return;
    }
    if (before) {
        Marks(Ha, USB_SLEEP_KEPT);
    }
    CHECK(Hub->Sleeping && dc->Sleeping, "the hub and its child marked");

    /* the worker's mode: passed over, left queued and held */
    ctl = CmNSeen;
    UsbTtClearSend(Ha, NULL);
    CHECK(CmNSeen == ctl, "no control transfer to the sleeping hub");
    CHECK(tb->State == TT_QUEUED && tc->State == TT_QUEUED, "both left queued");
    CHECK((Bulk.TtHold & USB_TT_HELD) && (dc->Ep0.TtHold & USB_TT_HELD), "both pipes still held");
    CmWork(A);
    CHECK(CmNSeen == ctl && tb->State == TT_QUEUED && tc->State == TT_QUEUED, "a work pass sends nothing either");

    /* one pipe's mode: left held, not released as a pipe with nothing
       queued would be */
    FhSetContext(FH_CTX_WORK);
    UsbTtClearSend(Ha, &Bulk);
    UsbTtClearSend(Ha, &dc->Ep0);
    CHECK(CmNSeen == ctl, "no control transfer for the one pipe");
    CHECK(tb->State == TT_QUEUED && tc->State == TT_QUEUED, "still queued after the one pipe's send");
    CHECK((Bulk.TtHold & USB_TT_HELD) && (dc->Ep0.TtHold & USB_TT_HELD), "the pipes left held");
    CHECK((Ha->AddrMap[dc->Address >> 3] & (1 << (dc->Address & 7))) != 0, "the device's address still taken");

    UsbCtlResumeDevices(Ha, 0x1);
    UsbCtlWakeDevices(Ha);
    CHECK(Hub->InUse && !Hub->Sleeping && !dc->Sleeping, "the hub kept, the marks cleared");
    CHECK(CmNSeen == ctl, "the resume itself sends nothing");

    UsbTtClearSend(Ha, NULL);
    CHECK(CmClears(ctl, Hub) == 3, "sent after the wake: two for the control endpoint, one for bulk");
    for (i = ctl; i < CmNSeen; i++) {
        CHECK(CmSeenAt[i].Dev == Hub, "to the hub alone");
    }
    CHECK(tb->State == TT_FREE && tc->State == TT_FREE, "both entries ended");
    CHECK(Bulk.TtHold == 0 && dc->Ep0.TtHold == 0, "both pipes released");
    Down();
}

/* (8) a stop of a sleeping controller: the marks cleared before the
   detach */
static void StopSleeping(void)
{
    if (!Up("stop while sleeping", HC_EHCI, 2)) {
        Down();
        return;
    }
    Marks(Ha, USB_SLEEP_KEPT);
    Absents = AbsentMarked = 0;
    FhSetContext(FH_CTX_WORK);
    CHECK(UsbCtlStop(Ha, FALSE), "the stop, the halt proven");
    CHECK(Absents == 1 && AbsentMarked == 0, "the marks cleared before the detach");
    CHECK(MarksClear(Ha) && !D1->InUse && !Hub->InUse && !Ha->Running, "stopped, detached, no mark");
    CHECK(A->Stops == 1 && A->Releases == 0, "stopped once, not released");
    Down();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    SleepKept();
    SleepHeld(HC_UHCI);
    SleepHeld(HC_OHCI);
    ResumeKept();
    SleepFails("suspend or resume fails IO", USB_ERR_IO);
    SleepFails("suspend or resume fails DMAKEPT", USB_ERR_DMAKEPT);
    SleepFails("suspend or resume fails NODEV", USB_ERR_NODEV);
    SleepFails("resume LOST", USB_ERR_LOST);
    TtSleeping(1);
    TtSleeping(0);
    StopSleeping();
    if (Fails == 0) {
        printf("test_ct_sleep: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ct_sleep: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
