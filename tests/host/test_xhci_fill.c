/*
 * test_xhci_fill.c - host test of the xHCI core's part of a record's fill
 * (src/xhci/xhci_xferio.c, hcdIoFillReset, hcdIoFill and
 * hcdIoFillStaged; design record 0047, slice 3), on a fake host: the
 * staging, wide and refill state cleared; the engine's fields of a control,
 * a bulk and an isochronous transfer set from the transfer and the pipe's
 * type (the SETUP bytes, the direction, a short IN, ASAP, the length, the
 * chunk at zero, the SG list's header), an isochronous admission and its
 * refusal returned; a staged request's bounds (a control data stage past a
 * slab, an isochronous share), each refusal counted and the client's
 * address dropped. The stubs are test_xhci_iso.c's.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#include "../../src/xhci/xhci_xferio.c"

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host and engine -------------------------------------- */

static XHCI_CORE Core;
static HCD_PIPE Pipe;
static HCD_USB_DEVICE Device;
static XHCI_TRANSFER_QUEUE Queue;
static XHCI_RING Ring;
static RDCU_XFER Xfer;
static RDCU_ISO_PACKET Packets[XHCI_XFER_MAX_ISO_PAGE_PACKETS];
static ULONG UsbdList[XHCI_XFER_MAX_ISO_PAGE_PACKETS];
static UCHAR Blocks[HCD_ISO_PIPE_XFERS * 8192];

static ULONG FrameNow;
static ULONG SysReads;
static ULONG TimingSays;
static ULONG SubmitAnswer;
static ULONG Submits;
static ULONG Finalised;
static ULONG Stray;
/* Reached by xhci_xferio.c only for a direct record or a retired one (design record 0061, step 2); no case here reaches them. */
ULONG XhciXferQueueRemove(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER transfer) { (VOID)queue; (VOID)transfer; Stray++; return 0; }
ULONG XhciXpipeAppendRun(PUSBPORT_SCATTER_GATHER_ELEMENT el, PULONG count, ULONG cap, ULONG pa, ULONG run, ULONG offset)
{
    (VOID)el; (VOID)count; (VOID)cap; (VOID)pa; (VOID)run; (VOID)offset; Stray++; return 0;
}
ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap, const RDCU_DEVADDR *pages, ULONG pageCount, ULONG pageOffset, ULONG start, ULONG length)
{
    (VOID)el; (VOID)cap; (VOID)pages; (VOID)pageCount; (VOID)pageOffset; (VOID)start; (VOID)length; Stray++; return 0;
}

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

/* What the isochronous path does not reach. */
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql) { (VOID)ext; *oldIrql = 0; }
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql) { (VOID)ext; (VOID)oldIrql; }
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out) { (VOID)pipe; (VOID)out; Stray++; }
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (VOID)list; (VOID)dev; (VOID)usbd; (VOID)contained; Stray++;
}
/* The completion pass's calls (record 0047, slice 6): not reached here. */
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
/* The wide claim's eligibility (xhci_xpipe.c), which the core's own
 * hcdWideClaim calls since design record 0058, step 2: not reached here. */
ULONG XhciXpipeEligible(ULONG bulk, ULONG in, ULONG stream, ULONG chunk,
                        ULONG length, ULONG span, ULONG grant, ULONG entryFree)
{
    (VOID)bulk; (VOID)in; (VOID)stream; (VOID)chunk; (VOID)length; (VOID)span;
    (VOID)grant; (VOID)entryFree; Stray++; return 0;
}
/* The promotion's decision and the promoted record's machine
 * (xhci_xpipe.c), which the core's own XhciXferPromoteDecide and
 * XhciXferPromoteEnd call since design record 0058, step 3: not reached
 * here. */
ULONG XhciXpipePromote(ULONG baseNull, ULONG grant, ULONG enabled)
{
    (VOID)baseNull; (VOID)grant; (VOID)enabled; Stray++; return 0;
}
VOID XhciXpipeRecInit(PXHCI_XPIPE_REC r, ULONG length, ULONG mapState)
{
    (VOID)r; (VOID)length; (VOID)mapState; Stray++;
}
ULONG XhciXpipeRecMapState(PXHCI_XPIPE_REC r, ULONG mapState)
{
    (VOID)r; (VOID)mapState; Stray++; return 0;
}
/* The wide pool's open and close (design record 0058, step 4): not
 * reached here. */
void *RdcuSvcMemAlloc(RDCU_SIZE bytes) { (VOID)bytes; Stray++; return NULL; }
VOID XhciMemFree(PVOID p) { (VOID)p; Stray++; }
VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (VOID)ext; (VOID)label; (VOID)value; Stray++;
}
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
LONG XhciXpipeRecStatus(const XHCI_XPIPE_REC *r, ULONG shortOk, LONG shortStatus, LONG cancelStatus)
{
    (VOID)r; (VOID)shortOk; (VOID)shortStatus; (VOID)cancelStatus; Stray++; return 0;
}
ULONG XhciXstatDiff(PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from,
                    const XHCI_XSTAT_STAMP *to, PULONG counts)
{
    (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to; (VOID)counts; Stray++; return 0;
}
VOID XhciXstatAddTime(PXHCI_XSTAT_TIME t, ULONG counts) { (VOID)t; (VOID)counts; Stray++; }
VOID XhciXstatUrb(PXHCI_XSTAT s, ULONG length, ULONG chunks) { (VOID)s; (VOID)length; (VOID)chunks; Stray++; }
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
ULONG XhciXpipeBuild(const USBPORT_SCATTER_GATHER_ELEMENT *el, ULONG count,
                     const XHCI_XPIPE_TD *td, PUSBPORT_SCATTER_GATHER_LIST out,
                     ULONG outRoom)
{
    (VOID)el; (VOID)count; (VOID)td; (VOID)out; (VOID)outRoom;
    Stray++;
    return 0;
}
ULONG XhciXpipePlan(const USBPORT_SCATTER_GATHER_ELEMENT *el, ULONG count,
                    ULONG length, ULONG planned, ULONG mps, ULONG maxElements,
                    PXHCI_XPIPE_CURSOR cur, PXHCI_XPIPE_TD td)
{
    (VOID)el; (VOID)count; (VOID)length; (VOID)planned; (VOID)mps;
    (VOID)maxElements; (VOID)cur; (VOID)td;
    Stray++;
    return 0;
}
ULONG XhciXpipeRecPublish(PXHCI_XPIPE_REC r, ULONG bytes) { (VOID)r; (VOID)bytes; Stray++; return 0; }
ULONG XhciXpipeRecRetire(PXHCI_XPIPE_REC r, ULONG slot, ULONG moved, LONG status, ULONG removed)
{
    (VOID)r; (VOID)slot; (VOID)moved; (VOID)status; (VOID)removed;
    Stray++;
    return 0;
}
ULONG XhciXpipeRecStop(PXHCI_XPIPE_REC r, ULONG kind, LONG status) { (VOID)r; (VOID)kind; (VOID)status; Stray++; return 0; }
VOID XhciXstatClear(PXHCI_XSTAT_STAMP s) { (VOID)s; Stray++; }
ULONG XhciXstatInterval(PXHCI_XSTAT_TIME t, PULONG discarded, PULONG crossed,
                        const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to)
{
    (VOID)t; (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to;
    Stray++;
    return 0;
}
ULONG XhciXstatStamped(const XHCI_XSTAT_STAMP *s) { (VOID)s; Stray++; return 0; }

/* ---- Helpers ------------------------------------------------------- */

static ULONG Seed;

static PHCD_XFER Record(ULONG type, ULONG dirIn)
{
    PHCD_XFER x;

    memset(&Core, 0, sizeof(Core));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&Device, 0, sizeof(Device));
    memset(&Queue, 0, sizeof(Queue));
    memset(&Xfer, 0, sizeof(Xfer));
    memset(Packets, 0, sizeof(Packets));
    memset(Blocks, 0, sizeof(Blocks));
    Pipe.Device = &Device;
    Pipe.XferCount = HCD_ISO_PIPE_XFERS;
    Pipe.Iso = (struct _HCD_ISO_BLOCK *)Blocks;
    Pipe.IsoBlockBytes = 8192;
    Pipe.IsoMaxPackets = XHCI_XFER_MAX_ISO_PAGE_PACKETS;
    Pipe.IsoShareBytes = 4096;
    Pipe.TransferType = type;
    Pipe.Ep.TransferType = type;
    Pipe.Ep.MaxPacketSize = 1024;
    Pipe.Ep.MaxEsitPayload = 1024;
    Pipe.Ep.DirectionIn = dirIn;
    Pipe.Queue = &Queue;
    Pipe.Ring = &Ring;
    x = &Pipe.Xfers[2];
    /* What an earlier request left. */
    memset(x, 0x5A, sizeof(*x));
    x->Pipe = &Pipe;
    x->State = HCD_XFER_MAPPING;
    x->Client = &Xfer;
    Xfer.Packets = Packets;
    Xfer.Core[HCD_XFER_ISO_USBD] = (RDCU_UPTR)UsbdList;
    FrameNow = 1000;
    Stray = 0;
    return x;
}

/* ---- The cases ----------------------------------------------------- */

static VOID TestReset(VOID)
{
    PHCD_XFER x;

    Case = "the fill's clearing";
    x = Record(XHCI_PIPE_XFER_BULK, 1);
    hcdIoFillReset(x);
    CHECK(x->SysVa == NULL, "no client address");
    CHECK(x->StageState == HCD_STAGE_S_NONE && x->StageKind == HCD_STAGE_K_NONE, "no staging");
    CHECK(x->StageCount == 0 && x->StageEvent == 0 && x->StageCopied == 0, "staging counts zero");
    CHECK(x->StageAbandon == 0 && x->StageWaited == 0 && x->StageMapFails == 0, "staging marks zero");
    CHECK(x->Wide == NULL && x->Promoted == 0, "no wide entry");
    CHECK(x->RefillHeld == HCD_REFILL_NONE && x->RefillQueued == 0 && x->RefillNext == NULL, "no refill");
    CHECK(x->Probe == 0, "not a probe");
}

static VOID TestFillControl(VOID)
{
    PHCD_XFER x;
    ULONG i;
    ULONG zero;

    Case = "the fill of a control transfer";
    x = Record(XHCI_PIPE_XFER_CONTROL, 0);
    Xfer.Direction = RDCU_DIR_IN;
    Xfer.Flags = RDCU_XFER_SHORT_OK;
    Xfer.Length = 18;
    Xfer.Setup[0] = 0x80; Xfer.Setup[1] = 0x06; Xfer.Setup[2] = 0x00; Xfer.Setup[3] = 0x01;
    Xfer.Setup[4] = 0x34; Xfer.Setup[5] = 0x12; Xfer.Setup[6] = 0x12; Xfer.Setup[7] = 0x00;
    CHECK(hcdIoFill(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "filled");
    CHECK(x->Control == 1 && x->Isoch == 0, "a control transfer by its pipe");
    CHECK(x->In == 1, "IN by the transfer's direction");
    CHECK(x->ShortOk == 1, "short IN allowed by the flag");
    CHECK(x->Asap == 0, "no start policy");
    CHECK(x->Setup.bmRequestType == 0x80 && x->Setup.bRequest == 0x06, "the SETUP's first bytes");
    CHECK(x->Setup.wValue == 0x0100 && x->Setup.wIndex == 0x1234 && x->Setup.wLength == 0x0012, "the SETUP's words");
    CHECK(x->Length == 18 && x->Offset == 0 && x->Chunk == 0 && x->ChunksPublished == 0, "length, chunk at zero");
    CHECK(x->Status == XHCI_USBD_STATUS_SUCCESS && x->Engine == 0, "no status yet");
    CHECK(x->Sg.List.SgElementCount == 0, "no SG element");
    zero = 1;
    for (i = 0; i < sizeof(x->Sg.List) - sizeof(x->Sg.List.SgElement); i++) {
        if (((PUCHAR)&x->Sg.List)[i] != 0) {
            zero = 0;
        }
    }
    CHECK(zero, "the SG list's header cleared");

    Case = "the fill of a bulk OUT transfer";
    x = Record(XHCI_PIPE_XFER_BULK, 0);
    Xfer.Direction = RDCU_DIR_OUT;
    Xfer.Flags = 0;
    Xfer.Length = 4096;
    CHECK(hcdIoFill(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "filled");
    CHECK(x->Control == 0 && x->Isoch == 0 && x->In == 0 && x->ShortOk == 0, "bulk OUT, no short");
    CHECK(x->Length == 4096, "its length");
}

static VOID TestFillIso(VOID)
{
    PHCD_XFER x;

    Case = "the fill of an isochronous transfer";
    x = Record(XHCI_PIPE_XFER_ISOCH, 0);
    Xfer.Direction = RDCU_DIR_OUT;
    Xfer.Length = 8 * 192;
    Xfer.PacketCount = 8;
    Xfer.StartPolicy = RDCU_ISO_ASAP;
    for (Seed = 0; Seed < 8; Seed++) {
        Packets[Seed].Offset = Seed * 192;
        Packets[Seed].Length = (Seed == 7) ? 100 : 192;
    }
    CHECK(hcdIoFill(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "filled and admitted");
    CHECK(x->Isoch == 1 && x->Asap == 1, "isochronous, ASAP by the policy");
    CHECK(Packets[7].Length == 100 && Packets[0].Length == 192,
          "the owner's lengths kept (design record 0063, section 6)");

    Case = "the fill of an explicit start";
    x = Record(XHCI_PIPE_XFER_ISOCH, 0);
    Xfer.Length = 192;
    Xfer.PacketCount = 1;
    Xfer.StartPolicy = RDCU_ISO_AT_FRAME;
    Xfer.StartFrame = 1005;
    CHECK(hcdIoFill(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "filled");
    CHECK(x->Asap == 0, "not ASAP");

    Case = "the fill of a refused isochronous transfer";
    x = Record(XHCI_PIPE_XFER_ISOCH, 0);
    Pipe.Ep.MaxPacketSize = 0;
    Xfer.Length = 192;
    Xfer.PacketCount = 1;
    CHECK(hcdIoFill(&Core, x) == HCD_USBD_INVALID_PARAMETER, "the admission's refusal returned");
}

static VOID TestStaged(VOID)
{
    PHCD_XFER x;

    Case = "the staged bounds: a control data stage past a slab";
    x = Record(XHCI_PIPE_XFER_CONTROL, 0);
    x->Control = 1;
    x->Isoch = 0;
    x->Length = XHCI_STAGE_SLAB + 1;
    x->SysVa = (PUCHAR)&Xfer;
    CHECK(hcdIoFillStaged(&Core, x) == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(Core.Counters.UrbsMalformed == 1, "counted malformed");
    CHECK(x->SysVa == NULL, "the client's address dropped");

    Case = "the staged bounds: a control data stage of a slab";
    x = Record(XHCI_PIPE_XFER_CONTROL, 0);
    x->Control = 1;
    x->Isoch = 0;
    x->Length = XHCI_STAGE_SLAB;
    CHECK(hcdIoFillStaged(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "taken");
    CHECK(x->StageIsoBase == 0, "no share's start");

    Case = "the staged bounds: an isochronous transfer within its share";
    x = Record(XHCI_PIPE_XFER_ISOCH, 0);
    x->Control = 0;
    x->Isoch = 1;
    x->Length = 4096 + 100;
    Packets[0].Offset = 100;
    x->SysVa = (PUCHAR)&Xfer;
    CHECK(hcdIoFillStaged(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "taken");
    CHECK(x->StageIsoBase == 100, "the share starts at the first packet's offset");
    CHECK(x->SysVa == (PUCHAR)&Xfer, "the client's address kept");

    Case = "the staged bounds: an isochronous transfer past its share";
    x = Record(XHCI_PIPE_XFER_ISOCH, 0);
    x->Control = 0;
    x->Isoch = 1;
    x->Length = 4096 + 101;
    Packets[0].Offset = 100;
    x->SysVa = (PUCHAR)&Xfer;
    CHECK(hcdIoFillStaged(&Core, x) == HCD_USBD_NO_MEMORY, "refused");
    CHECK(Core.IsoStageRefused == 1 && Core.Hc.IsoRefusalsTooLarge == 1, "both counted");
    CHECK(x->SysVa == NULL, "the client's address dropped");
}

int main(void)
{
    TestReset();
    TestFillControl();
    TestFillIso();
    TestStaged();
    CHECK(Stray == 0, "nothing else reached");
    if (Fails != 0) {
        printf("test_xhci_fill: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_fill: 0 failures\n");
    return 0;
}
