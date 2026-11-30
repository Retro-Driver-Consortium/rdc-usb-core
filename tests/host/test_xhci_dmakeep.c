/*
 * test_xhci_dmakeep.c - host test of the xHCI core's DMA retention
 * (src/xhci/xhci_staging.c, HcdSvcDmaNotStopped; design record
 * 0034, step 5), on a fake host that records the order of what the core
 * does:
 *
 * - no controller named: nothing done, the host not told;
 * - the first retention: the pin set, staging's admission closed and its
 *   pass kicked once, then the host told through RdcuSvcDmaKeep once, the
 *   pin and the closed admission already in place when it is told (the
 *   contract has the core close its own admission before that notice);
 * - a second retention (a containment, then the stop): the host told
 *   again, the kick not made twice, the pin and the admission unchanged;
 * - admission closed earlier by a stop's drain: the retention still pins
 *   and tells, with no second kick;
 * - the controller lock never held when the host is told.
 *
 * xhci_staging.c is built in this unit with its pure half xhci_stage.c; the
 * host calls the rest of it makes are stubs that count a stray call, since
 * a retention reaches nothing of it but the admission's close.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

/* Staging's file and its pure half are built here, in this unit, so that
 * Open Watcom's notes on the candidate as it stands (a comment opened
 * inside a comment, the list header's unused static functions) are left
 * out of this test's warnings, as they are compiled nowhere else on that
 * compiler. */
#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#include "../../src/xhci/xhci_staging.c"
#include "../../src/xhci/xhci_stage.c"
#include "../../src/xhci/hcd_svc.h"

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host ------------------------------------------------- */

static XHCI_CORE Core;
static int HostToken;           /* the host handle the core names */
static ULONG Kicks;
static ULONG Keeps;
static ULONG KeepHost;          /* the handle each notice named was ours */
static ULONG KeepSawPin;        /* the pin set when the host was told */
static ULONG KeepSawClosed;     /* admission closed when the host was told */
static ULONG KeepAfterKick;     /* the kick (when made) came before the notice */
static ULONG LockHeld;
static ULONG KeepUnderLock;
static ULONG Stray;             /* a stub of the rest of staging reached */

void RdcuSvcDmaKeep(RDCU_HOST *host)
{
    Keeps++;
    if (host == (RDCU_HOST *)&HostToken) {
        KeepHost++;
    }
    if (Core.CommonBufferPinned == 1) {
        KeepSawPin++;
    }
    if (Core.StageClosed == 1) {
        KeepSawClosed++;
    }
    if (Kicks != 0) {
        KeepAfterKick++;
    }
    if (LockHeld) {
        KeepUnderLock++;
    }
}

/* Staging's open, drain and close (record 0047, slice 8): not reached
 * here, each call counted. */
static ULONG OpenStray;
void *RdcuSvcMemAlloc(RDCU_SIZE bytes) { (VOID)bytes; OpenStray++; return NULL; }
VOID XhciMemFree(PVOID p) { (VOID)p; OpenStray++; }
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc) { (VOID)hc; OpenStray++; }
VOID XhciStageRetryCancelLocked(PXHCI_CORE hc) { (VOID)hc; OpenStray++; }

void RdcuSvcKick(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&HostToken, "the kick names the host");
    Kicks++;
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    RDCU_U32 old;

    old = *p;
    *p = value;
    return old;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}

/* ---- The rest of staging's calls: never reached by a retention ------ */

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
    Stray++;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    LockHeld = 1;
    Stray++;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    LockHeld = 0;
    Stray++;
}

static ULONG StageLocked;

RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&HostToken && !StageLocked, "take staging's lock");
    StageLocked = 1;
    return 0;
}

void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    CHECK(host == (RDCU_HOST *)&HostToken && StageLocked && token == 0,
          "give back staging's lock");
    StageLocked = 0;
}

/* The copies' calls, the core's since design record 0047, slice 4: the
 * host's mapping of a client's buffer, the time-stamp count and the
 * isochronous block. */
RDCU_STATUS RdcuSvcXbufMap(RDCU_HOST *host, RDCU_XFER *xfer,
                           RDCU_SIZE offset, RDCU_SIZE length, void **va)
{
    (void)host;
    (void)xfer;
    (void)offset;
    (void)length;
    *va = NULL;
    Stray++;
    return RDCU_E_BUSY;
}

void RdcuSvcXbufUnmap(RDCU_HOST *host, RDCU_XFER *xfer, void *va)
{
    (void)host;
    (void)xfer;
    (void)va;
    Stray++;
}

VOID HcdTscRead(PULONG lo, PULONG hi)
{
    *lo = 0;
    *hi = 0;
    Stray++;
}

PUSBPORT_ISO_TRANSFER XhciXferIsoBlockAt(PVOID base, ULONG index,
                                         ULONG stride)
{
    (void)base;
    (void)index;
    (void)stride;
    Stray++;
    return NULL;
}

VOID XhciXferIsoFinalise(PXHCI_TRANSFER transfer)
{
    (void)transfer;
    Stray++;
}

VOID XhciStageRetryArmLocked(PXHCI_CORE hc, ULONG ms)
{
    (void)hc;
    (void)ms;
    Stray++;
}

ULONG HcdTolNow(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    Stray++;
    return 0;
}

VOID HcdIoMapped(PXHCI_CORE hc, PHCD_XFER x, ULONG ok)
{
    (void)hc;
    (void)x;
    (void)ok;
    Stray++;
}

VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    Stray++;
}

/* The contract's DMA blocks, staging's since design record 0058, step 5. */
void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align,
                      RDCU_SIZE boundary, RDCU_DEVADDR *devaddr)
{
    (void)host;
    (void)size;
    (void)align;
    (void)boundary;
    *devaddr = 0;
    Stray++;
    return NULL;
}

void RdcuSvcDmaFree(RDCU_HOST *host, void *p, RDCU_SIZE size)
{
    (void)host;
    (void)p;
    (void)size;
    Stray++;
}

/* ---- The cases ------------------------------------------------------ */

static void reset(void)
{
    memset(&Core, 0, sizeof(Core));
    Core.Host = &HostToken;
    Kicks = 0;
    Keeps = 0;
    KeepHost = 0;
    KeepSawPin = 0;
    KeepSawClosed = 0;
    KeepAfterKick = 0;
    LockHeld = 0;
    KeepUnderLock = 0;
    Stray = 0;
}

static void caseNoController(void)
{
    Case = "no controller";
    reset();
    HcdSvcDmaNotStopped(NULL);
    CHECK(Keeps == 0, "the host not told");
    CHECK(Kicks == 0, "no kick");
    CHECK(Core.CommonBufferPinned == 0, "nothing pinned");
    CHECK(Core.StageClosed == 0, "admission left open");
}

static void caseFirst(void)
{
    Case = "the first retention";
    reset();
    HcdSvcDmaNotStopped(&Core.Hc);
    CHECK(Core.CommonBufferPinned == 1, "the pin set");
    CHECK(Core.StageClosed == 1, "staging's admission closed");
    CHECK(Kicks == 1, "the pass kicked once");
    CHECK(Keeps == 1, "the host told once");
    CHECK(KeepHost == 1, "the notice names the host's handle");
    CHECK(KeepSawPin == 1, "the pin set before the notice");
    CHECK(KeepSawClosed == 1, "admission closed before the notice");
    CHECK(KeepAfterKick == 1, "the kick before the notice");
    CHECK(KeepUnderLock == 0, "the controller lock not held at the notice");
    CHECK(Stray == 0, "nothing else of staging reached");
}

static void caseTwice(void)
{
    Case = "a second retention";
    reset();
    HcdSvcDmaNotStopped(&Core.Hc);
    HcdSvcDmaNotStopped(&Core.Hc);
    CHECK(Core.CommonBufferPinned == 1, "the pin still set");
    CHECK(Core.StageClosed == 1, "admission still closed");
    CHECK(Kicks == 1, "the kick not made twice");
    CHECK(Keeps == 2, "the host told at each");
    CHECK(KeepSawPin == 2 && KeepSawClosed == 2, "pinned and closed at each notice");
    CHECK(Stray == 0, "nothing else of staging reached");
}

static void caseClosedByDrain(void)
{
    Case = "admission closed by a drain";
    reset();
    HcdStageCloseAdmission(&Core);
    CHECK(Kicks == 1 && Keeps == 0, "the drain's close kicks, tells nothing");
    HcdSvcDmaNotStopped(&Core.Hc);
    CHECK(Core.CommonBufferPinned == 1, "the pin set");
    CHECK(Kicks == 1, "no second kick");
    CHECK(Keeps == 1 && KeepSawPin == 1 && KeepSawClosed == 1, "told, pinned and closed");
    CHECK(Stray == 0, "nothing else of staging reached");
}

int main(void)
{
    caseNoController();
    caseFirst();
    caseTwice();
    caseClosedByDrain();
    CHECK(OpenStray == 0, "staging's open, drain and close not reached");
    printf("test_xhci_dmakeep: %d failure(s)\n", Fails);
    return Fails ? 1 : 0;
}
