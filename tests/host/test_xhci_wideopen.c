/*
 * test_xhci_wideopen.c - host test of the xHCI core's wide pool open and
 * close (src/xhci/xhci_xferio.c, XhciXferWideReset, XhciXferWideFinish,
 * XhciXferWideWithdraw and XhciXferWideClose; design record 0058, step 4),
 * against the bus driver's three functions as they were before the step
 * (rdc-usb-windows's rdcu_hcd_dma.c, hcdDmaWideOpenDirect, HcdDmaWideOpen
 * and HcdDmaWideClose), copied in as the oracle with the verdict's inputs
 * (the switch, the Windows version, the adapter, its grant as given and as
 * applied, the register-free check's answer) as arguments and the kept
 * count as the oracle's own. The host's side as the step makes it, its
 * verdict between the core's reset and its finish and its kept count after
 * the core's close, runs beside it on a second copy of one state. Each case
 * is run by both: every verdict, a pool allocated and refused, staging on
 * and off, and the close with no pool, with a pool no entry owns and with
 * one owned at each entry. The core's state after it (promotion, the pool,
 * its scratch, the refill head, the verdict and the pool's count), the
 * pool's entries as made, the pool asked for and its size, the pool freed,
 * the notes and their order, the lock's takings, what the verdict saw when
 * it was asked, the close's answer and the kept count are the oracle's,
 * and each is checked against what the case expects. The stubs are
 * test_xhci_promote.c's; xhci_pipe.c and xhci_xpipe.c are linked.
 *
 * The file under test is included by XHCI_XFERIO_C_PATH when it is
 * defined, so that an altered copy can be built in its place.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#if defined(XHCI_XFERIO_C_PATH)
#include XHCI_XFERIO_C_PATH
#else
#include "../../src/xhci/xhci_xferio.c"
#endif

static int Fails;
static const char *Case = "";
static char CaseBuf[160];

#define CHECK(cond, what) \
    do { if (!(cond)) { if (Fails < 40) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); } Fails++; } } while (0)


/* ---- The fake host ------------------------------------------------- */

/* One world each for the oracle and the step's host: the core's state, the
 * pool's memory, the notes, the lock's takings, the pool's allocations
 * and frees, and what the verdict saw. */
#define POOL_ROOM   (256UL * 1024UL)
#define LEGACY_POOL_BYTES (HCD_WIDE_ENTRIES * (ULONG)sizeof(HCD_WIDE_ENTRY) + \
                           HCD_WIDE_SCRATCH_TRBS * (ULONG)sizeof(XHCI_TRB))
#define NOTES_MAX   8

typedef struct _NOTE {
    const char *Label;
    ULONG Value;
} NOTE;

typedef struct _WORLD {
    XHCI_CORE Core;
    ULONG Kept;                 /* the host's CommonBuffersKept */
    NOTE Notes[NOTES_MAX];
    ULONG NoteCount;
    ULONG Locks;
    ULONG Allocs;
    ULONG AllocBytes;
    ULONG AllocLimit;
    ULONG AllocUnlocked;        /* the pool asked for with the lock not held */
    ULONG Frees;
    PVOID Freed;
    ULONG FreeUnlocked;
    ULONG NoteUnlocked;         /* every note made with the lock not held */
    ULONG Checks;               /* the register-free check asked */
    ULONG CheckSawEnabled;      /* WideEnabled when the check was asked */
    PVOID CheckSawPool;         /* WidePool when the check was asked */
    PVOID CheckSawRefill;       /* RefillHead when the check was asked */
    PVOID Pool;                 /* the pool's memory */
} WORLD;

static WORLD WOld;
static WORLD WNew;
static WORLD *Now;
static int HostTag;
static ULONG PoolFails;         /* the next allocation refused */
static UCHAR PoolMem[2][POOL_ROOM];

static ULONG FrameNow;
static ULONG SysReads;
static ULONG TimingSays;
static ULONG SubmitAnswer;
static ULONG Submits;
static ULONG Finalised;
static ULONG Stray;
/* Reached by xhci_xferio.c only for a direct record or a retired one (design record 0061, step 2); no case here reaches them. */
ULONG XhciXferQueueRemove(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER transfer) { (VOID)queue; (VOID)transfer; Stray++; return 0; }
ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap, const RDCU_DEVADDR *pages, ULONG pageCount, ULONG pageOffset, ULONG start, ULONG length)
{
    (VOID)el; (VOID)cap; (VOID)pages; (VOID)pageCount; (VOID)pageOffset; (VOID)start; (VOID)length; Stray++; return 0;
}

/* The controller lock: whose it is, held or not, and the faults
 * (another's, taken twice, let go unheld). */
static ULONG Held;
static ULONG LockFaults;
RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}
ULONG XhciFrameIdNow(PXHCI_EXTENSION ext, ULONG *frameId) { (VOID)ext; *frameId = FrameNow; return 1; }
VOID XhciFrameSample(PXHCI_EXTENSION ext) { (VOID)ext; }
ULONG XhciFrameNumber(PXHCI_EXTENSION ext) { (VOID)ext; return FrameNow; }
ULONG XhciIsoTimingPublish(PXHCI_ISO_TIMING t, const XHCI_XSTAT_STAMP *claim,
                           const XHCI_XSTAT_STAMP *now, ULONG waited,
                           ULONG before, ULONG after)
{
    (VOID)t; (VOID)claim; (VOID)now; (VOID)waited; (VOID)before; (VOID)after;
    return TimingSays;
}
VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value) { (VOID)ext; (VOID)label; (VOID)value; }
ULONG XhciRingCapacity(const XHCI_RING *ring) { (VOID)ring; return 64; }
ULONG XhciRingFree(const XHCI_RING *ring) { (VOID)ring; return 64; }
ULONG XhciXferIsoBei(ULONG i, ULONG packets, ULONG interval) { (VOID)i; (VOID)packets; (VOID)interval; return 0; }
PUSBPORT_ISO_TRANSFER XhciXferIsoBlockAt(PVOID base, ULONG index, ULONG stride)
{
    return (PUSBPORT_ISO_TRANSFER)((PUCHAR)base + index * stride);
}
VOID XhciXferIsoFinalise(PXHCI_TRANSFER transfer) { (VOID)transfer; Finalised++; }
ULONG XhciXferIsoFlowNext(ULONG fresh, ULONG event, ULONG queued) { (VOID)fresh; (VOID)event; (VOID)queued; return 0; }
VOID XhciXferIsoFramePolicy(PXHCI_ISO_REQUEST request, ULONG asap, ULONG cfc,
                            ULONG sampled, ULONG fresh, ULONG hciVersion)
{
    (VOID)request; (VOID)asap; (VOID)cfc; (VOID)sampled; (VOID)fresh; (VOID)hciVersion;
}
ULONG XhciXferIsoSiaNote(ULONG slotId, ULONG dci, ULONG plan, ULONG startFrame, ULONG now)
{
    (VOID)slotId; (VOID)dci; (VOID)plan; (VOID)startFrame; (VOID)now;
    return 0;
}
ULONG XhciXferIsoStartPlan(const XHCI_ISO_REQUEST *request, ULONG asap, ULONG cfc,
                           ULONG sampled, ULONG fresh, ULONG hciVersion)
{
    (VOID)request; (VOID)cfc; (VOID)sampled; (VOID)fresh; (VOID)hciVersion;
    return asap ? XHCI_ISO_START_ASAP : XHCI_ISO_START_FRAME_IDS;
}
ULONG XhciXferSubmitIso(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                        const XHCI_ISO_REQUEST *request, ULONG transferFlagsIn,
                        PXHCI_TRANSFER transfer, PVOID transferParameters,
                        XHCI_TRB *scratch, ULONG scratchCount,
                        PXHCI_ISO_LAYOUT layout)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transferFlagsIn; (VOID)transfer;
    (VOID)transferParameters; (VOID)scratch; (VOID)scratchCount;
    layout->TdCount = 0;
    Submits++;
    return SubmitAnswer;
}
/* No case here has a private ring. */
ULONG XhciXferSubmitIsoDirect(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                              const XHCI_ISO_REQUEST *request, ULONG transferFlagsIn,
                              PXHCI_TRANSFER transfer, PVOID transferParameters,
                              PXHCI_ISO_LAYOUT layout)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transferFlagsIn; (VOID)transfer;
    (VOID)transferParameters; (VOID)layout;
    Stray++;
    return 0;
}
ULONG hcdSysUnitsNow(VOID) { SysReads++; return 0x12345UL; }

/* The controller lock: this world's, taken and let go in pairs. */
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    if (ext != &Now->Core.Hc || Held) {
        LockFaults++;
    }
    Held = 1;
    Now->Locks++;
    *oldIrql = 0;
}
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (VOID)oldIrql;
    if (ext != &Now->Core.Hc || !Held) {
        LockFaults++;
    }
    Held = 0;
}
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out) { (VOID)pipe; (VOID)out; Stray++; }
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (VOID)list; (VOID)dev; (VOID)usbd; (VOID)contained; Stray++;
}
/* The completion pass's calls (record 0047, slice 6): not reached here. */
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
VOID HcdIoXferEnding(struct _HCD_CONTROLLER *hc, PHCD_XFER x, PHCD_USB_DEVICE dev, LONG status)
{
    (VOID)hc; (VOID)x; (VOID)dev; (VOID)status; Stray++;
}
ULONG HcdIoRecordReleaseLocked(PHCD_PIPE pipe, PHCD_XFER x) { (VOID)pipe; (VOID)x; Stray++; return 0; }
VOID HcdIoReleased(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev, PHCD_XFER next)
{
    (VOID)hc; (VOID)dev; (VOID)next; Stray++;
}
ULONG HcdStageComplete(PXHCI_CORE hc, PHCD_XFER x, PULONG budget) { (VOID)hc; (VOID)x; (VOID)budget; Stray++; return 0; }
ULONG XhciCtlKeptLocked(PHCD_XFER x) { (VOID)x; Stray++; return 0; }
/* A function PDO's requests (record 0047, slice 7): not reached here. */
ULONG HcdIoCancelsRunning(struct _HCD_CONTROLLER *hc) { (VOID)hc; Stray++; return 0; }
ULONG XhciXstatDiff(PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from,
                    const XHCI_XSTAT_STAMP *to, PULONG counts)
{
    (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to; (VOID)counts; Stray++; return 0;
}
VOID XhciXstatAddTime(PXHCI_XSTAT_TIME t, ULONG counts) { (VOID)t; (VOID)counts; Stray++; }
VOID XhciXstatUrb(PXHCI_XSTAT s, ULONG length, ULONG chunks) { (VOID)s; (VOID)length; (VOID)chunks; Stray++; }
/* The completion pass, asked with the host's handle, which is this
 * world's tag; never with the lock held. */
/* The completion pass: not reached here. */
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc) { (VOID)hc; Stray++; }
VOID HcdStageCancelLocked(PXHCI_CORE hc, PHCD_XFER x, LONG usbd) { (VOID)hc; (VOID)x; (VOID)usbd; Stray++; }
VOID XhciBotXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
VOID HcdCfgFailDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
/* Context: work, no lock. An unexpected drain in this suite. */
VOID XhciCfgQueueFlushDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev, RDCU_U32 reason)
{
    (VOID)hc;
    (VOID)dev;
    (VOID)reason;
    Stray++;
}
VOID HcdDmaMapQueue(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
VOID HcdDoorFlushDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
/* The device's holds on kept memory (record 0039, xhci_ctl.c), reached by
 * the drain only. */
ULONG XhciCtlHoldDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; return 0; }
VOID HcdHubXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc) { (VOID)hc; Stray++; }
ULONG HcdPipeWaiting(PHCD_PIPE pipe) { (VOID)pipe; Stray++; return 0; }
ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; return 0; }
VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded) { (VOID)ext; (VOID)padded; Stray++; }
ULONG HcdStageIsoFill(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; return 0; }
ULONG HcdStageMulti(PHCD_XFER x) { (VOID)x; Stray++; return 0; }
VOID HcdStagePublishedLocked(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
VOID HcdStageSubmit(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
void RdcuSvcWakeWork(RDCU_HOST *host) { (VOID)host; Stray++; }
VOID HcdTraceLocked(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
                    ULONG stream, ULONG a, ULONG b)
{
    (VOID)hc; (VOID)kind; (VOID)slot; (VOID)dci; (VOID)stream; (VOID)a; (VOID)b;
    Stray++;
}
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s) { (VOID)s; }
ULONG XhciStreamDoorbell(ULONG dci, ULONG streamId) { (VOID)dci; (VOID)streamId; Stray++; return 0; }
ULONG XhciTdSizeFormOf(ULONG hciVersion) { (VOID)hciVersion; return 0; }
ULONG XhciTolSavePublish(ULONG initialized) { (VOID)initialized; Stray++; return 0; }
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value) { (VOID)ext; (VOID)slot; (VOID)value; Stray++; }
PXHCI_TRANSFER XhciXferQueueDrain(PXHCI_TRANSFER_QUEUE queue, LONG usbdStatus, ULONG *count)
{
    (VOID)queue; (VOID)usbdStatus; (VOID)count;
    Stray++;
    return NULL;
}
ULONG XhciXferSubmitControlEx(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                              const XHCI_CONTROL_REQUEST *request,
                              PXHCI_TRANSFER transfer, PVOID transferParameters,
                              XHCI_TRB *scratch, ULONG scratchCount,
                              ULONG linkNoOp, PULONG padded)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transfer; (VOID)transferParameters;
    (VOID)scratch; (VOID)scratchCount; (VOID)linkNoOp; (VOID)padded;
    Stray++;
    return 0;
}
ULONG XhciXferSubmitNormal(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                           const XHCI_NORMAL_REQUEST *request, ULONG transferFlagsIn,
                           PXHCI_TRANSFER transfer, PVOID transferParameters,
                           XHCI_TRB *scratch, ULONG scratchCount)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transferFlagsIn; (VOID)transfer;
    (VOID)transferParameters; (VOID)scratch; (VOID)scratchCount;
    Stray++;
    return 0;
}
VOID XhciXstatClear(PXHCI_XSTAT_STAMP s) { (VOID)s; Stray++; }
ULONG XhciXstatInterval(PXHCI_XSTAT_TIME t, PULONG discarded, PULONG crossed,
                        const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to)
{
    (VOID)t; (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to;
    Stray++;
    return 0;
}
ULONG XhciXstatStamped(const XHCI_XSTAT_STAMP *s) { (VOID)s; Stray++; return 0; }

/* ---- The wide pool's fakes: the core's pool service, its notes ------- */

void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    Now->Allocs++;
    Now->AllocBytes = bytes;
    if (!Held) {
        Now->AllocUnlocked++;
    }
    if (PoolFails || bytes > Now->AllocLimit) {
        return NULL;
    }
    return Now->Pool;
}
VOID XhciMemFree(PVOID p)
{
    Now->Frees++;
    Now->Freed = p;
    if (!Held) {
        Now->FreeUnlocked++;
    }
}
VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    if (ext != &Now->Core.Hc) {
        LockFaults++;
    }
    if (!Held) {
        Now->NoteUnlocked++;
    }
    if (Now->NoteCount < NOTES_MAX) {
        Now->Notes[Now->NoteCount].Label = label;
        Now->Notes[Now->NoteCount].Value = value;
    }
    Now->NoteCount++;
}

/* ---- The verdict's inputs ------------------------------------------ */

/* The check's own pages (rdc-usb-windows's rdcu_hcd_dma.c, HCD_PROBE_PAGES). */
#define PROBE_PAGES 16UL

typedef struct _VERDICT {
    ULONG Switch;               /* RdcUsbWideMap */
    ULONG Nt;                   /* IoIsWdmVersionAvailable(1, 0x10) */
    ULONG Dma;                  /* an adapter */
    ULONG GrantRaw;             /* the adapter's own grant */
    ULONG MapRegisters;         /* the grant as the start applied it */
    ULONG CheckSays;            /* the register-free check's answer */
} VERDICT;

/* The register-free check (hcdWideCheck): what it saw of the core's state
 * when asked, and its answer. */
static ULONG FakeWideCheck(WORLD *w, const VERDICT *v)
{
    w->Checks++;
    w->CheckSawEnabled = w->Core.WideEnabled;
    w->CheckSawPool = (PVOID)w->Core.WidePool;
    w->CheckSawRefill = (PVOID)w->Core.RefillHead;
    return v->CheckSays;
}

/* ---- The oracle: rdcu_hcd_dma.c's three functions before design record
 * 0058, step 4 --------------------------------------------------------- */

static VOID OldOpenDirect(WORLD *w, const VERDICT *v)
{
    PXHCI_CORE c = &w->Core;
    PHCD_WIDE_ENTRY pool;
    XHCI_LOCK_WORD oldIrql;
    ULONG check;
    ULONG i;

    c->WideEnabled = 0;
    c->WidePool = NULL;
    c->WideScratch = NULL;
    c->RefillHead = NULL;
    pool = NULL;
    if (!v->Switch) {
        check = XHCI_XPIPE_CHECK_NOT_RUN;
    } else if (!v->Nt) {
        check = XHCI_XPIPE_CHECK_NOT_NT;
    } else if (!v->Dma || v->GrantRaw != XHCI_XPIPE_FREE_GRANT) {
        check = XHCI_XPIPE_CHECK_GRANT;
    } else if (v->MapRegisters < PROBE_PAGES) {
        check = XHCI_XPIPE_CHECK_CHANNEL;
    } else {
        check = FakeWideCheck(w, v);
    }
    if (check == XHCI_XPIPE_CHECK_PASS) {
        pool = (PHCD_WIDE_ENTRY)RdcuSvcMemAlloc(
            LEGACY_POOL_BYTES +
            (c->Hc.PacketAlign ? (ULONG)sizeof(struct _HCD_WIDE_LIST) : 0UL));
        if (pool == NULL) {
            check = XHCI_XPIPE_CHECK_NO_MEMORY;
        } else {
            for (i = 0; i < HCD_WIDE_ENTRIES; i++) {
                pool[i].Owner = NULL;
                pool[i].Count = 0;
            }
        }
    }
    XhciControllerLockAcquire(&c->Hc, &oldIrql);
    c->Xpipe.Check = check;
    if (pool != NULL) {
        c->WidePool = pool;
        c->WideScratch = (PXHCI_TRB)(pool + HCD_WIDE_ENTRIES);
        c->WideEnabled = 1;
        c->Xpipe.Pool = HCD_WIDE_ENTRIES;
    }
    c->Xpipe.Enabled = c->WideEnabled;
    XhciControllerLockRelease(&c->Hc, oldIrql);
    XhciLogNote(&c->Hc, "xfer.wide.check", check);
    XhciLogNote(&c->Hc, "xfer.wide.enabled", c->WideEnabled);
}

static VOID OldOpen(WORLD *w, const VERDICT *v)
{
    PXHCI_CORE c = &w->Core;
    XHCI_LOCK_WORD oldIrql;

    if (!c->Staging) {
        OldOpenDirect(w, v);
        return;
    }
    XhciControllerLockAcquire(&c->Hc, &oldIrql);
    c->WideEnabled = 0;
    c->WidePool = NULL;
    c->WideScratch = NULL;
    c->RefillHead = NULL;
    c->Xpipe.Check = XHCI_XPIPE_CHECK_NOT_RUN;
    c->Xpipe.Enabled = 0;
    XhciControllerLockRelease(&c->Hc, oldIrql);
    XhciLogNote(&c->Hc, "xfer.wide.check", XHCI_XPIPE_CHECK_NOT_RUN);
    XhciLogNote(&c->Hc, "xfer.wide.enabled", 0);
}

static VOID OldClose(WORLD *w)
{
    PXHCI_CORE c = &w->Core;
    XHCI_LOCK_WORD oldIrql;
    PHCD_WIDE_ENTRY pool;
    ULONG owned;
    ULONG i;

    owned = 0;
    XhciControllerLockAcquire(&c->Hc, &oldIrql);
    pool = c->WidePool;
    c->WidePool = NULL;
    c->WideScratch = NULL;
    c->WideEnabled = 0;
    c->Xpipe.Pool = 0;
    for (i = 0; pool != NULL && i < HCD_WIDE_ENTRIES; i++) {
        if (pool[i].Owner != NULL) {
            owned = 1;
        }
    }
    if (!owned) {
        c->RefillHead = NULL;
    }
    XhciControllerLockRelease(&c->Hc, oldIrql);
    if (pool == NULL) {
        return;
    }
    if (owned) {
        w->Kept++;
        XhciLogNote(&c->Hc, "xfer.wide.kept", 1);
        return;
    }
    XhciMemFree(pool);
}

/* ---- The host's side as the step makes it -------------------------- */

static VOID NewOpenDirect(WORLD *w, const VERDICT *v)
{
    ULONG check;

    XhciXferWideReset(&w->Core);
    if (!v->Switch) {
        check = XHCI_XPIPE_CHECK_NOT_RUN;
    } else if (!v->Nt) {
        check = XHCI_XPIPE_CHECK_NOT_NT;
    } else if (!v->Dma || v->GrantRaw != XHCI_XPIPE_FREE_GRANT) {
        check = XHCI_XPIPE_CHECK_GRANT;
    } else if (v->MapRegisters < PROBE_PAGES) {
        check = XHCI_XPIPE_CHECK_CHANNEL;
    } else {
        check = FakeWideCheck(w, v);
    }
    XhciXferWideFinish(&w->Core, check);
}

static VOID NewOpen(WORLD *w, const VERDICT *v)
{
    if (!w->Core.Staging) {
        NewOpenDirect(w, v);
        return;
    }
    XhciXferWideWithdraw(&w->Core);
}

static VOID NewClose(WORLD *w)
{
    ULONG kept;

    (VOID)XhciXferWideClose(&w->Core);
    kept = w->Core.WidePoolsKept - w->Kept;
    if (kept != 0) {
        w->Kept += kept;
        XhciLogNote(&w->Core.Hc, "xfer.wide.kept", kept);
    }
}

/* ---- The cases ----------------------------------------------------- */

static ULONG Cases;
static ULONG Passed;            /* pools made */
static ULONG Refused;           /* a pass whose pool was refused */
static ULONG Withdrawn;         /* staging on */
static ULONG Closes;
static ULONG ClosedFreed;
static ULONG ClosedKept;
static ULONG ClosedEmpty;
static HCD_XFER Owner;

#define TAG_POOL    ((PHCD_WIDE_ENTRY)(ULONG_PTR)0x1230UL)
#define TAG_SCRATCH ((PXHCI_TRB)(ULONG_PTR)0x4560UL)
#define TAG_REFILL  ((PHCD_XFER)(ULONG_PTR)0x7890UL)

static VOID Reset(WORLD *w, int which, ULONG staging)
{
    memset(w, 0, sizeof(*w));
    memset(&w->Core, 0x5A, sizeof(w->Core));
    w->Pool = PoolMem[which];
    w->AllocLimit = POOL_ROOM;
    memset(w->Pool, 0xA5, POOL_ROOM);
    w->Core.Host = (PVOID)&HostTag;
    w->Core.Staging = staging;
    w->Core.Hc.PacketAlign = 0;
    w->Core.WidePoolsKept = 0;
    w->Core.WideEnabled = 7;
    w->Core.WidePool = TAG_POOL;
    w->Core.WideScratch = TAG_SCRATCH;
    w->Core.RefillHead = TAG_REFILL;
    w->Core.Xpipe.Check = 0x77;
    w->Core.Xpipe.Pool = 0x66;
    w->Core.Xpipe.Enabled = 0x55;
}

/* Two worlds' states the same, each pool pointer read against its own
 * world's memory. */
static int SameCore(WORLD *a, WORLD *b)
{
    XHCI_CORE ca = a->Core;
    XHCI_CORE cb = b->Core;

    if ((PVOID)ca.WidePool == a->Pool) {
        ca.WidePool = TAG_POOL;
    }
    if ((PVOID)cb.WidePool == b->Pool) {
        cb.WidePool = TAG_POOL;
    }
    if ((PUCHAR)ca.WideScratch > (PUCHAR)a->Pool &&
        (PUCHAR)ca.WideScratch < (PUCHAR)a->Pool + POOL_ROOM) {
        ca.WideScratch = (PXHCI_TRB)((PUCHAR)ca.WideScratch - (PUCHAR)a->Pool);
    }
    if ((PUCHAR)cb.WideScratch > (PUCHAR)b->Pool &&
        (PUCHAR)cb.WideScratch < (PUCHAR)b->Pool + POOL_ROOM) {
        cb.WideScratch = (PXHCI_TRB)((PUCHAR)cb.WideScratch - (PUCHAR)b->Pool);
    }
    ca.WidePoolsKept = a->Kept;
    return memcmp(&ca, &cb, sizeof(ca)) == 0;
}

static int SameNotes(WORLD *a, WORLD *b)
{
    ULONG i;

    if (a->NoteCount != b->NoteCount) {
        return 0;
    }
    for (i = 0; i < a->NoteCount && i < NOTES_MAX; i++) {
        if (strcmp(a->Notes[i].Label, b->Notes[i].Label) != 0 ||
            a->Notes[i].Value != b->Notes[i].Value) {
            return 0;
        }
    }
    return 1;
}

static VOID Compare(VOID)
{
    CHECK(SameCore(&WOld, &WNew), "the core's state the oracle's");
    CHECK(SameNotes(&WOld, &WNew), "the notes and their order the oracle's");
    CHECK(WOld.Locks == WNew.Locks, "the lock's takings the oracle's");
    CHECK(WOld.Allocs == WNew.Allocs && WOld.AllocBytes == WNew.AllocBytes,
          "the pool asked for as the oracle asks");
    CHECK(WOld.Frees == WNew.Frees &&
          (WOld.Freed == WOld.Pool) == (WNew.Freed == WNew.Pool),
          "the pool freed as the oracle frees it");
    CHECK(WOld.Kept == WNew.Kept, "the kept count the oracle's");
    CHECK(WOld.Checks == WNew.Checks &&
          WOld.CheckSawEnabled == WNew.CheckSawEnabled &&
          WOld.CheckSawPool == WNew.CheckSawPool &&
          WOld.CheckSawRefill == WNew.CheckSawRefill,
          "the check asked, and what it saw, the oracle's");
    CHECK(memcmp(WOld.Pool, WNew.Pool, POOL_ROOM) == 0,
          "the pool's memory as the oracle leaves it");
    CHECK(WNew.AllocUnlocked == WNew.Allocs && WNew.FreeUnlocked == WNew.Frees &&
          WNew.NoteUnlocked == WNew.NoteCount,
          "the pool asked for and freed, and the notes made, outside the lock");
}

static VOID OneOpen(ULONG staging, const VERDICT *v, ULONG fails)
{
    ULONG want;
    ULONG pass;
    ULONG i;
    PHCD_WIDE_ENTRY pool;

    sprintf(CaseBuf, "open staging %lu switch %lu nt %lu dma %lu raw %lx grant %lx says %lu fail %lu",
            staging, v->Switch, v->Nt, v->Dma, v->GrantRaw, v->MapRegisters, v->CheckSays, fails);
    Case = CaseBuf;
    Cases++;
    PoolFails = fails;
    Reset(&WOld, 0, staging);
    Reset(&WNew, 1, staging);
    Now = &WOld;
    OldOpen(&WOld, v);
    Now = &WNew;
    NewOpen(&WNew, v);
    Compare();

    /* What the case expects, of the step's side alone. */
    if (staging) {
        want = XHCI_XPIPE_CHECK_NOT_RUN;
    } else if (!v->Switch) {
        want = XHCI_XPIPE_CHECK_NOT_RUN;
    } else if (!v->Nt) {
        want = XHCI_XPIPE_CHECK_NOT_NT;
    } else if (!v->Dma || v->GrantRaw != XHCI_XPIPE_FREE_GRANT) {
        want = XHCI_XPIPE_CHECK_GRANT;
    } else if (v->MapRegisters < PROBE_PAGES) {
        want = XHCI_XPIPE_CHECK_CHANNEL;
    } else {
        want = v->CheckSays;
    }
    pass = (want == XHCI_XPIPE_CHECK_PASS) ? 1UL : 0UL;
    CHECK(WNew.Checks == ((!staging && v->Switch && v->Nt && v->Dma &&
                           v->GrantRaw == XHCI_XPIPE_FREE_GRANT &&
                           v->MapRegisters >= PROBE_PAGES) ? 1UL : 0UL),
          "the check asked only past the switch, the version, the grant and the channel");
    if (WNew.Checks != 0) {
        CHECK(WNew.CheckSawEnabled == 0 && WNew.CheckSawPool == NULL &&
              WNew.CheckSawRefill == NULL,
              "the reset made before the verdict");
    }
    CHECK(WNew.Allocs == pass, "the pool asked for on a pass alone");
    if (pass) {
        CHECK(WNew.AllocBytes == LEGACY_POOL_BYTES +
              (WNew.Core.Hc.PacketAlign ? (ULONG)sizeof(struct _HCD_WIDE_LIST) : 0UL),
              "pool allocation size follows the alignment setting");
    }
    if (pass && fails) {
        want = XHCI_XPIPE_CHECK_NO_MEMORY;
        Refused++;
    }
    CHECK(WNew.Core.Xpipe.Check == want, "the verdict published");
    CHECK(WNew.Locks == 1, "the lock taken once");
    CHECK(WNew.Frees == 0 && WNew.Kept == 0, "nothing freed or kept at an open");
    CHECK(WNew.NoteCount == 2 && strcmp(WNew.Notes[0].Label, "xfer.wide.check") == 0 &&
          WNew.Notes[0].Value == want &&
          strcmp(WNew.Notes[1].Label, "xfer.wide.enabled") == 0 &&
          WNew.Notes[1].Value == WNew.Core.WideEnabled,
          "the two notes, the verdict then promotion");
    if (pass && !fails) {
        Passed++;
        pool = (PHCD_WIDE_ENTRY)WNew.Pool;
        CHECK(WNew.Core.WidePool == pool &&
              WNew.Core.WideScratch == (PXHCI_TRB)(pool + HCD_WIDE_ENTRIES),
              "the pool and its scratch published");
        CHECK(WNew.Core.WideEnabled == 1 && WNew.Core.Xpipe.Enabled == 1 &&
              WNew.Core.Xpipe.Pool == HCD_WIDE_ENTRIES, "promotion enabled with the pool");
        for (i = 0; i < HCD_WIDE_ENTRIES; i++) {
            CHECK(pool[i].Owner == NULL && pool[i].Count == 0, "each entry free");
        }
    } else {
        CHECK(WNew.Core.WidePool == NULL && WNew.Core.WideScratch == NULL &&
              WNew.Core.WideEnabled == 0 && WNew.Core.Xpipe.Enabled == 0,
              "no pool, promotion off");
        CHECK(WNew.Core.Xpipe.Pool == 0x66, "the pool's count left as it was");
    }
    CHECK(WNew.Core.RefillHead == NULL, "the refill head cleared");
    if (staging) {
        Withdrawn++;
    }
}

static VOID TestOpen(VOID)
{
    static const ULONG raws[] = { XHCI_XPIPE_FREE_GRANT, 0x10UL, 0UL };
    static const ULONG grants[] = { XHCI_XPIPE_FREE_GRANT, PROBE_PAGES, PROBE_PAGES - 1UL, 2UL };
    static const ULONG says[] = { XHCI_XPIPE_CHECK_PASS, XHCI_XPIPE_CHECK_BASE,
                                  XHCI_XPIPE_CHECK_DIFFER, XHCI_XPIPE_CHECK_SHORT,
                                  XHCI_XPIPE_CHECK_NO_MEMORY, XHCI_XPIPE_CHECK_CHANNEL };
    VERDICT v;
    ULONG staging, r, g, s, f;

    for (staging = 0; staging < 2; staging++)
    for (v.Switch = 0; v.Switch < 2; v.Switch++)
    for (v.Nt = 0; v.Nt < 2; v.Nt++)
    for (v.Dma = 0; v.Dma < 2; v.Dma++)
    for (r = 0; r < sizeof(raws) / sizeof(raws[0]); r++)
    for (g = 0; g < sizeof(grants) / sizeof(grants[0]); g++)
    for (s = 0; s < sizeof(says) / sizeof(says[0]); s++)
    for (f = 0; f < 2; f++) {
        v.GrantRaw = raws[r];
        v.MapRegisters = grants[g];
        v.CheckSays = says[s];
        OneOpen(staging, &v, f);
    }
}

/* A close: with no pool (`which` 0), a pool no entry owns (1), or one
 * whose entry `owner` is owned (2). */
static VOID OneClose(ULONG which, ULONG owner)
{
    ULONG i;
    WORLD *w;
    int k;

    sprintf(CaseBuf, "close %lu owner %lu", which, owner);
    Case = CaseBuf;
    Closes++;
    for (k = 0; k < 2; k++) {
        w = k ? &WNew : &WOld;
        Reset(w, k, 0);
        if (which == 0) {
            w->Core.WidePool = NULL;
        } else {
            w->Core.WidePool = (PHCD_WIDE_ENTRY)w->Pool;
            w->Core.WideScratch = (PXHCI_TRB)((PHCD_WIDE_ENTRY)w->Pool + HCD_WIDE_ENTRIES);
            for (i = 0; i < HCD_WIDE_ENTRIES; i++) {
                ((PHCD_WIDE_ENTRY)w->Pool)[i].Owner = NULL;
                ((PHCD_WIDE_ENTRY)w->Pool)[i].Count = 0;
            }
            if (which == 2) {
                ((PHCD_WIDE_ENTRY)w->Pool)[owner].Owner = &Owner;
                ((PHCD_WIDE_ENTRY)w->Pool)[owner].Count = 3;
            }
        }
    }
    Now = &WOld;
    OldClose(&WOld);
    Now = &WNew;
    NewClose(&WNew);
    Compare();

    CHECK(WNew.Core.WidePool == NULL && WNew.Core.WideScratch == NULL &&
          WNew.Core.WideEnabled == 0 && WNew.Core.Xpipe.Pool == 0,
          "the pool detached from admission");
    CHECK(WNew.Locks == 1, "the lock taken once");
    if (which == 2) {
        ClosedKept++;
        CHECK(WNew.Frees == 0, "an owned pool not freed");
        CHECK(WNew.Kept == 1 && WNew.NoteCount == 1 &&
              strcmp(WNew.Notes[0].Label, "xfer.wide.kept") == 0 && WNew.Notes[0].Value == 1,
              "an owned pool counted kept, and said so");
        CHECK(WNew.Core.RefillHead == TAG_REFILL, "the refill head kept while an entry is owned");
    } else {
        CHECK(WNew.Kept == 0 && WNew.NoteCount == 0, "nothing kept, nothing noted");
        CHECK(WNew.Core.RefillHead == NULL, "the refill head cleared with no entry owned");
        if (which == 1) {
            ClosedFreed++;
            CHECK(WNew.Frees == 1 && WNew.Freed == WNew.Pool, "an unowned pool freed");
        } else {
            ClosedEmpty++;
            CHECK(WNew.Frees == 0, "no pool, nothing freed");
        }
    }
    NewClose(&WNew);
    CHECK(WNew.Core.WidePoolsKept == WOld.Kept &&
          WNew.Kept == WOld.Kept && WNew.NoteCount == WOld.NoteCount,
          "a second release never accounts for the detached pool again");
}

static VOID TestClose(VOID)
{
    ULONG i;

    OneClose(0, 0);
    OneClose(1, 0);
    for (i = 0; i < HCD_WIDE_ENTRIES; i++) {
        OneClose(2, i);
    }
}

/* A start's open, then its stop's close, then a start again, on the step's
 * side alone: the pool made, freed at the close, made again. */
static VOID TestAgain(VOID)
{
    VERDICT v;

    Case = "open, close, open";
    v.Switch = 1;
    v.Nt = 1;
    v.Dma = 1;
    v.GrantRaw = XHCI_XPIPE_FREE_GRANT;
    v.MapRegisters = XHCI_XPIPE_FREE_GRANT;
    v.CheckSays = XHCI_XPIPE_CHECK_PASS;
    PoolFails = 0;
    Reset(&WNew, 1, 0);
    Now = &WNew;
    WNew.AllocLimit = LEGACY_POOL_BYTES;
    NewOpen(&WNew, &v);
    CHECK(WNew.AllocBytes == LEGACY_POOL_BYTES,
          "alignment off requests the legacy pool size");
    CHECK(WNew.Core.WideEnabled == 1 && WNew.Core.WidePool == (PHCD_WIDE_ENTRY)WNew.Pool,
          "the legacy allocation limit still permits the pool");
    NewClose(&WNew);
    CHECK(WNew.Frees == 1 && WNew.Freed == WNew.Pool && WNew.Core.WidePool == NULL,
          "the stop frees it");
    WNew.AllocLimit = POOL_ROOM;
    WNew.Core.Hc.PacketAlign = 1;
    NewOpen(&WNew, &v);
    CHECK(WNew.Allocs == 2 && WNew.Core.WideEnabled == 1 &&
          WNew.Core.WidePool == (PHCD_WIDE_ENTRY)WNew.Pool, "the next start makes it again");
    CHECK(WNew.AllocBytes == LEGACY_POOL_BYTES + (ULONG)sizeof(struct _HCD_WIDE_LIST),
          "the aligned restart allocates the shared SG list");
    CHECK(WNew.Locks == 3, "the lock once at each");
}

int main(void)
{
    TestOpen();
    TestClose();
    TestAgain();
    Case = "the sweep";
    CHECK(Cases == 2304, "every open case run");
    CHECK(Withdrawn == 1152, "staging on: promotion withdrawn");
    CHECK(Passed == 2 && Refused == 2, "the pools made on a pass, and refused");
    CHECK(Closes == 10 && ClosedEmpty == 1 && ClosedFreed == 1 && ClosedKept == 8,
          "the closes: no pool, freed, kept at each entry");
    Case = "the host";
    CHECK(Stray == 0, "nothing else of the host reached");
    CHECK(LockFaults == 0, "the lock taken and let go in pairs");
    printf("test_xhci_wideopen: %lu opens (%lu withdrawn, %lu pools made, %lu refused), "
           "%lu closes (%lu freed, %lu kept); %d failures\n",
           Cases, Withdrawn, Passed, Refused, Closes, ClosedFreed, ClosedKept, Fails);
    return Fails ? 1 : 0;
}
